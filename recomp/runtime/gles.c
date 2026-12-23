// IDirect3DDevice9 on OpenGL ES 3.0: textures, buffers, state, draw calls and presentation. Used on Android.
// The game calls from several threads but OpenGL belongs to one, so locking only touches memory; objects are made and filled when a draw needs them.
#ifdef __ANDROID__
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#else
#include "gl_mac.h" // a test build on the Mac, see scripts/link-gles-mac.sh
#endif
#include "d3dstate.h"
#include "bc.h"
#include "clock.h"
#include <pthread.h>
typedef struct { u32 lo, hi; } Span;
typedef struct Res { int kind, level, face; u32 guest, w, h, d, levels, format, usage, pool, size, type; struct Res *parent; u8 *blocks[6 * 16]; u16 dirty[6]; u8 open[6 * 16]; u32 at[6 * 16], how[6 * 16]; u32 lock, lockflags, lockat, lockn, shadow; u64 used, locked; Element el[32]; int nel; u32 *code; size_t words; SlInfo info; State *state;
  u32 id; GLuint tex, buf; Span span; int fresh, edited; } Res;
enum { IDS = 1 << 18 };
static Res **all; static u32 next_id = 1, freed[IDS], nfreed; static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static struct { Res **r; int n, cap; } dying[4];
static u32 self_, d3d_, params[14]; static Res *back, *depth0, *rt[4], *ds; static u64 frame = 8; static int trace_d3d; static double started;
#define nil ((void *)0)
static Res *get(u32 id) { return id && id < IDS ? all[id] : nil; }
#include "d3dobjects.h"
static u32 number(void) { return nfreed > 4096 ? freed[--nfreed] : next_id < IDS ? next_id++ : nfreed ? freed[--nfreed] : 0; }

// ---- formats
#define CC(a, b, d, e) ((u32)(a) | (b) << 8 | (d) << 16 | (u32)(e) << 24)
enum { RAW, FROM_1555, FROM_4444, NORM16, SNORM16, X4 = GL_COMPRESSED_RGB_S3TC_DXT1_EXT };
typedef struct { u32 d3d, in, fmt, type; u8 block, bytes; const char *swz; int how, ch; } Fmt;   // swz: what a shader reads as red, green, blue and alpha
static const Fmt formats[] = {
  {21, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 1, 4, "bgra"}, {22, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 1, 4, "bgr1"}, {32, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 1, 4, "rgba"}, {33, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 1, 4, "rgb1"},
  {23, GL_RGB565, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, 1, 2, "rgb1"}, {25, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 1, 2, "rgba", FROM_1555}, {24, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 1, 2, "rgb1", FROM_1555}, {26, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 1, 2, "rgba", FROM_4444},
  {28, GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1, 1, "000r"}, {50, GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1, 1, "rrr1"}, {51, GL_RG8, GL_RG, GL_UNSIGNED_BYTE, 1, 2, "rrrg"}, {60, GL_RG8_SNORM, GL_RG, GL_BYTE, 1, 2, "rg11"}, {63, GL_RGBA8_SNORM, GL_RGBA, GL_BYTE, 1, 4, "rgba"}, {35, GL_RGB10_A2, GL_RGBA, GL_UNSIGNED_INT_2_10_10_10_REV, 1, 4, "bgra"},
  {111, GL_R16F, GL_RED, GL_HALF_FLOAT, 1, 2, "r111"}, {112, GL_RG16F, GL_RG, GL_HALF_FLOAT, 1, 4, "rg11"}, {113, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, 1, 8, "rgba"}, {114, GL_R32F, GL_RED, GL_FLOAT, 1, 4, "r111"}, {115, GL_RG32F, GL_RG, GL_FLOAT, 1, 8, "rg11"}, {116, GL_RGBA32F, GL_RGBA, GL_FLOAT, 1, 16, "rgba"},
  {81, GL_R16F, GL_RED, GL_FLOAT, 1, 2, "rrr1", NORM16, 1}, {34, GL_RG16F, GL_RG, GL_FLOAT, 1, 4, "rg11", NORM16, 2}, {36, GL_RGBA16F, GL_RGBA, GL_FLOAT, 1, 8, "rgba", NORM16, 4}, {64, GL_RG16F, GL_RG, GL_FLOAT, 1, 4, "rg11", SNORM16, 2}, {110, GL_RGBA16F, GL_RGBA, GL_FLOAT, 1, 8, "rgba", SNORM16, 4},
  {CC('D', 'X', 'T', '1'), GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 0, 0, 4, 8, "rgba"}, {CC('D', 'X', 'T', '3'), GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 0, 0, 4, 16, "rgba"}, {CC('D', 'X', 'T', '5'), GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 0, 4, 16, "rgba"}, {CC('D', 'X', 'T', '2'), GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 0, 0, 4, 16, "rgba"}, {CC('D', 'X', 'T', '4'), GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 0, 4, 16, "rgba"},
  {71, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, 1, 4, "rrr1"}, {75, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, 1, 4, "rrr1"}, {77, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, 1, 4, "rrr1"}, {80, GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, 1, 2, "rrr1"}};
static const Fmt *fmt(u32 f) { for (unsigned i = 0; i < sizeof formats / sizeof *formats; i++) if (formats[i].d3d == f) return &formats[i]; return 0; }
static u32 pitch(const Fmt *f, u32 w) { return (w + f->block - 1) / f->block * f->bytes; }
static u32 rows(const Fmt *f, u32 h) { return (h + f->block - 1) / f->block; }
static int is_depth(const Fmt *f) { return f->fmt == GL_DEPTH_STENCIL; }

// ---- objects
static Res *make(int kind) { Res *r = calloc(1, sizeof *r); r->kind = kind; return r; }
static u32 wrap(Res *r, const Host *methods, u32 *vt) { pthread_mutex_lock(&lock); u32 id = number(); if (!id) { fprintf(stderr, "[d3d] too many objects\n"); abort(); } r->id = id; all[id] = r; pthread_mutex_unlock(&lock); r->guest = com_new(methods, vt, id); return r->guest; }
static void retire(u32 id) {
  pthread_mutex_lock(&lock); Res *r = get(id); int bound = 0; for (int i = TEX; i < STREAM + 64; i++) if (cur[i] == id) bound = 1;
  if (r) { r->guest = 0; if (!bound) { int q = frame & 3; if (dying[q].n == dying[q].cap) dying[q].r = realloc(dying[q].r, sizeof(Res *) * (dying[q].cap = dying[q].cap * 2 + 64)); dying[q].r[dying[q].n++] = r; all[id] = nil; } } pthread_mutex_unlock(&lock);
}
static void forget_texture(GLuint t), forget_frames(GLuint t); static void forget_pair(u32 id);
static void bury(int q) { // on the drawing thread, some frames after the release
  pthread_mutex_lock(&lock); int n = dying[q].n; Res **list = dying[q].r; dying[q].r = 0; dying[q].n = dying[q].cap = 0; pthread_mutex_unlock(&lock);
  for (int i = 0; i < n; i++) { Res *r = list[i]; if (r == back || r == depth0 || r == ds || r == rt[0] || r == rt[1] || r == rt[2] || r == rt[3]) continue;
    if (r->tex) { forget_texture(r->tex); forget_frames(r->tex); glDeleteTextures(1, &r->tex); } if (r->buf) glDeleteBuffers(1, &r->buf); if (r->kind == VSHADER || r->kind == PSHADER || r->kind == DECL) forget_pair(r->id); if (r->shadow) guest_free(r->shadow); for (int k = 0; k < 96; k++) free(r->blocks[k]);
    free(r->code); free(r->state); pthread_mutex_lock(&lock); freed[nfreed++] = r->id; pthread_mutex_unlock(&lock); free(r); } free(list);
}

// ---- the context belongs to one thread at a time; the game may move its drawing to another thread between pictures
static EGLDisplay dpy; static EGLConfig conf; static EGLContext ctx; static EGLSurface small, surf; static void *shown_on; static pthread_t owner; static int owned; static pthread_mutex_t turn_lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t turn_free = PTHREAD_COND_INITIALIZER;
static void own(void) {
  if (owned && pthread_equal(owner, pthread_self())) return; pthread_mutex_lock(&turn_lock); while (owned) pthread_cond_wait(&turn_free, &turn_lock); owner = pthread_self(); owned = 1; pthread_mutex_unlock(&turn_lock); static pthread_t told; if (trace_d3d && !pthread_equal(told, owner)) fprintf(stderr, "[d3d] drawing on thread %lx\n", (unsigned long)(uintptr_t)(told = owner));
  if (!eglMakeCurrent(dpy, surf ? surf : small, surf ? surf : small, ctx)) fprintf(stderr, "[d3d] the context did not move: %x\n", eglGetError());
}
static void disown(void) { if (!owned || !pthread_equal(owner, pthread_self())) return; eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); pthread_mutex_lock(&turn_lock); owned = 0; pthread_cond_signal(&turn_free); pthread_mutex_unlock(&turn_lock); }

// ---- buffers
static void buf_make(Res *r) { r->fresh = 1; r->span.lo = ~0u; }
static void buf_put(Res *r) { pthread_mutex_lock(&lock); if (r->lockat < r->span.lo) r->span.lo = r->lockat; if (r->lockat + r->lockn > r->span.hi) r->span.hi = r->lockat + r->lockn; if (!(r->lockflags & 0x1000)) r->fresh = 1; pthread_mutex_unlock(&lock); }
static GLuint bound_ab, bound_eb, bound_ub[2]; static void array_buffer(GLuint b) { if (b != bound_ab) glBindBuffer(GL_ARRAY_BUFFER, bound_ab = b); }
static void buf_ready(Res *r) { // brings the GPU's copy up to date; a buffer that queued work may still read is replaced, unless the game promised not to touch that part
  if (r->buf && r->span.lo == ~0u && !r->fresh) return; pthread_mutex_lock(&lock); Span s = r->span; int fresh = r->fresh; r->span = (Span){~0u, 0}; r->fresh = 0; pthread_mutex_unlock(&lock); if (r->buf && s.lo == ~0u) return;
  int made = !r->buf; if (made) glGenBuffers(1, &r->buf); array_buffer(r->buf); GLenum use = r->usage & 0x200 ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW;
  if (made || (fresh && r->used + FRAMES >= frame)) { glBufferData(GL_ARRAY_BUFFER, r->size, PTR(r->shadow), use); return; }
  if (fresh) { glBufferSubData(GL_ARRAY_BUFFER, s.lo, s.hi - s.lo, PTR(r->shadow + s.lo)); return; }
  void *p = glMapBufferRange(GL_ARRAY_BUFFER, s.lo, s.hi - s.lo, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT); if (p) { memcpy(p, PTR(r->shadow + s.lo), s.hi - s.lo); glUnmapBuffer(GL_ARRAY_BUFFER); } else glBufferSubData(GL_ARRAY_BUFFER, s.lo, s.hi - s.lo, PTR(r->shadow + s.lo));
}
// Data that lives for one draw goes through a buffer that is filled from start to end, then replaced.
typedef struct { GLenum target; GLuint id; u32 at, size, turns; } Stream; static Stream verts_up = {GL_ARRAY_BUFFER, 0, 0, 4 << 20}, index_up = {GL_ELEMENT_ARRAY_BUFFER, 0, 0, 1 << 20}, block_up = {GL_UNIFORM_BUFFER, 0, 0, 8 << 20};
static void bind_stream(Stream *s) { if (s->target == GL_ARRAY_BUFFER) array_buffer(s->id); else if (s->target == GL_ELEMENT_ARRAY_BUFFER) { if (bound_eb != s->id) glBindBuffer(s->target, bound_eb = s->id); } else glBindBuffer(s->target, s->id); }
static u32 stream_push(Stream *s, const void *a, u32 na, const void *b, u32 nb, u32 room, u32 align) {
  if (!s->id) { glGenBuffers(1, &s->id); s->at = s->size; } bind_stream(s); if (room < na + nb) room = na + nb; u32 at = (s->at + align - 1) / align * align;
  if (at + room > s->size) { s->turns++; if (room > s->size) s->size = room * 2; glBufferData(s->target, s->size, 0, GL_STREAM_DRAW); at = 0; } s->at = at + room;
  u8 *p = glMapBufferRange(s->target, at, room, GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT | GL_MAP_INVALIDATE_RANGE_BIT); if (p) { memcpy(p, a, na); if (nb) memcpy(p + na, b, nb); glUnmapBuffer(s->target); } return at;
}

// ---- textures
static int no_bc, no_float_filter, has_border, has_aniso, has_decode, small_textures; // what the graphics chip lacks or offers
static int decoded(const Res *r, const Fmt *f) { return f->block == 4 && (no_bc || r->kind == VOLUME); }
static u32 create_tex(Cpu *c, Res *r) {
  const Fmt *f = fmt(r->format); if (!f || !r->w || !r->h) { fprintf(stderr, "[d3d] texture format %x (%ux%u) refused\n", r->format, r->w, r->h); return INVALIDCALL; }
  if (!r->levels) { u32 m = r->w > r->h ? r->w : r->h; if (r->d > m) m = r->d; while (m >> r->levels) r->levels++; if (r->usage & 0x400 || is_depth(f)) r->levels = 1; } if (r->levels > 16) r->levels = 16; r->type = f->bytes; return 0;
}
static GLenum target_of(const Res *r) { return r->kind == CUBE ? GL_TEXTURE_CUBE_MAP : r->kind == VOLUME ? GL_TEXTURE_3D : GL_TEXTURE_2D; }
static GLuint unit_tex[20]; static int unit_now = -1; static void unit(int u) { if (unit_now != u) glActiveTexture(GL_TEXTURE0 + (unit_now = u)); }
static void forget_texture(GLuint t) { for (int i = 0; i < 20; i++) if (unit_tex[i] == t) unit_tex[i] = 0; }
static void bind_tex(int u, GLenum target, GLuint t) { if (unit_tex[u] == t) return; unit(u); glBindTexture(target, t); unit_tex[u] = t; }
static GLint swz(char k) { switch (k) { case 'r': return GL_RED; case 'g': return GL_GREEN; case 'b': return GL_BLUE; case 'a': return GL_ALPHA; case '1': return GL_ONE; default: return GL_ZERO; } }
static u32 top_of(const Res *r, const Fmt *f) { return decoded(r, f) && small_textures && r->pool != 2 && r->levels > 3 && r->w * r->h >= 512 * 512 && r->kind != VOLUME ? 1 : 0; } // a decoded texture takes 4 to 8 times the memory: leave out its largest level
static void convert(const Fmt *f, const u8 *s, u8 *o, u32 n) { // n pixels
  for (u32 i = 0; i < n; i++) { u16 v; memcpy(&v, s + 2 * i, 2);
    if (f->how == FROM_1555) { u32 a = v >> 10 & 31, b = v >> 5 & 31, d = v & 31; o[4 * i] = a << 3 | a >> 2; o[4 * i + 1] = b << 3 | b >> 2; o[4 * i + 2] = d << 3 | d >> 2; o[4 * i + 3] = v >> 15 ? 255 : 0; }
    else if (f->how == FROM_4444) { o[4 * i] = (v >> 8 & 15) * 17; o[4 * i + 1] = (v >> 4 & 15) * 17; o[4 * i + 2] = (v & 15) * 17; o[4 * i + 3] = (v >> 12) * 17; } }
}
static void upload(Res *r, const Fmt *f, int face, int level) {
  u8 *b = r->blocks[face * 16 + level]; u32 top = top_of(r, f); if (!b || (u32)level < top) return; u32 w = dim(r->w, level), h = dim(r->h, level), d = r->kind == VOLUME ? dim(r->d, level) : 1, n = pitch(f, w) * rows(f, h) * d; GLenum t = r->kind == CUBE ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + face : target_of(r); int at = level - top; void *made = 0; GLenum form = f->fmt, type = f->type; u32 row = 0;
  if (f->block == 4 && !decoded(r, f)) { glCompressedTexSubImage2D(t, at, 0, 0, w, h, f->in, n, b); return; }
  if (f->block == 4) { u32 q; b = made = bc_decode(f->bytes, f->in == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, b, w, h, d, &q); form = GL_RGBA; type = GL_UNSIGNED_BYTE; row = q / 4; if (d > 1) glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, (h + 3) / 4 * 4); }
  else if (f->how == NORM16 || f->how == SNORM16) { u32 k = n / 2; float *o = made = malloc(4 * k); for (u32 i = 0; i < k; i++) { u16 v; memcpy(&v, b + 2 * i, 2); o[i] = f->how == NORM16 ? v / 65535.f : fmaxf((s16)v / 32767.f, -1); } b = made; }
  else if (f->how) { made = malloc(2 * n); convert(f, b, made, n / 2); b = made; }
  glPixelStorei(GL_UNPACK_ROW_LENGTH, row); if (r->kind == VOLUME) glTexSubImage3D(t, at, 0, 0, 0, w, h, d, form, type, b); else glTexSubImage2D(t, at, 0, 0, w, h, form, type, b); if (d > 1) glPixelStorei(GL_UNPACK_IMAGE_HEIGHT, 0); free(made);
}
static void tex_ready(Res *r) { // makes the texture and sends the levels that changed; leaves it bound to unit 19
  int any = 0; for (int i = 0; i < 6; i++) any |= r->dirty[i]; if (r->tex && !any) return; const Fmt *f = fmt(r->format); GLenum t = target_of(r); unit(19);
  if (!r->tex) { u32 top = top_of(r, f); GLenum in = decoded(r, f) ? GL_RGBA8 : f->in; glGenTextures(1, &r->tex); glBindTexture(t, unit_tex[19] = r->tex); int target = (r->usage & 1) != 0; // targets hold colours in natural order
    if (r->kind == VOLUME) glTexStorage3D(t, r->levels, in, r->w, r->h, r->d); else glTexStorage2D(t, r->levels - top, in, dim(r->w, top), dim(r->h, top)); const char *s = target ? (f->swz[3] == '1' && f->swz[0] != 'r' ? "rgb1" : f->swz[0] == 'b' ? "rgba" : f->swz) : f->swz;
    static const GLenum which[] = {GL_TEXTURE_SWIZZLE_R, GL_TEXTURE_SWIZZLE_G, GL_TEXTURE_SWIZZLE_B, GL_TEXTURE_SWIZZLE_A}; for (int i = 0; i < 4; i++) glTexParameteri(t, which[i], swz(s[i])); glTexParameteri(t, GL_TEXTURE_MAX_LEVEL, r->levels - top - 1); GLenum e = glGetError(); if (e) fprintf(stderr, "[d3d] texture %ux%u format %x: error %x\n", r->w, r->h, r->format, e); }
  else glBindTexture(t, unit_tex[19] = r->tex);
  for (int k = 0; k < 6; k++) { pthread_mutex_lock(&lock); u32 m = r->dirty[k]; r->dirty[k] = 0; pthread_mutex_unlock(&lock); for (int l = 0; m; l++, m >>= 1) if (m & 1) upload(r, f, k, l); }
}
static u32 lock_level(Cpu *c, Res *t, int face, int level, u32 out, u32 rect, u32 flags, int box) {
  const Fmt *f = fmt(t->format); u32 w = dim(t->w, level), h = dim(t->h, level), d = t->kind == VOLUME ? dim(t->d, level) : 1, p = pitch(f, w), n = p * rows(f, h); if (t->usage & 3 || level >= (int)t->levels) return INVALIDCALL; int k = face * 16 + level; if (t->open[k]) return INVALIDCALL;
  u32 g = guest_alloc(n * d, 0); if (!g) return 0x8007000e; pthread_mutex_lock(&lock); u8 *b = t->blocks[k]; if (!b) { memset(PTR(g), 0, n * d); if (t->fresh) ONCE("a texture was locked after its copy was dropped: %ux%u, %u levels, format %x\n", t->w, t->h, t->levels, t->format); } else if (!(flags & 0x2000)) memcpy(PTR(g), b, n * d); pthread_mutex_unlock(&lock);
  if (rect || t->tex) t->edited = 1; t->open[k] = 1; t->at[k] = g; t->how[k] = flags; u32 at = g; if (rect) at += (box ? R32(c, rect + 16) * n : 0) + R32(c, rect + 4) / f->block * p + R32(c, rect) / f->block * f->bytes;
  W32(c, out, p); if (box) { W32(c, out + 4, n); W32(c, out + 8, at); } else W32(c, out + 4, at); return 0;
}
static u32 unlock_level(Res *t, int face, int level) {
  int k = face * 16 + level; if (level >= 16 || !t->open[k]) return INVALIDCALL; const Fmt *f = fmt(t->format); u32 g = t->at[k], d = t->kind == VOLUME ? dim(t->d, level) : 1, n = pitch(f, dim(t->w, level)) * rows(f, dim(t->h, level)) * d; t->open[k] = 0;
  if (!(t->how[k] & 0x10)) { pthread_mutex_lock(&lock); if (!t->blocks[k]) t->blocks[k] = malloc(n); memcpy(t->blocks[k], PTR(g), n); t->dirty[face] |= 1u << level; t->locked = frame; pthread_mutex_unlock(&lock); } guest_free(g); return 0;
}
// The game loads most DXT textures once. Their copies are dropped after they reached the graphics chip; textures without smaller levels keep theirs, because the game
// writes letters into some of them later, and so do those it has locked in part or again.
static void drop_copies(void) {
  static u32 at = 1; for (int k = 0; k < 400; k++, at++) { if (at >= next_id) at = 1; Res *r = get(at); if (!r || r->kind != TEXTURE || r->pool == 2 || r->levels < 2 || r->edited || r->usage & 0x200 || !r->tex || r->dirty[0]) continue; const Fmt *f = fmt(r->format); if (f->block != 4 || r->fresh || r->locked + 120 > frame) continue;
    pthread_mutex_lock(&lock); int busy = r->dirty[0]; for (int l = 0; l < 16; l++) busy |= r->open[l]; if (!busy) for (int l = 0; l < 16; l++) { free(r->blocks[l]); r->blocks[l] = 0; r->fresh = 1; } pthread_mutex_unlock(&lock); }
}
static void peek(Res *t, u32 px[4]) { if (t->blocks[0]) memcpy(px, t->blocks[0], fmt(t->format)->bytes); }

// ---- programs
#define LOGGED(kind, id) { char m[1500]; m[0] = 0; glGet##kind##InfoLog(id, sizeof m, 0, m); fprintf(stderr, "[d3d] %s\n", m); }
typedef struct { u32 vs, ps, bgra; GLuint id; int used[20]; } Prog; static Prog *progs; static u32 nprog, capprog, hash[8192]; static Prog *prog_now;
static GLuint shader(Res *r, GLenum kind, u32 bgra) {
  static char text[1 << 19]; size_t n = sl_translate_gl(r->code, r->words, bgra, text, sizeof text, &r->info); if (!n) { fprintf(stderr, "[d3d] shader translate: %s\n", r->info.error); return 0; } text[n] = 0;
  GLuint s = glCreateShader(kind); glShaderSource(s, 2, (const char *[]){sl_prelude_gl, text}, 0); glCompileShader(s); GLint good; glGetShaderiv(s, GL_COMPILE_STATUS, &good); if (!good) { LOGGED(Shader, s) if (trace_d3d) fputs(text, stderr); glDeleteShader(s); return 0; } return s;
}
static u32 slot_of(u32 vs, u32 ps, u32 bgra) { return ((vs * 2654435761u ^ ps * 40503u ^ bgra * 977u) >> 7) & 8191; }
static void rehash(void) { memset(hash, 0, sizeof hash); for (u32 i = 0; i < nprog; i++) { u32 k = slot_of(progs[i].vs, progs[i].ps, progs[i].bgra); while (hash[k]) k = (k + 1) & 8191; hash[k] = i + 1; } }
static Prog *program(Res *vs, Res *ps, u32 bgra) {
  u32 k = slot_of(vs->id, ps->id, bgra); for (; hash[k]; k = (k + 1) & 8191) { Prog *p = progs + hash[k] - 1; if (p->vs == vs->id && p->ps == ps->id && p->bgra == bgra) return p->id ? p : 0; }
  if (nprog == capprog) { ptrdiff_t now = prog_now ? prog_now - progs : -1; progs = realloc(progs, sizeof *progs * (capprog = capprog * 2 + 256)); prog_now = now < 0 ? 0 : progs + now; } Prog *p = progs + nprog++; *p = (Prog){vs->id, ps->id, bgra}; hash[k] = nprog;
  GLuint a = shader(vs, GL_VERTEX_SHADER, bgra), b = shader(ps, GL_FRAGMENT_SHADER, 0); if (!a || !b) return 0; GLuint id = glCreateProgram(); glAttachShader(id, a); glAttachShader(id, b); glLinkProgram(id); glDeleteShader(a); glDeleteShader(b); GLint good; glGetProgramiv(id, GL_LINK_STATUS, &good); if (!good) { LOGGED(Program, id) return 0; }
  p->id = id; glUseProgram(id); prog_now = p; for (int i = 0; i < 20; i++) { char s[8]; sprintf(s, "tex%d", i < 16 ? i : i - 16); if (i < 16 ? ps->info.sampler[i] : vs->info.sampler[i - 16]) { if (i >= 16 && ps->info.sampler[i - 16]) ONCE("a vertex texture shares its number with a pixel texture\n"); glUniform1i(glGetUniformLocation(id, s), i); } }
  GLuint q = glGetUniformBlockIndex(id, "VertexBlock"); if (q != GL_INVALID_INDEX) glUniformBlockBinding(id, q, 0); q = glGetUniformBlockIndex(id, "PixelBlock"); if (q != GL_INVALID_INDEX) glUniformBlockBinding(id, q, 1); return p;
}
static u32 decl_seen; static void forget_pair(u32 id) { u32 n = 0; decl_seen = 0; for (u32 i = 0; i < nprog; i++) { if (progs[i].vs == id || progs[i].ps == id) { if (progs[i].id) glDeleteProgram(progs[i].id); continue; } progs[n++] = progs[i]; } if (n != nprog) { nprog = n; prog_now = 0; rehash(); } }

// ---- render targets
typedef struct { GLuint tex[5]; u8 level[5], face[5]; GLuint id; } Frame; static Frame frames[256]; static int nframes; static GLuint fb_now = ~0u; static int pass_ok;
static void end_pass(void) { pass_ok = 0; } static void flush(int wait) { end_pass(); if (wait) glFinish(); else glFlush(); }
static void bind_fb(GLuint f) { if (fb_now != f) glBindFramebuffer(GL_FRAMEBUFFER, fb_now = f); }
static void attach(GLenum fb, GLenum at, Res *t, int level, int face) { glFramebufferTexture2D(fb, at, t->kind == CUBE ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + face : GL_TEXTURE_2D, t->tex, level); }
static GLuint frame_of(Res *const color[4], Res *depth) {
  Frame k; memset(&k, 0, sizeof k); for (int i = 0; i < 5; i++) { Res *r = i < 4 ? color[i] : depth; if (!r) continue; Res *t = texof(r); if (i < 4 && !(t->usage & 1)) continue; tex_ready(t); k.tex[i] = t->tex; k.level[i] = r->level; k.face[i] = r->face; }
  for (int i = 0; i < nframes; i++) if (!memcmp(&frames[i], &k, offsetof(Frame, id))) return frames[i].id;
  if (nframes == 256) { for (int i = 0; i < 256; i++) glDeleteFramebuffers(1, &frames[i].id); nframes = 0; } glGenFramebuffers(1, &k.id); bind_fb(k.id); GLenum list[4] = {0}; int n = 0;
  for (int i = 0; i < 4; i++) if (k.tex[i]) { attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, texof(color[i]), k.level[i], k.face[i]); list[i] = GL_COLOR_ATTACHMENT0 + i; n = i + 1; } if (k.tex[4]) attach(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, texof(depth), k.level[4], k.face[4]); glDrawBuffers(n ? n : 1, n ? list : (GLenum[]){GL_NONE});
  GLenum e = glCheckFramebufferStatus(GL_FRAMEBUFFER); if (e != GL_FRAMEBUFFER_COMPLETE) { Res *t = color[0] ? texof(color[0]) : 0; fprintf(stderr, "[d3d] render target %x %ux%u is incomplete: %x\n", t ? t->format : 0, t ? t->w : 0, t ? t->h : 0, e); } frames[nframes++] = k; return k.id;
}
static void forget_frames(GLuint t) { for (int i = 0; i < nframes; i++) for (int k = 0; k < 5; k++) if (frames[i].tex[k] == t) { if (fb_now == frames[i].id) bind_fb(0); glDeleteFramebuffers(1, &frames[i].id); frames[i--] = frames[--nframes]; break; } }
static int begin_pass(void) { // a depth buffer of another size than the picture cannot be attached here, but Direct3D allows a larger one
  if (pass_ok) return 1; if (!rt[0]) return 0; Res *d = ds; if (d && (dim(texof(d)->w, d->level) != dim(texof(rt[0])->w, rt[0]->level) || dim(texof(d)->h, d->level) != dim(texof(rt[0])->h, rt[0]->level))) ONCE("depth buffer and picture differ in size\n"); bind_fb(frame_of(rt, d)); return pass_ok = 1;
}
static int scissor_now[4] = {-1}, view_now[4] = {-1}; static float range_now[2] = {-1, -1};
static void scissor(int x, int y, int w, int h) { int k[4] = {x, y, w, h}; if (memcmp(k, scissor_now, 16)) { memcpy(scissor_now, k, 16); glScissor(x, y, w, h); } }
static void viewport(int x, int y, int w, int h) { int k[4] = {x, y, w, h}; if (memcmp(k, view_now, 16)) { memcpy(view_now, k, 16); glViewport(x, y, w, h); } }
static void region(const double v[4], float near, float far, const s32 r[4]) { int x = lround(v[0]), y = lround(v[1]); viewport(x, y, lround(v[0] + v[2]) - x, lround(v[1] + v[3]) - y); if (range_now[0] != near || range_now[1] != far) glDepthRangef(range_now[0] = near, range_now[1] = far); scissor(r[0], r[1], r[2] - r[0], r[3] - r[1]); }

// ---- fixed state: applied when the words behind it change
static u32 rs_seen[256]; static int rs_known; static int changed(const u8 *r, int n) { int d = !rs_known; for (int i = 0; i < n; i++) if (rs_seen[r[i]] != cur[RS + r[i]]) { rs_seen[r[i]] = cur[RS + r[i]]; d = 1; } return d; }
static void forget_state(void) { rs_known = 0; }
static void cap(GLenum c, int on) { if (on) glEnable(c); else glDisable(c); }
static GLenum cmp(u32 v) { return v >= 1 && v <= 8 ? GL_NEVER + v - 1 : GL_ALWAYS; }
static GLenum sop(u32 v) { static const GLenum t[] = {GL_KEEP, GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP}; return t[v < 9 ? v : 0]; }
static GLenum factor(u32 v) { static const GLenum t[] = {GL_ONE, GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA_SATURATE, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR}; return t[v < 16 ? v : 0]; }
static GLenum bop(u32 v) { static const GLenum t[] = {GL_FUNC_ADD, GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX}; return t[v < 6 ? v : 0]; }
static void write_mask(u32 m) { glColorMask(m & 1, m >> 1 & 1, m >> 2 & 1, m >> 3 & 1); }
static void fixed_state(void) {
  const u32 *r = cur + RS;
  static const u8 blend[] = {27, 19, 20, 171, 206, 207, 208, 209}, color[] = {193}, write[] = {168}, depth[] = {7, 14, 23}, sten[] = {52, 53, 54, 55, 56, 57, 58, 59, 185, 186, 187, 188, 189}, cull[] = {22}, bias[] = {195, 175};
  if (changed(blend, 8)) { cap(GL_BLEND, r[27]); u32 s = r[19], d = r[20], sep = r[206] != 0; if (s == 12) d = 6; if (s == 13) d = 5; glBlendFuncSeparate(factor(s), factor(d), factor(sep ? r[207] : s), factor(sep ? r[208] : d)); glBlendEquationSeparate(bop(r[171]), bop(sep ? r[209] : r[171])); }
  if (changed(color, 1)) glBlendColor((r[193] >> 16 & 255) / 255.f, (r[193] >> 8 & 255) / 255.f, (r[193] & 255) / 255.f, (r[193] >> 24) / 255.f);
  if (changed(write, 1)) write_mask(r[168]); if (changed(depth, 3)) { cap(GL_DEPTH_TEST, r[7]); glDepthMask(r[14] != 0); glDepthFunc(cmp(r[23])); }
  if (changed(sten, 13)) { cap(GL_STENCIL_TEST, r[52]); int two = r[185] != 0; glStencilFuncSeparate(GL_FRONT, cmp(r[56]), r[57], r[58]); glStencilOpSeparate(GL_FRONT, sop(r[53]), sop(r[54]), sop(r[55])); int b = two ? 186 : 53; glStencilFuncSeparate(GL_BACK, cmp(two ? r[189] : r[56]), r[57], r[58]); glStencilOpSeparate(GL_BACK, sop(r[b]), sop(r[b + 1]), sop(r[b + 2])); glStencilMask(r[59]); }
  if (changed(cull, 1)) { cap(GL_CULL_FACE, r[22] == 2 || r[22] == 3); glFrontFace(GL_CCW); glCullFace(r[22] == 2 ? GL_FRONT : GL_BACK); } // the picture is drawn upside down, which turns every triangle around
  if (changed(bias, 2)) { cap(GL_POLYGON_OFFSET_FILL, r[195] || r[175]); glPolygonOffset(fl(r[175]), fl(r[195]) * 16777216.f); } rs_known = 1;
}
typedef struct { u32 w[13]; GLuint id; } Samp; static Samp samps[512]; static int nsamps; static GLuint unit_samp[20];
static GLuint sampler(const u32 *w, int cube, int nearest) {
  u32 k[13]; memcpy(k, w, 48); k[0] = k[8] = 0; k[11] = nearest; k[12] = cube; for (int i = 0; i < nsamps; i++) if (!memcmp(samps[i].w, k, 52)) return samps[i].id; if (nsamps == 512) return samps[0].id; GLuint s; glGenSamplers(1, &s);
  const GLenum ad[] = {GL_REPEAT, GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE, has_border ? GL_CLAMP_TO_BORDER_EXT : GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT}; static const GLenum axis[] = {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}; for (int i = 0; i < 3; i++) glSamplerParameteri(s, axis[i], cube ? GL_CLAMP_TO_EDGE : ad[w[1 + i] < 6 ? w[1 + i] : 1]);
  if (has_border) { float b[4] = {(w[4] >> 16 & 255) / 255.f, (w[4] >> 8 & 255) / 255.f, (w[4] & 255) / 255.f, (w[4] >> 24) / 255.f}; glSamplerParameterfv(s, GL_TEXTURE_BORDER_COLOR_EXT, b); }
  int near = w[6] < 2 || nearest; glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, w[5] < 2 || nearest ? GL_NEAREST : GL_LINEAR); glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, w[7] == 0 ? (near ? GL_NEAREST : GL_LINEAR) : w[7] == 1 || nearest ? (near ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_NEAREST) : (near ? GL_NEAREST_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_LINEAR));
  if (has_aniso && (w[6] == 3 || w[5] == 3)) glSamplerParameterf(s, GL_TEXTURE_MAX_ANISOTROPY_EXT, w[10] < 1 ? 1 : w[10] > 16 ? 16 : w[10]); if (w[9]) glSamplerParameterf(s, GL_TEXTURE_MIN_LOD, w[9]); if (w[11]) ONCE("a texture is read as sRGB, which is not supported\n");
  memcpy(samps[nsamps].w, k, 52); return samps[nsamps++].id = s;
}

// ---- clears and copies
F(end_scene) { glFlush(); disown(); return 0; }
F(clear) {
  own();
  u32 n = A(1), rects = A(2), what = A(3), col = A(4), st = A(6); float z = RF32(c, c->r[4] + 4 + 20); if (!begin_pass()) return 0; Res *t = texof(rt[0]); u32 w = dim(t->w, rt[0]->level), h = dim(t->h, rt[0]->level), *v = cur + VIEW, *q = cur + SCISSOR;
  GLbitfield bits_ = (what & 1 ? GL_COLOR_BUFFER_BIT : 0) | (what & 2 && ds ? GL_DEPTH_BUFFER_BIT : 0) | (what & 4 && ds ? GL_STENCIL_BUFFER_BIT : 0); if (!bits_) return 0; if (what & 1) { write_mask(15); glClearColor((col >> 16 & 255) / 255.f, (col >> 8 & 255) / 255.f, (col & 255) / 255.f, (col >> 24) / 255.f); } if (what & 2) { glDepthMask(1); glClearDepthf(z); } if (what & 4) { glStencilMask(255); glClearStencil(st); }
  for (u32 i = 0; i < (n && rects ? n : 1); i++) { s32 r[4] = {v[0], v[1], v[0] + v[2], v[1] + v[3]}, k[4] = {0, 0, w, h}, e[4]; for (int pass = 0; pass < 3; pass++) { s32 *a = pass == 0 ? k : e; if (pass == 1) { if (!cur[RS + 174]) continue; memcpy(e, q, 16); } if (pass == 2) { if (!(n && rects)) continue; memcpy(e, PTR(rects + 16 * i), 16); } for (int j = 0; j < 2; j++) { if (a[j] > r[j]) r[j] = a[j]; if (a[j + 2] < r[j + 2]) r[j + 2] = a[j + 2]; } } if (r[0] < r[2] && r[1] < r[3]) { scissor(r[0], r[1], r[2] - r[0], r[3] - r[1]); glClear(bits_); } }
  forget_state(); return 0;
}
static GLuint copy_prog; static GLint copy_rect, copy_flip, copy_level; static GLuint plain_samp[2];
static const char copy_vs[] = "#version 300 es\nout highp vec2 t; uniform highp vec4 r; uniform highp float f; void main() { vec2 p = vec2(gl_VertexID == 1 ? 2.0 : 0.0, gl_VertexID == 2 ? 2.0 : 0.0); t = r.xy + p * r.zw; gl_Position = vec4(p.x * 2.0 - 1.0, (p.y * 2.0 - 1.0) * f, 0.0, 1.0); }",
  copy_fs[] = "#version 300 es\nprecision highp float; in vec2 t; uniform sampler2D s; uniform float l; out vec4 o; void main() { o = textureLod(s, t, l); }";
static void copy_quad(Res *src, int level, const float r[4], int x, int y, int w, int h, int linear, float flip) { // into the bound framebuffer
  if (!copy_prog) { copy_prog = glCreateProgram(); for (int i = 0; i < 2; i++) { GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, (const char *[]){i ? copy_fs : copy_vs}, 0); glCompileShader(s); glAttachShader(copy_prog, s); glGenSamplers(1, &plain_samp[i]); glSamplerParameteri(plain_samp[i], GL_TEXTURE_MIN_FILTER, i ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST); glSamplerParameteri(plain_samp[i], GL_TEXTURE_MAG_FILTER, i ? GL_LINEAR : GL_NEAREST); glSamplerParameteri(plain_samp[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glSamplerParameteri(plain_samp[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); }
    glLinkProgram(copy_prog); GLint good; glGetProgramiv(copy_prog, GL_LINK_STATUS, &good); if (!good) LOGGED(Program, copy_prog) glUseProgram(copy_prog); copy_rect = glGetUniformLocation(copy_prog, "r"); copy_flip = glGetUniformLocation(copy_prog, "f"); copy_level = glGetUniformLocation(copy_prog, "l"); glUniform1i(glGetUniformLocation(copy_prog, "s"), 0); }
  glUseProgram(copy_prog); prog_now = 0; bind_tex(0, GL_TEXTURE_2D, src->tex); glBindSampler(0, unit_samp[0] = plain_samp[linear != 0]); glUniform4fv(copy_rect, 1, r); glUniform1f(copy_flip, flip); glUniform1f(copy_level, level); viewport(x, y, w, h); scissor(x, y, w, h); write_mask(15); static const GLenum off[] = {GL_BLEND, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_CULL_FACE, GL_POLYGON_OFFSET_FILL}; for (int i = 0; i < 5; i++) glDisable(off[i]);
  extern void plain_vertices(void); plain_vertices(); glDrawArrays(GL_TRIANGLES, 0, 3); forget_state(); decl_seen = 0;
}
static u32 from_memory(Res *s, Res *d) { // a surface of a texture in memory to the same level of one on the graphics chip
  Res *st = texof(s), *dt = texof(d); if (st->format != dt->format) return INVALIDCALL; const Fmt *f = fmt(st->format); u32 w = dim(st->w, s->level), h = dim(st->h, s->level), n = pitch(f, w) * rows(f, h); u8 *b = st->blocks[s->face * 16 + s->level]; if (!b || dt->usage & 3) return INVALIDCALL;
  pthread_mutex_lock(&lock); u8 **o = &dt->blocks[d->face * 16 + d->level]; if (!*o) *o = malloc(n); memcpy(*o, b, n); dt->dirty[d->face] |= 1u << d->level; dt->locked = frame; pthread_mutex_unlock(&lock); return 0;
}
F(stretch) {
  own();
  Res *s = obj(c, A(1)), *d = obj(c, A(3)); if (!s || !d) return INVALIDCALL; Res *st = texof(s), *dt = texof(d); u32 sw = dim(st->w, s->level), sh = dim(st->h, s->level), dw = dim(dt->w, d->level), dh = dim(dt->h, d->level); s32 a[4] = {0, 0, sw, sh}, b[4] = {0, 0, dw, dh}; if (A(2)) memcpy(a, PTR(A(2)), 16); if (A(4)) memcpy(b, PTR(A(4)), 16);
  if (!(dt->usage & 1)) return st->usage & 3 ? INVALIDCALL : from_memory(s, d); tex_ready(st); tex_ready(dt); end_pass(); bind_fb(frame_of((Res *[4]){d}, 0));
  if (st->kind == CUBE) { ONCE("StretchRect from a cube texture is not supported\n"); return INVALIDCALL; } float r[4] = {(float)a[0] / sw, (float)a[1] / sh, (float)(a[2] - a[0]) / sw, (float)(a[3] - a[1]) / sh}; copy_quad(st, s->level, r, b[0], b[1], b[2] - b[0], b[3] - b[1], A(5) == 2, 1); return 0;
}
F(read_target) { // the picture back to memory
  own();
  Res *s = obj(c, A(1)), *d = obj(c, A(2)); if (!s || !d) return INVALIDCALL; Res *st = texof(s), *dt = texof(d); const Fmt *f = fmt(dt->format); u32 w = dim(st->w, s->level), h = dim(st->h, s->level), n = pitch(f, w) * h; if (st->format != dt->format || f->block != 1) return INVALIDCALL; end_pass(); bind_fb(frame_of((Res *[4]){s}, 0));
  pthread_mutex_lock(&lock); u8 **o = &dt->blocks[d->face * 16 + d->level]; if (!*o) *o = malloc(n); pthread_mutex_unlock(&lock); glPixelStorei(GL_PACK_ROW_LENGTH, 0); glReadPixels(0, 0, w, h, f->fmt, f->type, *o); GLenum e = glGetError(); if (e) ONCE("reading a picture of format %x: error %x\n", st->format, e); if (f->d3d == 21 || f->d3d == 22) for (u32 i = 0; i < n; i += 4) { u8 t = (*o)[i]; (*o)[i] = (*o)[i + 2]; (*o)[i + 2] = t; } return 0;
}
F(update_surface) {
  Res *s = obj(c, A(1)), *d = obj(c, A(3)); if (!s || !d) return INVALIDCALL; Res *st = texof(s), *dt = texof(d); const Fmt *f = fmt(st->format); u32 sw = dim(st->w, s->level), dw = dim(dt->w, d->level), dh = dim(dt->h, d->level); if (!A(2) && !A(4) && sw == dw) return from_memory(s, d); if (st->format != dt->format || dt->usage & 3) return INVALIDCALL;
  u32 r[4] = {0, 0, sw, dim(st->h, s->level)}, o[2] = {0, 0}; if (A(2)) memcpy(r, PTR(A(2)), 16); if (A(4)) memcpy(o, PTR(A(4)), 8); u8 *b = st->blocks[s->face * 16 + s->level]; if (!b) return INVALIDCALL; u32 sp = pitch(f, sw), dp = pitch(f, dw), n = (r[2] - r[0] + f->block - 1) / f->block * f->bytes;
  pthread_mutex_lock(&lock); u8 **q = &dt->blocks[d->face * 16 + d->level]; if (!*q) *q = calloc(1, dp * rows(f, dh)); for (u32 y = 0; y < (r[3] - r[1] + f->block - 1) / f->block; y++) if (o[1] / f->block + y < rows(f, dh)) memcpy(*q + (o[1] / f->block + y) * dp + o[0] / f->block * f->bytes, b + (r[1] / f->block + y) * sp + r[0] / f->block * f->bytes, n); dt->dirty[d->face] |= 1u << d->level; dt->locked = frame; pthread_mutex_unlock(&lock); return 0;
}
F(update_texture) {
  Res *s = obj(c, A(1)), *d = obj(c, A(2)); if (!s || !d || s->format != d->format) return INVALIDCALL; const Fmt *f = fmt(s->format); u32 skip = 0; while (skip < s->levels && dim(s->w, skip) > d->w) skip++;
  for (u32 l = 0; l < d->levels && l + skip < s->levels; l++) for (int k = 0; k < (d->kind == CUBE ? 6 : 1); k++) { u8 *b = s->blocks[k * 16 + l + skip]; if (!b) continue; u32 n = pitch(f, dim(d->w, l)) * rows(f, dim(d->h, l)) * (d->kind == VOLUME ? dim(d->d, l) : 1); pthread_mutex_lock(&lock); u8 **o = &d->blocks[k * 16 + l]; if (!*o) *o = malloc(n); memcpy(*o, b, n); d->dirty[k] |= 1u << l; d->locked = frame; pthread_mutex_unlock(&lock); } return 0;
}
F(color_fill) { own(); Res *r = obj(c, A(1)), *t = texof(r); if (!(t->usage & 1)) return 0; end_pass(); bind_fb(frame_of((Res *[4]){r}, 0)); u32 k = A(3); s32 b[4] = {0, 0, dim(t->w, r->level), dim(t->h, r->level)}; if (A(2)) memcpy(b, PTR(A(2)), 16); write_mask(15); scissor(b[0], b[1], b[2] - b[0], b[3] - b[1]); glClearColor((k >> 16 & 255) / 255.f, (k >> 8 & 255) / 255.f, (k & 255) / 255.f, (k >> 24) / 255.f); glClear(GL_COLOR_BUFFER_BIT); forget_state(); return 0; }

// ---- drawing
static const struct { GLenum type; u8 n, norm, bytes; } vtypes[] = {{GL_FLOAT, 1, 0, 4}, {GL_FLOAT, 2, 0, 8}, {GL_FLOAT, 3, 0, 12}, {GL_FLOAT, 4, 0, 16}, {GL_UNSIGNED_BYTE, 4, 1, 4}, {GL_UNSIGNED_BYTE, 4, 0, 4}, {GL_SHORT, 2, 0, 4}, {GL_SHORT, 4, 0, 8}, {GL_UNSIGNED_BYTE, 4, 1, 4}, {GL_SHORT, 2, 1, 4}, {GL_SHORT, 4, 1, 8}, {GL_UNSIGNED_SHORT, 2, 1, 4}, {GL_UNSIGNED_SHORT, 4, 1, 8}, {0}, {0}, {GL_HALF_FLOAT, 2, 0, 4}, {GL_HALF_FLOAT, 4, 0, 8}};
static u32 arrays_on, divided; static void enable_arrays(u32 m) { for (u32 d = m ^ arrays_on; d; d &= d - 1) { int i = __builtin_ctz(d); if (m >> i & 1) glEnableVertexAttribArray(i); else glDisableVertexAttribArray(i); } arrays_on = m; }
void plain_vertices(void) { enable_arrays(0); }
static const Element *element(Res *dc, SlInput in) { for (int e = 0; e < dc->nel; e++) if (dc->el[e].usage == in.usage && dc->el[e].index == in.index) return &dc->el[e]; return 0; }
static void vertices(Res *vs, Res *dc, const u32 *strides, const GLuint *bufs, const u32 *offs, s32 base) {
  static struct { u32 vs, dc; s32 base; u32 st[16], off[16], fr[16]; GLuint b[16]; } k, seen; memset(&k, 0, sizeof k); k.vs = vs->id; k.dc = dc->id; k.base = base; for (int i = 0; i < 16; i++) { k.st[i] = strides[i]; k.off[i] = offs[i]; k.b[i] = bufs[i]; k.fr[i] = cur[STREAM + 4 * i + 3]; } if (decl_seen && !memcmp(&k, &seen, sizeof k)) return; seen = k; decl_seen = 1; u32 on = 0;
  for (int i = 0; i < vs->info.input_count; i++) { SlInput in = vs->info.input[i]; const Element *x = element(dc, in); if (!x || x->type >= 17 || !vtypes[x->type].type || !strides[x->stream] || !bufs[x->stream]) { glVertexAttrib4f(in.reg, 0, 0, 0, 1); continue; } int each = k.fr[x->stream] >> 30 == 2; intptr_t at = offs[x->stream] + x->offset + (each ? 0 : (intptr_t)base * strides[x->stream]);
    array_buffer(bufs[x->stream]); glVertexAttribPointer(in.reg, vtypes[x->type].n, vtypes[x->type].type, vtypes[x->type].norm, strides[x->stream], (void *)at); if (each != (int)(divided >> in.reg & 1)) { glVertexAttribDivisor(in.reg, each); divided ^= 1u << in.reg; } on |= 1u << in.reg; }
  enable_arrays(on);
}
static GLint block_align = 256;
static int have[2]; static void constants(int stage, int nfloat) { // sent when they differ from the last ones
  static u8 seen[2][336 + 4096]; const u32 *v = cur + VIEW; int f = stage ? PF : VF, most = stage ? 224 : 256; if (nfloat > most) nfloat = most; if (nfloat < 1) nfloat = 1; u8 head[336]; float st[4] = {1.f / v[2], 1.f / v[3], cur[RS + 15] ? cur[RS + 25] : 0, (cur[RS + 24] & 255) / 255.f}; memcpy(head, st, 16); memcpy(head + 16, cur + (stage ? PB : VB), 64); memcpy(head + 80, cur + (stage ? PI_ : VI), 256);
  if (have[stage] >= nfloat && !memcmp(seen[stage], head, 336) && !memcmp(seen[stage] + 336, cur + f, 16 * nfloat)) return; memcpy(seen[stage], head, 336); memcpy(seen[stage] + 336, cur + f, 16 * nfloat); have[stage] = nfloat;
  u32 n = 336 + 16 * nfloat, at = stream_push(&block_up, head, 336, cur + f, 16 * nfloat, 0, block_align); glBindBufferRange(GL_UNIFORM_BUFFER, stage, block_up.id, at, n); 
}
static GLuint none[5];
static int prepare(const u32 *strides, GLuint up, u32 upat, s32 base) {
  Res *vs = get(cur[VS]), *ps = get(cur[PS]), *dc = get(cur[DCL]); if (!vs || !ps || !dc) { ONCE("draw skipped: needs the fixed pipeline (vs %d ps %d declaration %d)\n", vs != nil, ps != nil, dc != nil); return 0; } if (!rt[0]) return 0;
  if (!vs->info.major) { static char t[1 << 19]; sl_translate_gl(vs->code, vs->words, 0, t, sizeof t, &vs->info); } u32 bgra = 0; for (int i = 0; i < vs->info.input_count; i++) { const Element *x = element(dc, vs->info.input[i]); if (x && x->type == 4 && strides[x->stream]) bgra |= 1u << vs->info.input[i].reg; }
  Prog *p = program(vs, ps, bgra); if (!p) return 0; if (p != prog_now) { glUseProgram(p->id); prog_now = p; }
  for (int stage = 0; stage < 2; stage++) for (int i = 0; i < (stage ? 4 : 16); i++) { int kind = (stage ? vs : ps)->info.sampler[i]; if (!kind) continue; int q = stage ? 16 + i : i; Res *x = get(cur[TEX + q]); int want = kind == 3 ? CUBE : kind == 4 ? VOLUME : TEXTURE; GLenum t = kind == 3 ? GL_TEXTURE_CUBE_MAP : kind == 4 ? GL_TEXTURE_3D : GL_TEXTURE_2D;
    if (!x || x->kind != want) { if (!none[kind]) { u32 black = 0xff000000; glGenTextures(1, &none[kind]); unit(19); glBindTexture(t, unit_tex[19] = none[kind]); glPixelStorei(GL_UNPACK_ROW_LENGTH, 0); if (kind == 4) glTexImage3D(t, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &black); else for (int f = 0; f < (kind == 3 ? 6 : 1); f++) glTexImage2D(kind == 3 ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + f : t, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &black); } bind_tex(q, t, none[kind]); x = 0; }
    else { tex_ready(x); if (!x->used || !(frame & 15)) x->used = frame; bind_tex(q, t, x->tex); }
    int coarse = x && ((no_float_filter && x->format >= 114 && x->format <= 116) || is_depth(fmt(x->format))); GLuint s = sampler(cur + SAMP + q * 16, kind == 3, coarse); if (unit_samp[q] != s) glBindSampler(q, unit_samp[q] = s); }
  GLuint bufs[16] = {0}; u32 offs[16] = {0}; if (up) { bufs[0] = up; offs[0] = upat; } else for (int i = 0; i < 16; i++) if (strides[i]) { Res *b = get(cur[STREAM + 4 * i]); if (b) { buf_ready(b); b->used = frame; bufs[i] = b->buf; offs[i] = cur[STREAM + 4 * i + 1]; } }
  if (!begin_pass()) return 0; vertices(vs, dc, strides, bufs, offs, base); static u32 turn; do { if (turn != block_up.turns) have[0] = have[1] = 0; turn = block_up.turns; constants(0, vs->info.float_count); constants(1, ps->info.float_count); } while (turn != block_up.turns); // a replaced buffer loses the constants sent before
  fixed_state(); return 1;
}
static GLenum ptype(u32 p) { static const GLenum t[] = {0, GL_POINTS, GL_LINES, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN}; return t[p < 7 ? p : 4]; }
static void elements(u32 p, u32 n, int wide, u32 at, u32 inst) { GLenum t = wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT; const void *q = (void *)(uintptr_t)at; if (inst > 1) glDrawElementsInstanced(ptype(p), verts(p, n), t, q, inst); else glDrawElements(ptype(p), verts(p, n), t, q); }
F(draw) { own(); u32 s[16]; strides_of(s); u32 p = A(1), at = A(2), n = A(3); if (!n) return 0; measure_stream(at, verts(p, n)); if (!prepare(s, 0, 0, 0)) return 0; note(); EACH glDrawArrays(ptype(p), at, verts(p, n)); return 0; }
F(draw_indexed) { own(); u32 s[16]; strides_of(s); u32 p = A(1), start = A(5), n = A(6); s32 bv = A(2); Res *ib = get(cur[IB]); if (!n || !ib) return 0; measure_stream(bv + A(3), A(4)); buf_ready(ib); if (!prepare(s, 0, 0, bv)) return 0; note(); ib->used = frame; int wide = ib->format == 102; if (bound_eb != ib->buf) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, bound_eb = ib->buf); EACH elements(p, n, wide, start * (wide ? 4 : 2), instances()); return 0; }
F(draw_up) { own(); u32 p = A(1), n = A(2), st = A(4), k = verts(p, n), s[16] = {st}; if (!n) return 0; measure(PTR(A(3)), k, st); u32 at = stream_push(&verts_up, PTR(A(3)), k * st, 0, 0, 0, 4); if (prepare(s, verts_up.id, at, 0)) { note(); EACH glDrawArrays(ptype(p), 0, k); } memset(cur + STREAM, 0, 16); return 0; }
F(draw_iup) { own(); u32 p = A(1), lo = A(2), nv = A(3), n = A(4), st = A(8), s[16] = {st}; int wide = A(6) == 102; if (!n) return 0; measure((u8 *)PTR(A(7)) + lo * st, nv, st); u32 at = stream_push(&verts_up, PTR(A(7)), (lo + nv) * st, 0, 0, 0, 4), it = stream_push(&index_up, PTR(A(5)), verts(p, n) * (wide ? 4 : 2), 0, 0, 0, 4); if (prepare(s, verts_up.id, at, 0)) { note(); bind_stream(&index_up); EACH elements(p, n, wide, it, 1); } memset(cur + STREAM, 0, 16); cur[IB] = 0; return 0; }

// ---- presentation
static void screenshot(void) { // SHOT=path writes the newest frame every 60 frames as an uncompressed TGA
  const char *path = getenv("SHOT"); static char asked[512]; if (win_capture[0]) { strcpy(asked, win_capture); win_capture[0] = 0; path = asked; } else if (!path || frame % 60) return; u32 w = back->w, h = back->h; u8 *b = malloc(w * h * 4); end_pass(); bind_fb(frame_of((Res *[4]){back}, 0)); glPixelStorei(GL_PACK_ROW_LENGTH, 0); glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, b);
  FILE *f = fopen(path, "wb"); if (f) { u8 hd[18] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, w & 255, w >> 8, h & 255, h >> 8, 32, 0x20}; fwrite(hd, 1, 18, f); for (u32 i = 0; i < w * h * 4; i += 4) { u8 t = b[i]; b[i] = b[i + 2]; b[i + 2] = t; b[i + 3] = 255; } fwrite(b, 1, w * h * 4, f); fclose(f); } free(b);
}
static void menu_sides(void) { // see device.m
  u32 w = back->w, h = back->h, side = touch_menu_side(w, h); if (!side) return; end_pass(); bind_fb(frame_of((Res *[4]){back}, 0)); write_mask(15); glClearColor(0, 0, 0, 1); scissor(0, 0, side, h); glClear(GL_COLOR_BUFFER_BIT); scissor(w - side, 0, side, h); glClear(GL_COLOR_BUFFER_BIT); forget_state();
}
F(present) {
  own();
  menu_sides(); screenshot(); end_pass(); void *w = win_begin(shown_on);
  if (w != shown_on) { eglMakeCurrent(dpy, small, small, ctx); if (surf) eglDestroySurface(dpy, surf); surf = 0; shown_on = w; if (w) { surf = eglCreateWindowSurface(dpy, conf, (EGLNativeWindowType)w, 0); if (!surf) fprintf(stderr, "[d3d] no surface for the screen: %x\n", eglGetError()); else { eglMakeCurrent(dpy, surf, surf, ctx); eglSwapInterval(dpy, 1); } } }
  if (surf) { EGLint sw = 0, sh = 0; eglQuerySurface(dpy, surf, EGL_WIDTH, &sw); eglQuerySurface(dpy, surf, EGL_HEIGHT, &sh); bind_fb(0); copy_quad(back, 0, (float[]){0, 0, 1, 1}, 0, 0, sw, sh, 1, -1);
    write_mask(8); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); forget_state(); // Android would mix what the game leaves in alpha with the colour behind the picture
    if (!eglSwapBuffers(dpy, surf)) { fprintf(stderr, "[d3d] the screen went away: %x\n", eglGetError()); } } win_end();
  GLenum e = glGetError(); if (e) { static int told; if (told++ < 20) fprintf(stderr, "[d3d] OpenGL error %x in frame %llu\n", e, (unsigned long long)frame); }
  frame++; panels_frame(); touch_apply(c); bury(frame & 3); drop_copies(); if (trace_d3d && frame % 60 == 0) fprintf(stderr, "[d3d] frame %llu, %llu draws in last 60, %.1f s\n", (unsigned long long)frame, (unsigned long long)draws, now_ns() / 1e9 - started); if (frame % 60 == 0) draws = 0; disown(); win_pump(); return 0;
}
static void screen_ready(u32 w, u32 h) {}
u32 device_create(Cpu *c, u32 d3d, u32 window, u32 flags, u32 pp, u32 out) {
  if (!all) all = calloc(IDS, sizeof *all); trace_d3d = getenv("TRACE_D3D") != 0; started = now_ns() / 1e9;
  if (!ctx) {
    dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY); eglInitialize(dpy, 0, 0); EGLint n = 0; const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE}, v3[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE}, one[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    if (!eglChooseConfig(dpy, want, &conf, 1, &n) || !n) { fprintf(stderr, "[d3d] OpenGL ES 3 is missing\n"); return NOTAVAILABLE; } eglBindAPI(EGL_OPENGL_ES_API); ctx = eglCreateContext(dpy, conf, 0, v3); small = eglCreatePbufferSurface(dpy, conf, one); if (!ctx || !eglMakeCurrent(dpy, small, small, ctx)) { fprintf(stderr, "[d3d] OpenGL ES did not start: %x\n", eglGetError()); ctx = 0; return NOTAVAILABLE; }
    owner = pthread_self(); owned = 1; const char *x = (const char *)glGetString(GL_EXTENSIONS); no_bc = getenv("NO_BC") || !(strstr(x, "GL_EXT_texture_compression_s3tc ") || (strstr(x, "GL_ANGLE_texture_compression_dxt5") && strstr(x, "GL_EXT_texture_compression_dxt1"))); no_float_filter = !strstr(x, "GL_OES_texture_float_linear"); has_border = strstr(x, "texture_border_clamp") != 0; has_aniso = strstr(x, "GL_EXT_texture_filter_anisotropic") != 0; small_textures = no_bc; if (!strstr(x, "GL_EXT_color_buffer_float")) fprintf(stderr, "[d3d] pictures with float colours are missing\n");
    fprintf(stderr, "OpenGL: %s, %s%s%s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION), no_bc ? ", DXT textures are decoded on the CPU" : "", has_border ? "" : ", no border colours"); glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &block_align); GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao); glEnable(GL_SCISSOR_TEST); glPixelStorei(GL_UNPACK_ALIGNMENT, 1); glPixelStorei(GL_PACK_ALIGNMENT, 1); glDisable(GL_DITHER); disown();
  }
  u32 k[4] = {0, 1, window, flags}; memcpy(creation, k, 16); static u32 vt; d3d_ = d3d; u32 r = setup(c, pp); if (r) return r; self_ = com_new(device_methods, &vt, 0); W32(c, out, self_); return 0;
}
