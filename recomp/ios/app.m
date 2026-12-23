// The iPhone and iPad app: start screen, game thread, Metal view and touch controls.
#import <AVFAudio/AVFAudio.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#include <os/proc.h>
#include <pthread.h>
#include <stdatomic.h>
#include "../cloud/cloud.h"
#include "game.h"
#include "touch.h"
#include "window.h"
int ra3_main(int argc, char **argv); void sound_resume(void);
static CAMetalLayer *layer; static int gw = 1024, gh = 768; static atomic_bool active = true; static char *args[5];
@interface GameView : UIView <UIKeyInput> - (void)settle; - (CGPoint)tapped; @end
@interface Root : UIViewController @end
static Root *root; static GameView *view;
static void after(double s, void (^b)(void)) { dispatch_after(dispatch_time(DISPATCH_TIME_NOW, s * 1e9), dispatch_get_main_queue(), b); }
static void key(unsigned k) { user_post(0x100, k, 1); after(.08, ^{ user_post(0x101, k, 0xc0000001); }); }

// ---- called by the game thread
void *win_layer(void) { return (__bridge void *)layer; }
void win_size(int *w, int *h) { *w = gw; *h = gh; }
static atomic_int frames; static void text_box(int on);
void win_open(int w, int h, const char *title) { gw = w; gh = h; dispatch_async(dispatch_get_main_queue(), ^{ [root.view setNeedsLayout]; }); }
void win_text(int on) { dispatch_async(dispatch_get_main_queue(), ^{ text_box(on); }); }
void win_pump(void) { atomic_fetch_add(&frames, 1); while (!atomic_load(&active)) usleep(50000); win_script(); win_control(); } // iOS does not allow drawing in the background

// ---- touch. In a battle: tap = left click, drag = move the camera, hold and then drag = selection box, pinch = zoom,
//      twist = turn, two-finger tap = right click. On panels and in menus one finger is the mouse; in menus a pinch enlarges.
static const double HOLD = .35, TWICE = .35; static const double SLOP = 10;
@implementation GameView {
  int mode; UITouch *first; CGPoint start, last, mid, midStart, tapped; double began, tapTime, span, angle; BOOL zooming, twisting, moved, battle; int under; float gx, gy;
  CGPoint speed; double speedTime; CADisplayLink *glide; @public double scale; CGPoint shift; double lift;
}
enum { IDLE, PENDING, PAN, HELD, BOX, MOUSE, MINIMAP, TWO, WAIT };
+ (Class)layerClass { return CAMetalLayer.class; }
- (BOOL)canBecomeFirstResponder { return YES; } - (BOOL)hasText { return YES; }
- (UITextAutocorrectionType)autocorrectionType { return UITextAutocorrectionTypeNo; } - (UITextAutocapitalizationType)autocapitalizationType { return UITextAutocapitalizationTypeNone; }
- (UITextSpellCheckingType)spellCheckingType { return UITextSpellCheckingTypeNo; } - (UIKeyboardAppearance)keyboardAppearance { return UIKeyboardAppearanceDark; } - (UIReturnKeyType)returnKeyType { return UIReturnKeyDone; }
- (void)insertText:(NSString *)t { for (NSUInteger i = 0; i < t.length; i++) { unichar u = [t characterAtIndex:i]; if (u == '\n') { key(0x0d); user_post(0x102, 13, 1); [self resignFirstResponder]; } else user_post(0x102, u, 1); } }
- (void)deleteBackward { key(8); user_post(0x102, 8, 1); }
- (CGPoint)game:(CGPoint)p { CGSize s = self.bounds.size; return CGPointMake(p.x * gw / s.width, p.y * gh / s.height); }
- (CGPoint)spot:(UITouch *)t { return [self game:[t locationInView:self]]; }
// The pointer stays off the edges in a battle, where the game would scroll.
- (unsigned)pack:(CGPoint)p { int m = touch_battle() ? 12 : 0, x = p.x, y = p.y; x = x < m ? m : x >= gw - m ? gw - 1 - m : x; y = y < m ? m : y >= gh - m ? gh - 1 - m : y; return x | (unsigned)y << 16; }
- (void)point:(CGPoint)p button:(int)b { panels_pointer(p.x, p.y); user_post(0x200, b, [self pack:p]); }
- (void)rest { dispatch_block_t b = ^{ if (self->mode == IDLE && touch_battle()) [self point:CGPointMake(gw * .5, gh * .42) button:0]; }; after(.15, b); } // otherwise a description would stay open
- (void)click:(CGPoint)p twice:(BOOL)d { unsigned at = [self pack:p]; [self point:p button:0]; after(.04, ^{ user_post(d ? 0x203 : 0x201, 1, at); }); after(.11, ^{ user_post(0x202, 0, at); }); }
- (void)rightClick:(CGPoint)p { unsigned at = [self pack:p]; [self point:p button:0]; after(.04, ^{ user_post(0x204, 2, at); }); after(.11, ^{ user_post(0x205, 0, at); }); }
- (int)look:(CGPoint)p { return panels_hit(p.x, p.y, &gx, &gy); }
- (CGPoint)drag:(CGPoint)p { float x, y; return panels_hit(p.x, p.y, &x, &y) == under ? CGPointMake(x, y) : CGPointMake(gx, gy); }
- (int)fingers:(UIEvent *)e into:(CGPoint *)p { int n = 0; for (UITouch *t in [e touchesForView:self]) if (t.phase != UITouchPhaseEnded && t.phase != UITouchPhaseCancelled) { if (n < 2) p[n] = [t locationInView:self.superview]; n++; } if (n > 1 && p[0].x > p[1].x) { CGPoint q = p[0]; p[0] = p[1]; p[1] = q; } return n; }
// Enlarges the picture around `at` (in the screen's points); it never leaves an empty edge.
- (void)enlarge:(double)f at:(CGPoint)at by:(CGPoint)d { double old = scale; scale = fmin(3, fmax(1, scale * f)); CGPoint c = self.center; double k = scale / old; shift.x = (at.x - c.x) * (1 - k) + shift.x * k + d.x; shift.y = (at.y - c.y) * (1 - k) + shift.y * k + d.y; [self settle]; }
- (void)settle { CGSize b = self.bounds.size; double x = b.width * (scale - 1) / 2, y = b.height * (scale - 1) / 2; shift.x = fmin(x, fmax(-x, shift.x)); shift.y = fmin(y, fmax(-y, shift.y)); self.transform = CGAffineTransformMake(scale, 0, 0, scale, shift.x, shift.y - lift); }
- (void)touchesBegan:(NSSet<UITouch *> *)ts withEvent:(UIEvent *)e {
  CGPoint p[2]; int n = [self fingers:e into:p]; [glide invalidate]; glide = nil;
  if (n == 1) {
    first = ts.anyObject; start = last = [self spot:first]; tapped = [first locationInView:self]; began = CACurrentMediaTime(); battle = touch_battle(); under = [self look:start]; speed = CGPointZero; speedTime = began;
    if (under == ON_MINIMAP && battle) { mode = MINIMAP; [self point:CGPointMake(gx, gy) button:0]; unsigned at = [self pack:CGPointMake(gx, gy)]; after(.05, ^{ user_post(0x204, 2, at); }); return; } // a right click: with touch_apply's option it moves the view there, a left click would send the units. The game must see the pointer arrive first
    mode = PENDING; double b = began; after(HOLD, ^{ if (self->mode == PENDING && self->began == b) [self held]; });
  } else if (n >= 2 && (mode == PENDING || mode == PAN || mode == HELD)) { mode = TWO; moved = zooming = twisting = NO; began = CACurrentMediaTime(); mid = midStart = CGPointMake((p[0].x + p[1].x) / 2, (p[0].y + p[1].y) / 2); span = hypot(p[1].x - p[0].x, p[1].y - p[0].y); angle = atan2(p[1].y - p[0].y, p[1].x - p[0].x); }
}
- (void)held {
  if (!battle) return; mode = HELD; if (under == ON_MAP) { static UIImpactFeedbackGenerator *f; if (!f) f = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleMedium]; [f impactOccurred]; }
  if (under != ON_NOTHING) [self point:CGPointMake(gx, gy) button:0]; // a held button shows its description
}
- (void)touchesMoved:(NSSet<UITouch *> *)ts withEvent:(UIEvent *)e {
  if (mode == TWO) { [self two:e]; return; }
  if (![ts containsObject:first] || mode == IDLE || mode == WAIT) return;
  CGPoint p = [self spot:first]; double far = hypot(p.x - start.x, p.y - start.y) * self.bounds.size.height * scale / gh;
  if (mode == PENDING && far > SLOP) {
    if (battle && (under == ON_MAP || under == ON_NOTHING)) mode = PAN; // from where the finger landed, so nothing is lost
    else if (battle) { mode = WAIT; return; }                           // slid off a button
    else { mode = MOUSE; [self point:start button:0]; user_post(0x201, 1, [self pack:start]); }
  } else if (mode == HELD && far > SLOP) { if (under != ON_MAP) { mode = WAIT; [self rest]; return; } mode = BOX; [self point:start button:0]; user_post(0x201, 1, [self pack:start]); }
  if (mode == PAN) { touch_pan(last.x, last.y, p.x, p.y); double now = CACurrentMediaTime(), t = now - speedTime; if (t > .004) { double k = fmin(1, t / .05); speed.x += ((p.x - last.x) / t - speed.x) * k; speed.y += ((p.y - last.y) / t - speed.y) * k; speedTime = now; } }
  if (mode == BOX || mode == MOUSE) [self point:p button:1];
  if (mode == MINIMAP) [self point:[self drag:p] button:2];
  last = p;
}
- (void)two:(UIEvent *)e {
  CGPoint p[2]; if ([self fingers:e into:p] < 2) return; CGPoint m = CGPointMake((p[0].x + p[1].x) / 2, (p[0].y + p[1].y) / 2); double s = fmax(1, hypot(p[1].x - p[0].x, p[1].y - p[0].y)), a = atan2(p[1].y - p[0].y, p[1].x - p[0].x);
  double turn = remainder(a - angle, 2 * M_PI); if (fabs(turn) > M_PI / 2) { angle = a; turn = 0; } // the fingers changed sides
  if (!moved && hypot(m.x - midStart.x, m.y - midStart.y) > SLOP) moved = YES;
  if (!zooming && fabs(s - span) > SLOP * 1.2) { zooming = moved = YES; span = s; }
  if (!twisting && battle && s > 90 && fabs(turn) > .16) { twisting = moved = YES; angle = a; turn = 0; }
  if (!moved) return;
  if (battle) { CGPoint q = [self game:[self convertPoint:mid fromView:self.superview]], r = [self game:[self convertPoint:m fromView:self.superview]]; touch_pan(q.x, q.y, r.x, r.y); if (zooming) touch_zoom(s / span); if (twisting) { touch_turn(turn); angle = a; } if (zooming) span = s; }
  else { [self enlarge:zooming ? s / span : 1 at:m by:CGPointMake(m.x - mid.x, m.y - mid.y)]; if (zooming) span = s; }
  mid = m;
}
- (void)glide:(CADisplayLink *)l { double t = l.targetTimestamp - l.timestamp, k = exp(-6 * t); touch_pan(gw / 2, gh / 2, gw / 2 + speed.x * t, gh / 2 + speed.y * t); speed.x *= k; speed.y *= k; if (hypot(speed.x, speed.y) < 25 || !touch_battle()) { [glide invalidate]; glide = nil; } }
- (void)touchesEnded:(NSSet<UITouch *> *)ts withEvent:(UIEvent *)e {
  CGPoint p[2]; int left = [self fingers:e into:p]; double now = CACurrentMediaTime(); BOOL mine = [ts containsObject:first]; if (mode != TWO && mode != WAIT && !mine) return;
  int was = mode; mode = left ? WAIT : IDLE; CGPoint at = mine ? [self spot:first] : last;
  if (was == PENDING && under != ON_NOTHING) { static CGPoint before; BOOL twice = now - tapTime < TWICE && hypot(start.x - before.x, start.y - before.y) < 40; before = start; tapTime = twice ? 0 : now; [self click:CGPointMake(gx, gy) twice:twice]; if (battle && under != ON_MAP) [self rest]; }
  else if (was == PAN) { if (now - speedTime < .06 && hypot(speed.x, speed.y) > 150) { double v = hypot(speed.x, speed.y), k = fmin(1, 3000 / v); speed.x *= k; speed.y *= k; glide = [CADisplayLink displayLinkWithTarget:self selector:@selector(glide:)]; [glide addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes]; } }
  else if (was == HELD) [self rest];
  else if (was == BOX || was == MOUSE) { [self point:at button:1]; user_post(0x202, 0, [self pack:at]); }
  else if (was == MINIMAP) { unsigned end = [self pack:[self drag:at]]; after(.1, ^{ user_post(0x205, 0, end); }); [self rest]; }
  else if (was == TWO && !moved && now - began < .35) { if (under != ON_NOTHING) [self rightClick:CGPointMake(gx, gy)]; }
}
- (void)touchesCancelled:(NSSet<UITouch *> *)ts withEvent:(UIEvent *)e { if (mode == MINIMAP) { unsigned end = [self pack:CGPointMake(gx, gy)]; after(.1, ^{ user_post(0x205, 0, end); }); } else if (mode == BOX || mode == MOUSE) user_post(0x202, 0, [self pack:start]); mode = IDLE; }
- (CGPoint)tapped { return tapped; }
@end
static void text_box(int on) { if (on) [view becomeFirstResponder]; else [view resignFirstResponder]; }

// ---- start screen and layout
static NSString *docs(void) { return NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES)[0]; }
// The same app is built for each of the two games; its Info.plist names the game.
static NSString *named(NSString *key) { return [NSBundle.mainBundle objectForInfoDictionaryKey:key]; }
static NSString *program(void) { return [@"Data/" stringByAppendingString:named(@"RA3Program")]; }
static NSString *find_game(void) { // Documents, or any folder in it, that holds the program
  NSFileManager *m = NSFileManager.defaultManager; NSMutableArray *a = [NSMutableArray arrayWithObject:docs()]; for (NSString *n in [m contentsOfDirectoryAtPath:docs() error:nil]) [a addObject:[docs() stringByAppendingPathComponent:n]];
  for (NSString *p in a) if ([m fileExistsAtPath:[p stringByAppendingPathComponent:program()]]) return p; return nil;
}
static NSString *find_dll(NSString *game) { for (NSString *p in @[docs(), game ? game : docs()]) { NSString *f = [p stringByAppendingPathComponent:@"d3dx9_35.dll"]; if ([NSFileManager.defaultManager fileExistsAtPath:f]) return f; } return nil; }
static void *game_thread(void *_) { int r = ra3_main(4, args); dispatch_async(dispatch_get_main_queue(), ^{ [root performSelector:@selector(failed:) withObject:@(r)]; }); return 0; }
@implementation Root { UILabel *text; UIStackView *bar; UIButton *retry; BOOL started; int shown; double keyboard; float commander; }
- (BOOL)prefersStatusBarHidden { return YES; } - (BOOL)prefersHomeIndicatorAutoHidden { return YES; } - (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeAll; } - (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (UIButton *)button:(NSString *)symbol label:(NSString *)l action:(void (^)(void))b {
  UIButtonConfiguration *c = UIButtonConfiguration.filledButtonConfiguration; c.image = [UIImage systemImageNamed:symbol withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:18 weight:UIImageSymbolWeightSemibold]]; c.baseBackgroundColor = [UIColor colorWithWhite:.06 alpha:.72]; c.baseForegroundColor = UIColor.whiteColor; c.background.cornerRadius = 10; c.background.strokeColor = [UIColor colorWithWhite:1 alpha:.25]; c.background.strokeWidth = 1; c.contentInsets = NSDirectionalEdgeInsetsZero;
  UIButton *x = [UIButton buttonWithConfiguration:c primaryAction:[UIAction actionWithHandler:^(UIAction *_) { b(); }]]; x.accessibilityLabel = l; [x.widthAnchor constraintEqualToConstant:46].active = YES; [x.heightAnchor constraintEqualToConstant:44].active = YES; return x; }
- (void)viewDidLoad {
  [super viewDidLoad]; self.view.backgroundColor = UIColor.blackColor; view = [GameView new]; view.multipleTouchEnabled = YES; layer = (CAMetalLayer *)view.layer; view.hidden = YES; [self.view addSubview:view];
  text = [UILabel new]; text.numberOfLines = 0; text.textColor = UIColor.whiteColor; text.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody]; [self.view addSubview:text];
  __weak Root *me = self; retry = [UIButton buttonWithConfiguration:UIButtonConfiguration.filledButtonConfiguration primaryAction:[UIAction actionWithTitle:@"Check again" image:nil identifier:nil handler:^(UIAction *_) { [me begin]; }]]; [self.view addSubview:retry];
  bar = [[UIStackView alloc] initWithArrangedSubviews:@[ [self button:@"line.3.horizontal" label:@"Game menu, or back" action:^{ key(0x1b); }], [self button:@"person.3.fill" label:@"Select all units" action:^{ key('Q'); }], [self button:@"house.fill" label:@"Go to base" action:^{ key('H'); }], [self button:@"xmark" label:@"Cancel or deselect" action:^{ unsigned at = gw / 2 | gh * 2 / 5 << 16; user_post(0x200, 0, at); after(.04, ^{ user_post(0x204, 2, at); }); after(.11, ^{ user_post(0x205, 0, at); }); }], [self button:@"keyboard" label:@"Keyboard" action:^{ if (view.isFirstResponder) [view resignFirstResponder]; else [view becomeFirstResponder]; }] ]];
  bar.spacing = 6; bar.hidden = YES; [self.view addSubview:bar]; root = self; view->scale = 1; shown = -1;
  NSNotificationCenter *nc = NSNotificationCenter.defaultCenter; [nc addObserver:self selector:@selector(keyboard:) name:UIKeyboardWillChangeFrameNotification object:nil]; [nc addObserver:self selector:@selector(keyboard:) name:UIKeyboardWillHideNotification object:nil];
}
- (void)keyboard:(NSNotification *)n { // raise the picture so that the text box stays in sight
  CGRect k = [self.view convertRect:[n.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue] fromView:nil]; double cover = [n.name isEqual:UIKeyboardWillHideNotification] ? 0 : MAX(0, CGRectGetMaxY(self.view.bounds) - k.origin.y); if (k.size.height < 80) cover = 0; // a hardware keyboard's bar
  double y = [view tapped].y * view->scale + (view.bounds.size.height * (1 - view->scale)) / 2 + view->shift.y; view->lift = cover > 0 ? MAX(0, MIN(cover, MAX(y, self.view.bounds.size.height * .5) + 60 - (self.view.bounds.size.height - cover))) : 0; [UIView animateWithDuration:.25 animations:^{ [view settle]; }];
}
- (void)watch:(NSTimer *)t { // the picture has started, a battle began or ended, or the co-commander's panel came or went
  if (atomic_load(&frames) && !text.hidden) { text.hidden = YES; view.hidden = NO; bar.hidden = NO; }
  float c = touch_battle() ? panels_commander() : 0; if (c != commander) { commander = c; [self.view setNeedsLayout]; }
  int b = touch_battle(); if (b == shown || bar.hidden) return; shown = b; for (int i = 1; i < 4; i++) bar.arrangedSubviews[i].hidden = !b; bar.arrangedSubviews[4].hidden = b; if (b) { view->scale = 1; view->shift = CGPointZero; [view settle]; [view resignFirstResponder]; } [self.view setNeedsLayout];
}
- (void)viewWillTransitionToSize:(CGSize)s withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)c { [super viewWillTransitionToSize:s withTransitionCoordinator:c]; [c animateAlongsideTransition:nil completion:^(id x) { [self.view setNeedsLayout]; }]; }
- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews]; CGRect b = self.view.bounds; UIEdgeInsets in = self.view.safeAreaInsets; double w = b.size.width, h = b.size.height, k = MIN(w / gw, h / gh), left = in.left, right = in.right;
  view.transform = CGAffineTransformIdentity; view.frame = CGRectMake((w - gw * k) / 2, (h - gh * k) / 2, gw * k, gh * k); [view settle];
  // Both sides report the space of the camera cut-out, but only one has it; the other needs room for the round corners alone.
  UIInterfaceOrientation o = self.view.window.windowScene.effectiveGeometry.interfaceOrientation; if (o == UIInterfaceOrientationLandscapeRight) right = MIN(right, 20); else if (o == UIInterfaceOrientationLandscapeLeft) left = MIN(left, 20);
  double row = 52; panels_setup(gw, gh, 49 / k, left / k, right / k, row / k);
  BOOL battle = shown == 1; double s = panels_scale * gh / 768 * k, bw = battle ? 4 * 46 + 18 : 2 * 46 + 6;
  if (battle && panels_scale > 1.3) bar.frame = CGRectMake(w - right - s * 112 - bw / 2, 4, bw, 44); else bar.frame = CGRectMake(MAX(MAX(left, 12), battle && commander > 0 ? view.frame.origin.x + commander * k + 8 : 0), 8, bw, 44); // beside the co-commander's panel bar.alpha = battle ? 1 : .6;
  text.frame = CGRectInset(b, MAX(in.left, 40) + 20, 30); retry.frame = CGRectMake(w / 2 - 80, h - 80, 160, 44);
}
- (void)viewDidAppear:(BOOL)a { [super viewDidAppear:a]; if (!win_extra_mode[0]) { // a mode with this screen's shape, 768 lines high as in the smallest layouts the game supports
    CGRect b = self.view.bounds; int x = (int)(768 * b.size.width / b.size.height) & ~7; win_extra_mode[0] = MAX(x, 1024); win_extra_mode[1] = 768; }
  [self begin]; }
- (void)begin {
  if (started) return; NSString *g = find_game(), *d = find_dll(g);
  if (!g || !d) { text.text = [NSString stringWithFormat:@"%@ needs files from your own copy of the game, %@.\n\nConnect this device to your computer and use Red Alert 3 Launcher, or open the device in Finder, choose Files, and drag these onto this app:\n\n%@  Your game folder, with %@ inside\n%@  d3dx9_35.dll, from the DirectX files that came with your game", named(@"CFBundleName"), named(@"RA3Patch"), g ? @"✓" : @"•", program(), d ? @"✓" : @"•"]; return; }
  started = YES; text.text = @"Starting. The first start can take a minute."; retry.hidden = YES; chdir(docs().fileSystemRepresentation); if (!getenv("RA3_LOG_CONSOLE")) { freopen("log.txt", "w", stderr); setvbuf(stderr, 0, _IOLBF, 0); }
  NSString *save = [docs() stringByAppendingPathComponent:@"Saves"]; [NSFileManager.defaultManager createDirectoryAtPath:save withIntermediateDirectories:YES attributes:nil error:nil]; setenv("RA3_SAVE_DIR", save.fileSystemRepresentation, 1);
  game_choose(named(@"RA3Program").UTF8String); cloud_start(save.fileSystemRepresentation, game->saves);
  if (!getenv("RA3_ARGS")) setenv("RA3_ARGS", [NSString stringWithFormat:@"-xres %u -yres %u", win_extra_mode[0], win_extra_mode[1]].UTF8String, 1);
  fprintf(stderr, "screen mode %ux%u, %zu MB may be used\n", win_extra_mode[0], win_extra_mode[1], os_proc_available_memory() >> 20);
  AVAudioSession *s = AVAudioSession.sharedInstance; [s setCategory:AVAudioSessionCategoryPlayback error:nil]; [s setActive:YES error:nil];
  args[0] = "ra3"; args[1] = strdup([g stringByAppendingPathComponent:program()].fileSystemRepresentation); args[2] = strdup(g.fileSystemRepresentation); args[3] = strdup(d.fileSystemRepresentation);
  UIApplication.sharedApplication.idleTimerDisabled = YES; [NSTimer scheduledTimerWithTimeInterval:.1 target:self selector:@selector(watch:) userInfo:nil repeats:YES]; [self setNeedsUpdateOfHomeIndicatorAutoHidden];
  pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 256 << 20); pthread_t t; if (pthread_create(&t, &a, game_thread, 0)) text.text = @"The game thread could not start.";
}
- (void)failed:(NSNumber *)r { view.hidden = YES; bar.hidden = YES; text.hidden = NO; atomic_store(&frames, 0); text.text = [NSString stringWithFormat:@"The game stopped with code %@. Details are in log.txt, next to your game folder.", r]; }
@end

@interface Scene : UIResponder <UIWindowSceneDelegate> @property(nonatomic) UIWindow *window; @end
@implementation Scene
- (void)scene:(UIScene *)s willConnectToSession:(UISceneSession *)x options:(UISceneConnectionOptions *)o { self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)s]; self.window.rootViewController = root ? root : [Root new]; [self.window makeKeyAndVisible]; }
- (void)sceneWillResignActive:(UIScene *)s { atomic_store(&active, false); }
- (void)sceneDidEnterBackground:(UIScene *)s { cloud_sync_now(); }
- (void)sceneDidBecomeActive:(UIScene *)s { atomic_store(&active, true); [AVAudioSession.sharedInstance setActive:YES error:nil]; sound_resume(); }
@end
@interface App : UIResponder <UIApplicationDelegate> @end
@implementation App
- (BOOL)application:(UIApplication *)a didFinishLaunchingWithOptions:(NSDictionary *)o {
  [NSNotificationCenter.defaultCenter addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { if ([n.userInfo[AVAudioSessionInterruptionTypeKey] intValue] == AVAudioSessionInterruptionTypeEnded) { [AVAudioSession.sharedInstance setActive:YES error:nil]; sound_resume(); } }];
  return YES;
}
- (UISceneConfiguration *)application:(UIApplication *)a configurationForConnectingSceneSession:(UISceneSession *)x options:(UISceneConnectionOptions *)o { UISceneConfiguration *c = [UISceneConfiguration configurationWithName:nil sessionRole:x.role]; c.delegateClass = Scene.class; return c; }
- (void)applicationDidReceiveMemoryWarning:(UIApplication *)a { fprintf(stderr, "memory warning, %zu MB left\n", os_proc_available_memory() >> 20); }
@end
int main(int argc, char **argv) { @autoreleasepool { return UIApplicationMain(argc, argv, nil, @"App"); } }
