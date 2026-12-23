// Window functions: one game window and its message queue.
#include "host.h"
#include "window.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#define F(n) static u32 n(Cpu *c)
const char *narrow(Cpu *c, u32 p);
enum { WINDOW = 0x10010 };
static u8 keys[256]; static u32 cursor_x, cursor_y;
static u32 wndproc, userdata, style, focus;
typedef struct { u32 msg, w, l; } Msg; static Msg queue[256]; static unsigned head, tail;
static pthread_mutex_t qm = PTHREAD_MUTEX_INITIALIZER;
static void post(u32 m, u32 w, u32 l) { pthread_mutex_lock(&qm); if (tail - head < 256) queue[tail++ & 255] = (Msg){m, w, l}; pthread_mutex_unlock(&qm); }
// Set 1 scan code for a virtual key, with bit 8 for extended keys, as Windows puts it in bits 16 to 24 of lParam.
static u32 scan(u32 k) {
  static const char row[] = "QWERTYUIOP\0\0\0\0ASDFGHJKL\0\0\0\0\0ZXCVBNM"; if (k >= 'A' && k <= 'Z') for (u32 i = 0; i < sizeof row; i++) if (row[i] == (char)k) return 0x10 + i;
  static const u8 pad[] = {0x52, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0x48, 0x49}; if (k >= 0x60 && k <= 0x69) return pad[k - 0x60]; if (k >= '1' && k <= '9') return k - '1' + 2; if (k >= 0x70 && k <= 0x79) return k - 0x70 + 0x3b;
  switch (k) { case '0': return 0x0b; case 0x1b: return 1; case 8: return 0x0e; case 9: return 0x0f; case 0x0d: return 0x1c; case 0x20: return 0x39; case 0x10: return 0x2a; case 0x11: return 0x1d; case 0x12: return 0x38; case 0x14: return 0x3a; case 0x7a: return 0x57; case 0x7b: return 0x58;
    case 0xbd: return 0x0c; case 0xbb: return 0x0d; case 0xdb: return 0x1a; case 0xdd: return 0x1b; case 0xba: return 0x27; case 0xde: return 0x28; case 0xc0: return 0x29; case 0xdc: return 0x2b; case 0xbc: return 0x33; case 0xbe: return 0x34; case 0xbf: return 0x35;
    case 0x24: return 0x147; case 0x26: return 0x148; case 0x21: return 0x149; case 0x25: return 0x14b; case 0x27: return 0x14d; case 0x23: return 0x14f; case 0x28: return 0x150; case 0x22: return 0x151; case 0x2d: return 0x152; case 0x2e: return 0x153; default: return 0; }
}
void user_post(u32 m, u32 w, u32 l) {
  if (m == 0x100 || m == 0x101) l |= scan(w) << 16;
  switch (m) { case 0x100: keys[w & 255] = 1; break; case 0x101: keys[w & 255] = 0; break; case 0x201: case 0x203: keys[1] = 1; break; case 0x202: keys[1] = 0; break; case 0x204: keys[2] = 1; break; case 0x205: keys[2] = 0; break; }
  if (m >= 0x200 && m < 0x20a) { cursor_x = l & 0xffff; cursor_y = l >> 16; }
  post(m, w, l);
}
static u32 send(Cpu *c, u32 m, u32 w, u32 l) { return wndproc ? call_guest(c, wndproc, 4, (u32[]){WINDOW, m, w, l}) : 0; }
F(imm) { if (getenv("TRACE_INPUT")) fprintf(stderr, "[ime] %08x %x from %08x\n", A(0), A(1), R32(c, c->r[4])); return 0; } F(text_focus) { u32 from = R32(c, c->r[4]); if (from == 0x53ec24) win_text(1); else if (from == 0x53ec5f) win_text(0); return imm(c); } /* patch 1.12 calls this when a text box gains or loses focus */ F(zero) { return 0; } F(one) { return 1; } F(handle) { return 0x10020; } F(window) { return WINDOW; }
F(reg_class) { wndproc = R32(c, A(0) + 4); fprintf(stderr, "window class registered, procedure %08x\n", wndproc); return 0xc001; }
F(create) {
  style = A(3); fprintf(stderr, "window \"%s\" %dx%d\n", A(2) ? narrow(c, A(2)) : "", (s32)A(6), (s32)A(7));
  win_open(A(6), A(7), A(2) ? narrow(c, A(2)) : "");
  u32 cs = guest_alloc(48, 0); u32 v[12] = {A(11), A(10), A(9), A(8), A(7), A(6), A(5), A(4), A(3), A(2), A(1), A(0)}; memcpy(PTR(cs), v, 48);
  if (!send(c, 0x81, 0, cs)) { guest_free(cs); return 0; }
  u32 r = send(c, 1, 0, cs); guest_free(cs); if (r == ~0u) return 0; post(0x1c, 1, 0); post(6, 1, 0); post(7, 0, 0); focus = WINDOW; return WINDOW;
}
F(defproc) { switch (A(1)) { case 0x81: return 1; case 0x14: return 1; default: return 0; } }
F(rect) { int w, h; win_size(&w, &h); u32 v[4] = {0, 0, w, h}; memcpy(PTR(A(1)), v, 16); return 1; }
F(peek) { win_pump(); if (head == tail) return 0; Msg m = queue[head & 255]; u32 v[7] = {WINDOW, m.msg, m.w, m.l, 0, cursor_x, cursor_y}; memcpy(PTR(A(0)), v, 28); if (A(4) & 1) head++; return 1; }
F(get) { while (win_pump(), head == tail) usleep(1000); Msg m = queue[head++ & 255]; u32 v[7] = {WINDOW, m.msg, m.w, m.l, 0, cursor_x, cursor_y}; memcpy(PTR(A(0)), v, 28); return m.msg != 0x12; }
F(dispatch_) { u32 p = A(0); if (getenv("TRACE_INPUT") && R32(c, p + 4) != 0x200) fprintf(stderr, "message %x %x %x\n", R32(c, p + 4), R32(c, p + 8), R32(c, p + 12)); return send(c, R32(c, p + 4), R32(c, p + 8), R32(c, p + 12)); }
F(key) { return A(0) < 256 && keys[A(0)] ? 0xffff8000u : 0; }
F(quit) { post(0x12, A(0), 0); return 0; } F(get_long) { switch ((s32)A(1)) { case -16: return style; case -4: return wndproc; case -21: return userdata; default: return 0; } }
F(focus_get) { return focus; } F(focus_set) { u32 o = focus; focus = A(0); return o; } F(dbl) { return 500; } F(layout) { return 0x04090409; } F(layouts) { if (A(0) && A(1)) W32(c, A(1), 0x04090409); return 1; }
const Host user_imports[] = {
  {"LoadIconA", 8, handle}, {"LoadCursorFromFileA", 4, handle}, {"SetCursor", 4, handle}, {"GetStockObject", 4, handle}, {"RegisterClassW", 4, reg_class}, {"CreateWindowExW", 48, create}, {"DefWindowProcA", 16, defproc}, {"DefWindowProcW", 16, defproc}, {"IsWindowUnicode", 4, one}, {"GetWindowLongA", 8, get_long},
  {"ShowWindow", 8, one}, {"UpdateWindow", 4, one}, {"SetWindowPos", 28, one}, {"SetForegroundWindow", 4, one}, {"SetWindowTextA", 8, one}, {"SetWindowTextW", 8, one}, {"DrawMenuBar", 4, one}, {"GetSystemMenu", 8, zero}, {"DeleteMenu", 12, one}, {"IsIconic", 4, zero}, {"AdjustWindowRect", 12, one}, {"GetClientRect", 8, rect}, {"GetWindowRect", 8, rect},
  {"ClientToScreen", 8, one}, {"ScreenToClient", 8, one}, {"GetFocus", 0, focus_get}, {"SetFocus", 4, focus_set}, {"GetForegroundWindow", 0, window}, {"GetDesktopWindow", 0, handle}, {"PeekMessageA", 20, peek}, {"GetMessageA", 16, get}, {"TranslateMessage", 4, zero}, {"DispatchMessageA", 4, dispatch_}, {"PostQuitMessage", 4, quit},
  {"SetTimer", 16, one}, {"KillTimer", 8, one}, {"ClipCursor", 4, one}, {"GetKeyState", 4, key}, {"GetAsyncKeyState", 4, key}, {"GetDoubleClickTime", 0, dbl}, {"GetKeyboardLayout", 4, layout}, {"GetKeyboardLayoutList", 8, layouts}, {"EnumThreadWindows", 12, one}, {"EnumDisplayDevicesA", 16, zero},
  {"ImmGetContext", 4, zero}, {"ImmCreateContext", 0, zero}, {"ImmAssociateContext", 8, text_focus}, {"ImmReleaseContext", 8, one}, {"ImmDestroyContext", 4, one}, {0}};
