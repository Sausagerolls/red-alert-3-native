// Moves the game's camera directly, and enlarges its battle panels when they are drawn.
#include "host.h"
#include "game.h"
#include "touch.h"
#include <math.h>
#include <pthread.h>
#include <string.h>
enum { TARGET = 0x0c, TURN = 0x28, HEIGHT = 0x44, VIEW_ROWS = 0x120, SIZE = 0x18, UP_TO_DATE = 0x2654 }; // in the camera object: look-at point, angle, wanted height, view matrix, screen size, flag that the matrix fits the rest
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static float pans[64][4], zoom_ = 1, turn_; static int npan;
float touch_view[2] = {0, 0};
static unsigned word(unsigned a) { unsigned v; memcpy(&v, G + a, 4); return v; }
int touch_battle(void) { return G && word(game->battle) == 1 && word(game->camera); }
int touch_menu_side(int w, int h) { int side = (w - h * 16 / 9) / 2; return G && !G[game->loaded] && side > 4 ? side : 0; }
void touch_pan(float x0, float y0, float x1, float y1) {
  pthread_mutex_lock(&lock); if (npan == 64) npan = 0; float *p = pans[npan++]; p[0] = x0; p[1] = y0; p[2] = x1; p[3] = y1; pthread_mutex_unlock(&lock);
}
void touch_zoom(float f) { pthread_mutex_lock(&lock); zoom_ *= f; pthread_mutex_unlock(&lock); }
void touch_turn(float r) { pthread_mutex_lock(&lock); turn_ += r; pthread_mutex_unlock(&lock); }
// The ground point under a pixel, relative to the camera, on the level of the look-at point.
static int ground(const float *m, float drop, const unsigned *size, float x, float y, float *out) {
  float a = (2 * x / size[0] - 1) / touch_view[0], b = (1 - 2 * y / size[1]) / touch_view[1], d[3]; for (int i = 0; i < 3; i++) d[i] = m[i] * a + m[4 + i] * b - m[8 + i];
  if (d[2] > -.15f) d[2] = -.15f; // near the horizon the ground would run away
  out[0] = d[0] * drop / -d[2]; out[1] = d[1] * drop / -d[2]; return 1;
}
void touch_apply(Cpu *cpu) { // on the game's thread, once a frame
  if (panels_scale && touch_battle()) G[game->left_orders] = 1; // a tap gives orders, a right click deselects; the player's saved option is not changed
  pthread_mutex_lock(&lock); float p[64][4], z = zoom_, t = turn_; int n = npan; memcpy(p, pans, sizeof p); npan = 0; zoom_ = 1; turn_ = 0; pthread_mutex_unlock(&lock);
  if ((!n && z == 1 && t == 0) || !touch_battle() || !(touch_view[0] > 0)) return;
  unsigned char *c = G + word(game->camera); float at[3], m[12]; unsigned size[2]; memcpy(at, c + TARGET, 12); memcpy(m, c + VIEW_ROWS, 48); memcpy(size, c + SIZE, 8); if (!size[0] || !size[1]) return;
  float eye = -(m[2] * m[3] + m[6] * m[7] + m[10] * m[11]), drop = eye - at[2]; if (!(drop > 10)) return;
  for (int i = 0; i < n; i++) { float a[2], b[2]; ground(m, drop, size, p[i][0], p[i][1], a); ground(m, drop, size, p[i][2], p[i][3], b); at[0] += a[0] - b[0]; at[1] += a[1] - b[1]; }
  if (n) memcpy(c + TARGET, at, 8); // the game keeps the camera inside the map
  if (z != 1) { float h; memcpy(&h, c + HEIGHT, 4); h /= z; h = h < 180 ? 180 : h > 600 ? 600 : h; memcpy(c + HEIGHT, &h, 4); }
  if (t != 0) { float r; memcpy(&r, c + TURN, 4); r = remainderf(r + t, 2 * (float)M_PI); memcpy(c + TURN, &r, 4); }
  // as the game's own setters do: clear the flag, then work out the view again (this = the camera)
  c[UP_TO_DATE] = 0; u32 keep[3] = {cpu->r[0], cpu->r[1], cpu->r[2]}; Xmm x[8]; memcpy(x, cpu->x, sizeof x); cpu->r[1] = word(game->camera); call_guest(cpu, game->view, 0, 0); cpu->r[0] = keep[0]; cpu->r[1] = keep[1]; cpu->r[2] = keep[2]; memcpy(cpu->x, x, sizeof x);
}

// ---- the battle panels. The game draws them for a mouse, along the right edge and in the bottom left corner. Each panel
// is one part of the screen, 768 lines high; in campaigns the co-commander's panel is in the top left corner. it is drawn again elsewhere at another size, and touches there are taken back.
enum { MAP, BUILD, UNIT, MORE, POWERS, COMMANDER, PANELS };
static struct { float r[4]; Place to; int seen, on; } part[PANELS]; static int W, H; float panels_scale; static float pointer[2];
static void put(int i, float x0, float y0, float x1, float y1, float s, float x, float y) { // the part's top left corner goes to x, y
  part[i].r[0] = x0; part[i].r[1] = y0; part[i].r[2] = x1; part[i].r[3] = y1; Place *p = &part[i].to; p->s = s; p->x = x - s * x0; p->y = y - s * y0;
  p->clip[0] = fmaxf(0, floorf(x)); p->clip[1] = fmaxf(0, floorf(y)); p->clip[2] = fminf(W, ceilf(x + s * (x1 - x0))); p->clip[3] = fminf(H, ceilf(y + s * (y1 - y0)));
}
void panels_setup(int w, int h, float finger, float left, float right, float top) {
  W = w; H = h; float u = h / 768.f, s = finger / (50 * u), edge = w - right; s = s < 1 ? 1 : s; float a0 = w - 270 * u, b0 = w - 224 * u, c0 = w - 206 * u, d0 = w - 360 * u;
  if (s > 1.3f) { // a small screen: the map goes to the top left, the other panels fill the right side below `top`
    float most = (h - top) / ((237 + .9f * 169) * u); s = s > most ? most : s; float t = .9f * s, cy = h - t * 169 * u, by = cy - s * 237 * u;
    put(MAP, a0, 0, w, 251 * u, 1.1f, left, 0); put(BUILD, b0, 251 * u, w, 488 * u, s, edge - s * 224 * u, by); put(UNIT, c0, 599 * u, w, h, t, edge - t * 206 * u, cy);
    put(MORE, d0, 700 * u, c0, h, t, edge - t * 360 * u, h - t * 68 * u); put(POWERS, 0, 680 * u, 232 * u, h, 1.4f, left, h - 1.4f * 88 * u);
    put(COMMANDER, 0, 0, 165 * u, 122 * u, 1.25f, left, 1.1f * 251 * u + 6 * u); // below the map, which took its corner
  } else { // a large screen: everything stays in its corner
    s = fminf(s, 1.165f); put(MAP, a0, 0, w, 251 * u, s, edge - s * 270 * u, 0); put(BUILD, b0, 251 * u, w, 488 * u, s, edge - s * 224 * u, s * 251 * u); put(UNIT, c0, 599 * u, w, h, s, edge - s * 206 * u, h - s * 169 * u);
    put(MORE, d0, 700 * u, c0, h, s, edge - s * 360 * u, h - s * 68 * u); put(POWERS, 0, 680 * u, 232 * u, h, s, left, h - s * 88 * u);
    put(COMMANDER, 0, 0, 165 * u, 122 * u, s, left, 0);
  }
  panels_scale = s;
}
void panels_frame(void) { for (int i = 0; i < PANELS; i++) { part[i].on = part[i].seen; part[i].seen = 0; }
  // the row of build tabs belongs to the frame of the map; the grid below it opens and closes
  Place *p = &part[BUILD].to; float *r = part[BUILD].r; r[3] = (part[BUILD].on ? 488 : 293) * H / 768.f; part[BUILD].on = part[MAP].on; p->clip[3] = fminf(H, ceilf(p->s * r[3] + p->y)); }
void panels_pointer(float x, float y) { pointer[0] = x; pointer[1] = y; }
// A panel counts as shown when its frame was drawn in the last picture.
static void notice(const float *b) {
  float u = H / 768.f, w = (b[2] - b[0]) / u, h = (b[3] - b[1]) / u, x = (W - b[0]) / u, y = b[1] / u;
  if (x < 285 && x > 230 && y < 10 && h > 200 && h < 400) part[MAP].seen = 1;
  if (x < 260 && x > 170 && y > 235 && y < 300 && h > 150 && w > 150) part[BUILD].seen = 1;
  if (x < 250 && x > 170 && y > 570 && y < 640 && h > 120) part[UNIT].seen = 1;
  if (x < 380 && x > 260 && y > 680 && w > 90 && h > 40) part[MORE].seen = 1;
  if (b[0] < 6 && y > 650 && w > 150 && w < 300 && h > 60) part[POWERS].seen = 1;
  if (b[0] < 6 && y < 6 && w > 130 && w < 200 && h > 90 && h < 140) part[COMMANDER].seen = 1;
}
int panels_place(const float b[4], Place out[4]) {
  if (!panels_scale || b[2] <= b[0]) return 0; notice(b); int n = 0; float u = H / 768.f;
  if (b[2] - b[0] > W * .5f) return 0;
  for (int i = 0; i < PANELS; i++) { if (!part[i].on) continue; const float *r = part[i].r;
    int across = i == POWERS || i == COMMANDER ? b[2] <= r[2] + 4 : i == MORE ? b[0] >= r[0] - 8 * u : b[0] >= part[MAP].r[0] - 4;
    if (across && b[1] < r[3] && b[3] > r[1] && b[0] < r[2] && b[2] > r[0] && n < 4) out[n++] = part[i].to; }
  if (n) return n;
  // a description opens to the left of its panel: keep it beside the finger's panel and level with the finger
  for (int i = BUILD; i <= MORE; i++) { const float *r = part[i].r; if (!part[i].on || pointer[0] < r[0] || pointer[0] >= r[2] || pointer[1] < r[1] || pointer[1] >= r[3]) continue;
    float x = W - 236 * u; if (b[2] > x + 50 * u || b[0] < x - 300 * u || fabsf(b[1] - pointer[1]) > 200 * u) continue;
    Place p = {1.25f, 0, 0, {0, 0, W, H}}; p.x = part[i].to.clip[0] - 6 - p.s * (x + 46 * u); p.y = part[i].to.s * pointer[1] + part[i].to.y - p.s * pointer[1]; float low = H - 150 * u; if (part[i].to.s * pointer[1] + part[i].to.y > low) p.y = low - p.s * pointer[1]; out[0] = p; return 1; }
  return 0;
}
float panels_commander(void) { return panels_scale && part[COMMANDER].on ? part[COMMANDER].to.clip[2] : 0; }
int panels_hit(float x, float y, float *gx, float *gy) {
  *gx = x; *gy = y; if (!panels_scale) return ON_MAP; float u = H / 768.f;
  for (int i = 0; i < PANELS; i++) if (part[i].on) { const Place *p = &part[i].to; if (x < p->clip[0] || x >= p->clip[2] || y < p->clip[1] || y >= p->clip[3]) continue;
    *gx = (x - p->x) / p->s; *gy = (y - p->y) / p->s; return i == MAP && *gx > W - 212 * u && *gx < W - 14 * u && *gy > 12 * u && *gy < 212 * u ? ON_MINIMAP : ON_PANEL; }
  for (int i = 0; i < PANELS; i++) if (part[i].on) { const float *r = part[i].r; if (x >= r[0] && x < r[2] && y >= r[1] && y < r[3]) return ON_NOTHING; } // the game still has the panel here
  return ON_MAP;
}
