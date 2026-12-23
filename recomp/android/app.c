// The native half of the Android app: game thread, window and touch controls. The Java half is Game.java.
// Points are in dp, measured from the top left corner of the whole screen; (gw, gh) is the size of the game's picture.
#include "clock.h"
#include "touch.h"
#include "window.h"
#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
int ra3_main(int argc, char **argv); void sound_pause(void), sound_resume(void);
static int gw = 1024, gh = 768; static atomic_int frames, text_wanted = -1, ended = -1; static char *args[5];
static double now(void) { return now_ns() * 1e-9; }

// ---- called by the game thread. The window is held while a picture is shown; without one the game waits, which pauses it in the background.
static pthread_mutex_t held_lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t came = PTHREAD_COND_INITIALIZER; static ANativeWindow *window, *previous;
void *win_begin(void *last) { pthread_mutex_lock(&held_lock); while (!window) pthread_cond_wait(&came, &held_lock); if (previous && previous != last) { ANativeWindow_release(previous); previous = 0; } return window; }
void win_end(void) { pthread_mutex_unlock(&held_lock); }
void *win_layer(void) { return 0; }
void win_size(int *w, int *h) { *w = gw; *h = gh; }
void win_open(int w, int h, const char *title) { gw = w; gh = h; }
void win_text(int on) { atomic_store(&text_wanted, on); }
void win_pump(void) { atomic_fetch_add(&frames, 1); win_script(); win_control(); }

// ---- messages that follow a little later, sent by tick()
static struct { double at; unsigned m, w, l; } later[64]; static int nlater;
static void after(double s, unsigned m, unsigned w, unsigned l) { if (nlater < 64) { later[nlater].at = now() + s; later[nlater].m = m; later[nlater].w = w; later[nlater++].l = l; } }
static void key(unsigned k) { user_post(0x100, k, 1); after(.08, 0x101, k, 0xc0000001); }

// ---- touch: the same rules as in ios/app.m
typedef struct { float x, y; } Pt;
enum { IDLE, PENDING, PAN, HELD, BOX, MOUSE, MINIMAP, TWO, WAIT };
static const double HOLD = .35, TWICE = .35; static const float SLOP = 10;
static float vx, vy, vw = 1, vh = 1;                         // where the picture is on the screen, before the enlargement
static float scale = 1, lift; static Pt shift, start, last, mid, mid_start, tapped, speed; static int mode, zooming, twisting, moved, battle, under, gliding, buzz; static float gx, gy; static double began, tap_time, speed_time, glide_time, span, angle, rest_at;
static Pt game(Pt p) { float cx = vx + vw / 2 + shift.x, cy = vy + vh / 2 + shift.y - lift; return (Pt){((p.x - cx) / scale + vw / 2) * gw / vw, ((p.y - cy) / scale + vh / 2) * gh / vh}; }
static unsigned pack(float fx, float fy) { int m = touch_battle() ? 12 : 0, x = fx, y = fy; x = x < m ? m : x >= gw - m ? gw - 1 - m : x; y = y < m ? m : y >= gh - m ? gh - 1 - m : y; return x | (unsigned)y << 16; } // off the edges in a battle, where the game would scroll
static void point(float x, float y, int b) { panels_pointer(x, y); user_post(0x200, b, pack(x, y)); }
static void rest(void) { rest_at = now() + .15; }             // otherwise a description would stay open
static void click(float x, float y, int twice) { unsigned at = pack(x, y); point(x, y, 0); after(.04, twice ? 0x203 : 0x201, 1, at); after(.11, 0x202, 0, at); }
static void right_click(float x, float y) { unsigned at = pack(x, y); point(x, y, 0); after(.04, 0x204, 2, at); after(.11, 0x205, 0, at); }
static Pt dragged(Pt p) { float x, y; return panels_hit(p.x, p.y, &x, &y) == under ? (Pt){x, y} : (Pt){gx, gy}; }
static void settle(void) { float x = vw * (scale - 1) / 2, y = vh * (scale - 1) / 2; shift.x = fminf(x, fmaxf(-x, shift.x)); shift.y = fminf(y, fmaxf(-y, shift.y)); }
static void enlarge(float f, Pt at, Pt by) { float old = scale, cx = vx + vw / 2, cy = vy + vh / 2; scale = fminf(3, fmaxf(1, scale * f)); float k = scale / old; shift.x = (at.x - cx) * (1 - k) + shift.x * k + by.x; shift.y = (at.y - cy) * (1 - k) + shift.y * k + by.y; settle(); }
static void order(Pt *p) { if (p[0].x > p[1].x) { Pt q = p[0]; p[0] = p[1]; p[1] = q; } }
static void down(int n, Pt *p, Pt fresh) {
  gliding = 0;
  if (n == 1) {
    start = last = game(fresh); tapped = fresh; began = now(); battle = touch_battle(); under = panels_hit(start.x, start.y, &gx, &gy); speed = (Pt){0, 0}; speed_time = began;
    if (under == ON_MINIMAP && battle) { mode = MINIMAP; point(gx, gy, 0); after(.05, 0x204, 2, pack(gx, gy)); return; } mode = PENDING;
  } else if (mode == PENDING || mode == PAN || mode == HELD) { order(p); mode = TWO; moved = zooming = twisting = 0; began = now(); mid = mid_start = (Pt){(p[0].x + p[1].x) / 2, (p[0].y + p[1].y) / 2}; span = hypotf(p[1].x - p[0].x, p[1].y - p[0].y); angle = atan2f(p[1].y - p[0].y, p[1].x - p[0].x); }
}
static void two(Pt *p) {
  order(p); Pt m = {(p[0].x + p[1].x) / 2, (p[0].y + p[1].y) / 2}; double s = fmax(1, hypotf(p[1].x - p[0].x, p[1].y - p[0].y)), a = atan2f(p[1].y - p[0].y, p[1].x - p[0].x), turn = remainder(a - angle, 2 * M_PI); if (fabs(turn) > M_PI / 2) { angle = a; turn = 0; } // the fingers changed sides
  if (!moved && hypotf(m.x - mid_start.x, m.y - mid_start.y) > SLOP) moved = 1; if (!zooming && fabs(s - span) > SLOP * 1.2) { zooming = moved = 1; span = s; } if (!twisting && battle && s > 90 && fabs(turn) > .16) { twisting = moved = 1; angle = a; turn = 0; } if (!moved) return;
  if (battle) { Pt q = game(mid), r = game(m); touch_pan(q.x, q.y, r.x, r.y); if (zooming) touch_zoom(s / span); if (twisting) { touch_turn(turn); angle = a; } } else enlarge(zooming ? s / span : 1, m, (Pt){m.x - mid.x, m.y - mid.y}); if (zooming) span = s; mid = m;
}
static void move(int n, Pt *p, Pt first) {
  if (mode == TWO) { if (n >= 2) two(p); return; } if (mode == IDLE || mode == WAIT) return; Pt q = game(first); float far = hypotf(q.x - start.x, q.y - start.y) * vh * scale / gh;
  if (mode == PENDING && far > SLOP) { if (battle && (under == ON_MAP || under == ON_NOTHING)) mode = PAN; else if (battle) { mode = WAIT; return; } else { mode = MOUSE; point(start.x, start.y, 0); user_post(0x201, 1, pack(start.x, start.y)); } }
  else if (mode == HELD && far > SLOP) { if (under != ON_MAP) { mode = WAIT; rest(); return; } mode = BOX; point(start.x, start.y, 0); user_post(0x201, 1, pack(start.x, start.y)); }
  if (mode == PAN) { touch_pan(last.x, last.y, q.x, q.y); double t = now() - speed_time; if (t > .004) { double k = fmin(1, t / .05); speed.x += ((q.x - last.x) / t - speed.x) * k; speed.y += ((q.y - last.y) / t - speed.y) * k; speed_time = now(); } }
  if (mode == BOX || mode == MOUSE) point(q.x, q.y, 1); if (mode == MINIMAP) { Pt d = dragged(q); point(d.x, d.y, 2); } last = q;
}
static void up(int left, Pt at) {
  double t = now(); int was = mode; mode = left ? WAIT : IDLE; Pt q = game(at);
  if (was == PENDING && under != ON_NOTHING) { static Pt before; int twice = t - tap_time < TWICE && hypotf(start.x - before.x, start.y - before.y) < 40; before = start; tap_time = twice ? 0 : t; click(gx, gy, twice); if (battle && under != ON_MAP) rest(); }
  else if (was == PAN) { float v = hypotf(speed.x, speed.y); if (t - speed_time < .06 && v > 150) { float k = fminf(1, 3000 / v); speed.x *= k; speed.y *= k; gliding = 1; glide_time = t; } }
  else if (was == HELD) rest(); else if (was == BOX || was == MOUSE) { point(q.x, q.y, 1); user_post(0x202, 0, pack(q.x, q.y)); } else if (was == MINIMAP) { Pt d = dragged(q); after(.1, 0x205, 0, pack(d.x, d.y)); rest(); }
  else if (was == TWO && !moved && t - began < .35 && under != ON_NOTHING) right_click(gx, gy);
}
static void tick(void) { // on the interface thread, about 60 times a second
  double t = now(); int n = 0; for (int i = 0; i < nlater; i++) if (later[i].at <= t) user_post(later[i].m, later[i].w, later[i].l); else later[n++] = later[i]; nlater = n;
  if (mode == PENDING && battle && t - began > HOLD) { mode = HELD; if (under == ON_MAP) buzz = 1; if (under != ON_NOTHING) point(gx, gy, 0); } // a held button shows its description
  if (rest_at && t > rest_at) { rest_at = 0; if (mode == IDLE && touch_battle()) point(gw * .5f, gh * .42f, 0); }
  if (gliding) { float d = t - glide_time, k = expf(-6 * d); glide_time = t; touch_pan(gw / 2.f, gh / 2.f, gw / 2.f + speed.x * d, gh / 2.f + speed.y * d); speed.x *= k; speed.y *= k; if (hypotf(speed.x, speed.y) < 25 || !touch_battle()) gliding = 0; }
}

// ---- Java
#define J(ret, name) JNIEXPORT ret JNICALL Java_io_github_sausagerolls_redalert3_Game_##name
static char *copy(JNIEnv *e, jstring s) { const char *p = (*e)->GetStringUTFChars(e, s, 0); char *o = strdup(p); (*e)->ReleaseStringUTFChars(e, s, p); return o; }
static void *game_thread(void *_) { int r = ra3_main(4, args); fflush(stderr); atomic_store(&ended, r < 0 ? 1 : r); return 0; }
J(jboolean, start)(JNIEnv *e, jclass k, jstring exe, jstring folder, jstring dll, jstring home, jint w, jint h) {
  char *dir = copy(e, home), path[600]; if (chdir(dir)) return 0; snprintf(path, sizeof path, "%s/environment.txt", dir); FILE *f = fopen(path, "r"); char l[600]; // for tests: lines like TRACE_D3D=1
  if (f) { while (fgets(l, sizeof l, f)) { l[strcspn(l, "\r\n")] = 0; char *q = strchr(l, '='); if (q) { *q = 0; setenv(l, q + 1, 1); } } fclose(f); }
  freopen("log.txt", "w", stderr); setvbuf(stderr, 0, _IOLBF, 0); snprintf(path, sizeof path, "%s/Saves", dir); mkdir(path, 0700); setenv("RA3_SAVE_DIR", path, 1); win_extra_mode[0] = w; win_extra_mode[1] = h; snprintf(l, sizeof l, "-xres %d -yres %d", w, h); setenv("RA3_ARGS", l, 0);
  args[0] = "ra3"; args[1] = copy(e, exe); args[2] = copy(e, folder); args[3] = copy(e, dll); pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 256 << 20); pthread_t t; return !pthread_create(&t, &a, game_thread, 0);
}
J(void, surface)(JNIEnv *e, jclass k, jobject s) { ANativeWindow *w = s ? ANativeWindow_fromSurface(e, s) : 0; pthread_mutex_lock(&held_lock); if (window) { if (previous) ANativeWindow_release(previous); previous = window; } window = w; if (w) pthread_cond_signal(&came); pthread_mutex_unlock(&held_lock); }
J(void, active)(JNIEnv *e, jclass k, jboolean on) { if (on) sound_resume(); else sound_pause(); }
J(void, layout)(JNIEnv *e, jclass k, jfloat x, jfloat y, jfloat w, jfloat h, jfloat left, jfloat right, jfloat row) { vx = x; vy = y; vw = w; vh = h; float s = h / gh; panels_setup(gw, gh, 49 / s, left / s, right / s, row / s); settle(); }
J(void, touch)(JNIEnv *e, jclass k, jint what, jint n, jfloatArray xy) { // what: 0 down, 1 move, 2 up, 3 cancelled; xy: the finger concerned, then all fingers that remain
  jfloat v[24] = {0}; jsize len = (*e)->GetArrayLength(e, xy); (*e)->GetFloatArrayRegion(e, xy, 0, len > 24 ? 24 : len, v); Pt p[12]; memcpy(p, v, sizeof p); static int first_gone;
  if (what == 0) { if (n == 1) first_gone = 0; down(n, p + 1, p[0]); } else if (what == 1) { if (!first_gone || mode == TWO) move(n, p + 1, p[1]); } else if (what == 2) { if (mode == WAIT && n) return; up(n, p[0]); first_gone = n > 0; }
  else { if (mode == MINIMAP) after(.1, 0x205, 0, pack(gx, gy)); else if (mode == BOX || mode == MOUSE) user_post(0x202, 0, pack(start.x, start.y)); mode = IDLE; }
}
J(jint, tick)(JNIEnv *e, jclass k, jfloatArray out) { // bit 0: pictures arrive, 1: battle, 2: vibrate, 3 and 4: a text box opened or closed, 8 and up: exit code + 1
  tick(); float o[6] = {scale, shift.x, shift.y - lift, tapped.y, panels_scale, touch_battle() ? panels_commander() : 0}; (*e)->SetFloatArrayRegion(e, out, 0, 6, o); int t = atomic_exchange(&text_wanted, -1), f = (atomic_load(&frames) > 0) | (touch_battle() ? 2 : 0) | (buzz ? 4 : 0) | (t == 1 ? 8 : 0) | (t == 0 ? 16 : 0); buzz = 0; return f | (atomic_load(&ended) + 1) << 8;
}
J(void, raise)(JNIEnv *e, jclass k, jfloat by) { lift = by; }
J(void, whole)(JNIEnv *e, jclass k) { scale = 1; shift = (Pt){0, 0}; }
J(void, key)(JNIEnv *e, jclass k, jint code) { key(code); }
J(void, letter)(JNIEnv *e, jclass k, jint c) { user_post(0x102, c, 1); }
J(void, cancel)(JNIEnv *e, jclass k) { right_click(gw / 2.f, gh * .4f); }
