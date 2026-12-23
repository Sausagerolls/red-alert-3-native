// Files, threads, waitable objects and registry. The game folder is never written to.
#include "game.h"
#include "clock.h"
#include "host.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define F(n) static u32 n(Cpu *c)
void set_error(u32 e);

// ---- paths: E:\RA3 is the user's game folder (read only), C: is the save folder
static char cwd[1024] = "E:\\RA3";
static const char *save_dir(void) { static char p[1024]; if (!p[0]) { const char *e = getenv("RA3_SAVE_DIR"); if (e) snprintf(p, sizeof p, "%s", e); else snprintf(p, sizeof p, "%s/Library/Application Support/RA3Native", getenv("HOME")); mkdir(p, 0755); } return p; }
// The game folder never changes while the game runs, so its folder listings are read once. Returns 0 if the name is absent.
typedef struct Folder { struct Folder *next; char *path; char **name; int n; } Folder;
static int listed(const char *path, char *name, size_t cap) {
  static Folder *all; static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; pthread_mutex_lock(&m); Folder *f = all; while (f && strcmp(f->path, path)) f = f->next;
  if (!f) { f = calloc(1, sizeof *f); f->path = strdup(path); DIR *d = opendir(path); struct dirent *e; while (d && (e = readdir(d))) { f->name = realloc(f->name, (f->n + 1) * sizeof(char *)); f->name[f->n++] = strdup(e->d_name); } if (d) closedir(d); f->next = all; all = f; }
  int hit = 0; for (int i = 0; i < f->n && !hit; i++) if (!strcasecmp(f->name[i], name)) { snprintf(name, cap, "%s", f->name[i]); hit = 1; }
  pthread_mutex_unlock(&m); return hit;
}
// Follows each path part, matching names without regard to case. Missing parts keep the given spelling.
static void resolve(const char *root, const char *rest, char *out, size_t cap) {
  snprintf(out, cap, "%s", root);
  while (*rest) {
    while (*rest == '\\' || *rest == '/') rest++;
    char part[512]; int n = 0; while (*rest && *rest != '\\' && *rest != '/' && n < 511) part[n++] = *rest++; part[n] = 0;
    if (!n || !strcmp(part, ".")) continue;
    if (!strcmp(part, "..")) { char *s = strrchr(out, '/'); if (s && strlen(out) > strlen(root)) *s = 0; continue; }
    size_t o = strlen(out);
    if (root == game_dir) { if (!listed(out, part, sizeof part)) { snprintf(out + o, cap - o, "/%s%s%s", part, *rest ? "/" : "", rest); return; } snprintf(out + o, cap - o, "/%s", part); continue; }
    snprintf(out + o, cap - o, "/%s", part);
    if (access(out, F_OK)) { out[o] = 0; DIR *d = opendir(out); struct dirent *e; out[o] = '/'; while (d && (e = readdir(d))) if (!strcasecmp(e->d_name, part)) { snprintf(out + o + 1, cap - o - 1, "%s", e->d_name); break; } if (d) closedir(d); }
  }
}
// Returns 1 if the path is inside the read-only game folder.
int host_path(const char *g, char *out, size_t cap) {
  char full[2048]; if (g[0] && g[1] == ':') snprintf(full, sizeof full, "%s", g); else if (g[0] == '\\' || g[0] == '/') snprintf(full, sizeof full, "%c:%s", cwd[0], g); else snprintf(full, sizeof full, "%s\\%s", cwd, g);
  if (!strncasecmp(full, "E:\\RA3", 6) && (!full[6] || full[6] == '\\' || full[6] == '/')) { resolve(game_dir, full + 6, out, cap); return 1; }
  resolve(save_dir(), full + 2, out, cap); return 0;
}
const char *narrow(Cpu *c, u32 p) { static __thread char b[4][1024]; static __thread int k; char *o = b[k++ & 3]; int n = 0; for (; n < 1023; n++) { u16 v = R16(c, p + 2 * n); o[n] = v < 128 ? v : '?'; if (!v) break; } o[n] = 0; return o; }
static void widen(Cpu *c, u32 p, const char *s, u32 cap) { u32 n = 0; for (; n + 1 < cap && s[n]; n++) W16(c, p + 2 * n, (u8)s[n]); if (cap) W16(c, p + 2 * n, 0); }

// ---- handles
enum { FREE, FILE_, EVENT, MUTEX, SEM, THREAD, FIND };
typedef struct { int kind, fd, state, manual, max, count, suspended; pthread_t owner; u32 fn, arg, code, stack; DIR *dir; char base[1024], pat[256]; } Obj;
static Obj *objs[65536]; static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static u32 make(int kind, Obj **o) { *o = calloc(1, sizeof **o); (*o)->kind = kind; pthread_mutex_lock(&mx); u32 i = 1; while (i < 65536 && objs[i]) i++; if (i == 65536) die(cpu, "out of handles"); objs[i] = *o; pthread_mutex_unlock(&mx); return i << 2; }
static Obj *obj(u32 h, int kind) { Obj *o = h & 3 || h >= 65536 << 2 ? 0 : objs[h >> 2]; return o && (!kind || o->kind == kind) ? o : 0; }
F(close_) { u32 h = A(0); Obj *o = obj(h, 0); if (!o) return 0; pthread_mutex_lock(&mx); objs[h >> 2] = 0; pthread_mutex_unlock(&mx);
  if (o->kind == FILE_) close(o->fd); if (o->kind == FIND && o->dir) closedir(o->dir); if (o->kind == FILE_ || o->kind == FIND) free(o); return 1; }   // waitable objects may still be in use

static int film = -1; // the film being played, for TRACE_FILM=1: lists how far it was read, with the time
static u32 open_file(Cpu *c, const char *g) {
  char p[2048]; int ro = host_path(g, p, sizeof p); u32 acc = A(1), how = A(4); int w = (acc & 0x40000000) != 0;
  if (getenv("TRACE_FILES")) fprintf(stderr, "open %s -> %s%s\n", g, p, w ? " (write)" : "");
  if (w && ro) { set_error(5); return ~0u; }
  int fl = w ? O_RDWR : O_RDONLY; if (w) { if (how == 1) fl |= O_CREAT | O_EXCL; if (how == 2) fl |= O_CREAT | O_TRUNC; if (how == 4) fl |= O_CREAT; if (how == 5) fl |= O_TRUNC; }
  struct stat st; int fd = !stat(p, &st) && S_ISDIR(st.st_mode) ? -1 : open(p, fl, 0644); if (fd < 0) { set_error(errno == EEXIST ? 80 : errno == ENOENT ? 2 : 5); return ~0u; }
  { size_t n = strlen(p); if (getenv("TRACE_FILM") && n > 4 && !strcasecmp(p + n - 4, ".vp6")) { film = fd; fprintf(stderr, "[film] %s\n", strrchr(p, '/') + 1); } }
  Obj *o; u32 h = make(FILE_, &o); o->fd = fd; set_error(0); return h;
}
F(create_a) { return open_file(c, STR(A(0))); } F(create_w) { return open_file(c, narrow(c, A(0))); }
F(read_) { Obj *o = obj(A(0), FILE_); if (!o) { set_error(6); return 0; } u32 ov = A(4); ssize_t n = ov ? pread(o->fd, PTR(A(1)), A(2), R32(c, ov + 8) | (u64)R32(c, ov + 12) << 32) : read(o->fd, PTR(A(1)), A(2)); if (n < 0) { set_error(30); return 0; } if (o->fd == film) fprintf(stderr, "[film] %.3f %lld\n", now_ns() * 1e-9, (long long)lseek(o->fd, 0, SEEK_CUR)); if (A(3)) W32(c, A(3), (u32)n); if (ov) { W32(c, ov, 0); W32(c, ov + 4, (u32)n); } return 1; }
F(write_) { Obj *o = obj(A(0), FILE_); if (!o) { set_error(6); return 0; } ssize_t n = write(o->fd, PTR(A(1)), A(2)); if (A(3)) W32(c, A(3), n < 0 ? 0 : (u32)n); return n >= 0; }
F(seek_) { Obj *o = obj(A(0), FILE_); if (!o) { set_error(6); return ~0u; } u32 hp = A(2); s64 d = hp ? (s64)((u64)R32(c, hp) << 32 | A(1)) : (s32)A(1); off_t r = lseek(o->fd, d, A(3)); if (r < 0) { set_error(131); return ~0u; } if (hp) W32(c, hp, (u32)(r >> 32)); set_error(0); return (u32)r; }
F(seek_ex) { Obj *o = obj(A(0), FILE_); if (!o) return 0; off_t r = lseek(o->fd, (s64)((u64)A(2) << 32 | A(1)), A(4)); if (r < 0) return 0; if (A(3)) W64(c, A(3), r); return 1; }
F(size_) { Obj *o = obj(A(0), FILE_); struct stat s; if (!o || fstat(o->fd, &s)) return ~0u; if (A(1)) W32(c, A(1), (u32)((u64)s.st_size >> 32)); set_error(0); return (u32)s.st_size; }
F(size_ex) { Obj *o = obj(A(0), FILE_); struct stat s; if (!o || fstat(o->fd, &s)) return 0; W64(c, A(1), s.st_size); return 1; }
F(flush_) { return 1; } F(set_end) { Obj *o = obj(A(0), FILE_); return o && !ftruncate(o->fd, lseek(o->fd, 0, SEEK_CUR)); }

static void find_data(Cpu *c, u32 p, const char *path, const char *name, int wide) {
  struct stat s; char f[2048]; snprintf(f, sizeof f, "%s/%s", path, name); if (stat(f, &s)) memset(&s, 0, sizeof s); u64 t = (u64)s.st_mtime * 10000000 + 116444736000000000ull;
  memset(PTR(p), 0, wide ? 592 : 320); W32(c, p, S_ISDIR(s.st_mode) ? 16 : 128); W64(c, p + 4, t); W64(c, p + 12, t); W64(c, p + 20, t); W32(c, p + 28, (u32)((u64)s.st_size >> 32)); W32(c, p + 32, (u32)s.st_size);
  if (wide) widen(c, p + 44, name, 260); else snprintf(STR(p + 44), 260, "%s", name);
}
static int find_more(Cpu *c, Obj *o, u32 p, int wide) { struct dirent *e; while ((e = readdir(o->dir))) if (strncmp(e->d_name, "._", 2) && !fnmatch(o->pat, e->d_name, FNM_CASEFOLD)) { find_data(c, p, o->base, e->d_name, wide); return 1; } set_error(18); return 0; }
static u32 find_first(Cpu *c, const char *g, u32 p, int wide) {
  char h[2048]; host_path(g, h, sizeof h); char *s = strrchr(h, '/'); if (!s) return ~0u; *s = 0; DIR *d = opendir(h); if (!d) { set_error(3); return ~0u; }
  Obj *o; u32 id = make(FIND, &o); o->dir = d; snprintf(o->base, sizeof o->base, "%s", h); snprintf(o->pat, sizeof o->pat, "%s", strcmp(s + 1, "*.*") ? s + 1 : "*");
  if (find_more(c, o, p, wide)) return id; closedir(d); objs[id >> 2] = 0; free(o); set_error(2); return ~0u;
}
F(ff_a) { return find_first(c, STR(A(0)), A(1), 0); } F(ff_w) { return find_first(c, narrow(c, A(0)), A(1), 1); }
F(fn_a) { Obj *o = obj(A(0), FIND); return o && find_more(c, o, A(1), 0); } F(fn_w) { Obj *o = obj(A(0), FIND); return o && find_more(c, o, A(1), 1); }
static u32 mk(const char *g) { char p[2048]; if (host_path(g, p, sizeof p)) { set_error(5); return 0; } if (!mkdir(p, 0755)) return 1; set_error(errno == EEXIST ? 183 : 3); return 0; }
F(mkdir_w) { return mk(narrow(c, A(0))); }
static u32 rmf(const char *g) { char p[2048]; if (host_path(g, p, sizeof p)) { set_error(5); return 0; } if (!unlink(p)) return 1; set_error(2); return 0; }
F(del_a) { return rmf(STR(A(0))); } F(del_w) { return rmf(narrow(c, A(0))); }
F(getcwd_) { u32 n = strlen(cwd); if (n < A(0)) strcpy(STR(A(1)), cwd); return n; } F(setcwd_w) { snprintf(cwd, sizeof cwd, "%s", narrow(c, A(0))); u32 n = strlen(cwd); if (n > 3 && cwd[n - 1] == '\\') cwd[n - 1] = 0; return 1; }
F(modname_w) { widen(c, A(1), program_path, A(2)); return strlen(program_path); }
F(cmdline_w) { static u32 p; if (!p) { const char *s = command_line; p = guest_alloc(2 * strlen(s) + 2, 0); widen(c, p, s, strlen(s) + 1); } return p; }
F(folder_a) { const char *s = (A(2) & 0xff) == 0x1a ? "C:\\AppData" : (A(2) & 0xff) == 5 ? "C:\\Documents" : "C:\\Common"; char p[2048]; host_path(s, p, sizeof p); mkdir(p, 0755); strcpy(STR(A(1)), s); return 1; }
F(folder_w) { const char *s = (A(2) & 0xff) == 0x1a ? "C:\\AppData" : (A(2) & 0xff) == 5 ? "C:\\Documents" : "C:\\Common"; char p[2048]; host_path(s, p, sizeof p); mkdir(p, 0755); widen(c, A(1), s, 260); return 1; }
F(temp_a) { char p[2048]; host_path("C:\\Temp", p, sizeof p); mkdir(p, 0755); if (A(0) > 8) strcpy(STR(A(1)), "C:\\Temp\\"); return 8; }
F(windir_w) { widen(c, A(0), "C:\\Windows", A(1)); return 10; }
F(disk_ex) { for (int k = 1; k < 4; k++) if (A(k)) W64(c, A(k), 20ull << 30); return 1; }
F(to_wide) { u32 s = A(2), n = A(3) == ~0u ? strlen(STR(s)) + 1 : A(3), d = A(4), cap = A(5); if (!cap) return n; if (n > cap) { set_error(122); return 0; } for (u32 i = 0; i < n; i++) W16(c, d + 2 * i, G[s + i]); return n; }
F(to_narrow) { u32 s = A(2), n = A(3), d = A(4), cap = A(5); if (n == ~0u) { n = 0; while (R16(c, s + 2 * n)) n++; n++; } if (!cap) return n; if (n > cap) { set_error(122); return 0; } for (u32 i = 0; i < n; i++) { u16 v = R16(c, s + 2 * i); G[d + i] = v < 256 ? v : '?'; } return n; }

F(getcwd_c) { u32 p = A(0), n = strlen(cwd) + 1; if (!p) p = guest_alloc(n > A(1) ? n : A(1), 0); else if (n > A(1)) return 0; strcpy(STR(p), cwd); return p; }
// Absolute Windows path with "." and ".." removed.
static void full_path(const char *g, char *o, size_t cap) {
  char t[2048]; if (g[0] && g[1] == ':') snprintf(t, sizeof t, "%s", g); else if (*g == '\\' || *g == '/') snprintf(t, sizeof t, "%c:%s", cwd[0], g); else snprintf(t, sizeof t, "%s\\%s", cwd, g);
  snprintf(o, cap, "%.2s", t); char *save, *q = strtok_r(t + 2, "\\/", &save);
  for (; q; q = strtok_r(0, "\\/", &save)) { if (!strcmp(q, ".")) continue; size_t n = strlen(o); if (!strcmp(q, "..")) { char *s = strrchr(o, '\\'); if (s) *s = 0; } else snprintf(o + n, cap - n, "\\%s", q); }
  if (!o[2]) strcat(o, "\\");
}
F(fullpath_) { char o[2048]; full_path(STR(A(1)), o, sizeof o); u32 p = A(0), n = strlen(o) + 1; if (!p) p = guest_alloc(n < 260 ? 260 : n, 0); else if (n > A(2)) return 0; strcpy(STR(p), o); return p; }
F(full_name) { char o[2048]; full_path(STR(A(0)), o, sizeof o); u32 n = strlen(o); if (n >= A(1)) return n + 1; strcpy(STR(A(2)), o); if (A(3)) { char *s = strrchr(STR(A(2)), '\\'); W32(c, A(3), s && s[1] ? (u32)((u8 *)s + 1 - G) : 0); } return n; }
F(exists_) { char p[2048]; host_path(STR(A(0)), p, sizeof p); return !access(p, F_OK); }
F(drives) { return 1 << 2 | 1 << 4; }
// ---- waitable objects
static u32 event(u32 manual, u32 state) { Obj *o; u32 h = make(EVENT, &o); o->manual = manual; o->state = state; set_error(0); return h; }
F(event_a) { return event(A(1), A(2)); } F(open_event) { set_error(2); return 0; }
F(mutex_) { Obj *o; u32 h = make(MUTEX, &o); if (A(1)) { o->count = 1; o->owner = pthread_self(); } set_error(0); return h; }
F(sem_) { Obj *o; u32 h = make(SEM, &o); o->count = A(1); o->max = A(2); set_error(0); return h; }
F(set_ev) { Obj *o = obj(A(0), EVENT); if (!o) return 0; pthread_mutex_lock(&mx); o->state = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mx); return 1; }
F(rel_mx) { Obj *o = obj(A(0), MUTEX); if (!o) return 0; pthread_mutex_lock(&mx); if (o->count) o->count--; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mx); return 1; }
F(rel_sem) { Obj *o = obj(A(0), SEM); if (!o) return 0; pthread_mutex_lock(&mx); if (A(2)) W32(c, A(2), o->count); u32 ok = o->count + (s32)A(1) <= o->max; if (ok) o->count += A(1); pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mx); return ok; }
static int take(Obj *o) {
  switch (o->kind) {
    case EVENT: if (!o->state) return 0; if (!o->manual) o->state = 0; return 1;
    case SEM: if (!o->count) return 0; o->count--; return 1;
    case MUTEX: if (o->count && !pthread_equal(o->owner, pthread_self())) return 0; o->owner = pthread_self(); o->count++; return 1;
    case THREAD: return o->state; default: return 1;
  }
}
F(wait_) {
  Obj *o = obj(A(0), 0); if (!o) { set_error(6); return ~0u; } u32 ms = A(1); struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_sec += ms / 1000; t.tv_nsec += ms % 1000 * 1000000; if (t.tv_nsec > 999999999) { t.tv_sec++; t.tv_nsec -= 1000000000; }
  u32 r = 0; pthread_mutex_lock(&mx); while (!take(o)) if (ms == ~0u) pthread_cond_wait(&cv, &mx); else if (!ms || pthread_cond_timedwait(&cv, &mx, &t)) { r = take(o) ? 0 : 258; break; } pthread_mutex_unlock(&mx); return r;
}
static int ready(Obj *o) { switch (o->kind) { case SEM: return o->count > 0; case MUTEX: return !o->count || pthread_equal(o->owner, pthread_self()); default: return o->state; } }
// Waits for any or all of several objects.
F(wait_many) {
  u32 n = A(0), all = A(2), ms = A(3), r = 258; Obj *o[64]; if (!n || n > 64) { set_error(87); return ~0u; }
  for (u32 i = 0; i < n; i++) if (!(o[i] = obj(R32(c, A(1) + 4 * i), 0))) { set_error(6); return ~0u; }
  struct timespec t; clock_gettime(CLOCK_REALTIME, &t); if (ms != ~0u) { t.tv_sec += ms / 1000; t.tv_nsec += ms % 1000 * 1000000; if (t.tv_nsec > 999999999) { t.tv_sec++; t.tv_nsec -= 1000000000; } }
  pthread_mutex_lock(&mx);
  for (int late = 0;;) {
    if (all) { u32 k = 0; while (k < n && ready(o[k])) k++; if (k == n) { for (k = 0; k < n; k++) take(o[k]); r = 0; break; } }
    else { u32 k = 0; while (k < n && !take(o[k])) k++; if (k < n) { r = k; break; } }
    if (late || !ms) break;
    if (ms == ~0u) pthread_cond_wait(&cv, &mx); else if (pthread_cond_timedwait(&cv, &mx, &t)) late = 1;
  }
  pthread_mutex_unlock(&mx); return r;
}
F(ws_event) { return event(1, 0); } F(reset_ev) { Obj *o = obj(A(0), EVENT); if (!o) return 0; pthread_mutex_lock(&mx); o->state = 0; pthread_mutex_unlock(&mx); return 1; }
// ---- threads
void thread_setup(Cpu *c, u32 stack);
static void *thread_main(void *p) { Obj *o = p; Cpu c; thread_setup(&c, o->stack); pthread_mutex_lock(&mx); while (o->suspended) pthread_cond_wait(&cv, &mx); pthread_mutex_unlock(&mx);
  u32 v = call_guest(&c, o->fn, 1, &o->arg); pthread_mutex_lock(&mx); o->code = v; o->state = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mx); return 0; }
static u32 thread(Cpu *c, u32 stack, u32 fn, u32 arg, u32 flags, u32 idp) { Obj *o; u32 h = make(THREAD, &o); o->fn = fn; o->arg = arg; o->suspended = flags & 4 ? 1 : 0; o->code = 259; o->stack = stack < 0x40000 ? 0x40000 : (stack + 0xffff) & ~0xffffu;
  pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 64 << 20); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED); pthread_t t; if (pthread_create(&t, &a, thread_main, o)) die(c, "cannot start a thread"); if (idp) W32(c, idp, h); return h; }
F(create_thread) { return thread(c, A(1), A(2), A(3), A(4), A(5)); } F(begin_thread) { return thread(c, A(1), A(2), A(3), A(4), A(5)); }
// Handle 1 is the "current thread" pseudo handle; duplicating it gives a real one.
F(dup_) { u32 h = A(1); Obj *o; if (h == 1) { u32 n = make(THREAD, &o); o->code = 259; W32(c, A(3), n); return 1; }
  Obj *s = obj(h, 0); if (!s) { set_error(6); return 0; } u32 n = make(s->kind, &o);
  if (s->kind == FILE_) { o->fd = dup(s->fd); } else { pthread_mutex_lock(&mx); free(o); objs[n >> 2] = s; pthread_mutex_unlock(&mx); }
  W32(c, A(3), n); if (A(6) & 1) { pthread_mutex_lock(&mx); objs[h >> 2] = 0; pthread_mutex_unlock(&mx); if (s->kind == FILE_) { close(s->fd); free(s); } } return 1; }
F(resume_) { Obj *o = obj(A(0), THREAD); if (!o) return ~0u; pthread_mutex_lock(&mx); u32 v = o->suspended; o->suspended = 0; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mx); return v; }
F(exit_code) { Obj *o = obj(A(0), THREAD); if (!o) return 0; W32(c, A(1), o->code); return 1; }
F(one) { return 1; } F(zero) { return 0; }

// ---- registry: only the values the game's own installer writes
static u32 reg_value(Cpu *c, const char *name, u32 type, u32 data, u32 size, int wide) {
  const char *s = !strcasecmp(name, "Install Dir") ? "E:\\RA3\\" : !strcasecmp(name, "Language") ? "English (US)" : !strcasecmp(name, "UserDataLeafName") ? game->saves : !strcasecmp(name, "ScreenshotsFolderName") ? "Screenshots" : !strcasecmp(name, "ReplayFolderName") ? "Replays" : !strcasecmp(name, "ProfileFolderName") ? "Profiles" : !strcasecmp(name, "SaveFolderName") ? "SaveGames" : 0;
  if (getenv("TRACE_FILES")) fprintf(stderr, "registry %s = %s\n", name, s ? s : "(missing)");
  if (!s) return 2; u32 n = (strlen(s) + 1) << wide, cap = size ? R32(c, size) : 0; if (type) W32(c, type, 1); if (size) W32(c, size, n); if (!data) return 0; if (cap < n) return 234; if (wide) widen(c, data, s, n / 2); else strcpy(STR(data), s); return 0;
}
F(reg_open_a) { if (getenv("TRACE_FILES")) fprintf(stderr, "registry key %s\n", STR(A(1))); if (!strcasestr(STR(A(1)), "Red Alert 3")) return 2; W32(c, A(4), 0x100); return 0; }
F(reg_open_w) { if (!strcasestr(narrow(c, A(1)), "Red Alert 3")) return 2; W32(c, A(4), 0x100); return 0; }
F(reg_create) { W32(c, A(7), 0x100); if (A(8)) W32(c, A(8), 2); return 0; }
F(reg_get_a) { return reg_value(c, A(1) ? STR(A(1)) : "", A(3), A(4), A(5), 0); } F(reg_get_w) { return reg_value(c, A(1) ? narrow(c, A(1)) : "", A(3), A(4), A(5), 1); }

F(combine_w) {
  char d[1024], f[1024], o[2100]; snprintf(d, sizeof d, "%s", A(1) ? narrow(c, A(1)) : ""); snprintf(f, sizeof f, "%s", A(2) ? narrow(c, A(2)) : "");
  if (f[0] && f[1] == ':') snprintf(o, sizeof o, "%s", f); else if (f[0] == '\\') snprintf(o, sizeof o, "%.2s%s", d, f); else { size_t n = strlen(d); snprintf(o, sizeof o, "%s%s%s", d, n && *f && d[n - 1] != '\\' ? "\\" : "", f); }
  char part[2100] = "", *q = o; size_t n = 0; for (char *t; (t = strsep(&q, "\\"));) { if (!strcmp(t, ".")) continue; if (!strcmp(t, "..")) { char *b = strrchr(part, '\\'); if (b) *b = 0; n = strlen(part); continue; } n += snprintf(part + n, sizeof part - n, "%s%s", n ? "\\" : "", t); }
  widen(c, A(0), part, 260); return A(0);
}
static u32 exists_path(const char *g) { char p[2048]; host_path(g, p, sizeof p); if (!access(p, F_OK)) return 1; set_error(2); return 0; }
F(exists_w) { return exists_path(narrow(c, A(0))); }
static u32 move(const char *a, const char *b) { char p[2048], q[2048]; if (host_path(a, p, sizeof p) | host_path(b, q, sizeof q)) { set_error(5); return 0; } if (!access(q, F_OK)) { set_error(183); return 0; } if (!rename(p, q)) return 1; set_error(2); return 0; }
F(move_a) { return move(STR(A(0)), STR(A(1))); } F(move_w) { return move(narrow(c, A(0)), narrow(c, A(1))); }
static u32 rmdir_path(const char *g) { char p[2048]; if (host_path(g, p, sizeof p)) { set_error(5); return 0; } return !rmdir(p); } F(rmdir_a) { return rmdir_path(STR(A(0))); } F(rmdir_w) { return rmdir_path(narrow(c, A(0))); }
F(copy_a) { char p[2048], q[2048]; host_path(STR(A(0)), p, sizeof p); if (host_path(STR(A(1)), q, sizeof q)) { set_error(5); return 0; } int i = open(p, O_RDONLY); if (i < 0) { set_error(2); return 0; } int o = open(q, O_WRONLY | O_CREAT | (A(2) ? O_EXCL : O_TRUNC), 0644); if (o < 0) { close(i); set_error(80); return 0; } char b[65536]; ssize_t n; int ok = 1; while ((n = read(i, b, sizeof b)) > 0) ok &= write(o, b, n) == n; close(i); close(o); return ok && !n; }
F(file_info) { Obj *o = obj(A(0), FILE_); struct stat s; if (!o || fstat(o->fd, &s)) return 0; u32 p = A(1); u64 t = (u64)s.st_mtime * 10000000 + 116444736000000000ull; memset(PTR(p), 0, 52); W32(c, p, 128); W64(c, p + 4, t); W64(c, p + 12, t); W64(c, p + 20, t); W32(c, p + 28, 1); W32(c, p + 32, (u32)((u64)s.st_size >> 32)); W32(c, p + 36, (u32)s.st_size); W32(c, p + 40, 1); W32(c, p + 48, (u32)s.st_ino); return 1; }

void event_set(u32 h) { Obj *o = obj(h, EVENT); if (!o) return; pthread_mutex_lock(&mx); o->state = 1; pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mx); }

const Host sys_imports[] = {
  {"PathCombineW", 12, combine_w}, {"PathFileExistsW", 4, exists_w}, {"MoveFileA", 8, move_a}, {"MoveFileW", 8, move_w}, {"RemoveDirectoryA", 4, rmdir_a}, {"RemoveDirectoryW", 4, rmdir_w}, {"CopyFileA", 12, copy_a}, {"GetFileInformationByHandle", 8, file_info}, {"SetFileTime", 16, one}, {"SuspendThread", 4, zero},
  {"_getcwd", 0, getcwd_c}, {"_fullpath", 0, fullpath_}, {"GetFullPathNameA", 16, full_name}, {"PathFileExistsA", 4, exists_}, {"GetLogicalDrives", 0, drives},
  {"CloseHandle", 4, close_}, {"CreateFileA", 28, create_a}, {"CreateFileW", 28, create_w}, {"ReadFile", 20, read_}, {"WriteFile", 20, write_}, {"SetFilePointer", 16, seek_}, {"SetFilePointerEx", 20, seek_ex}, {"GetFileSize", 8, size_}, {"GetFileSizeEx", 8, size_ex}, {"FlushFileBuffers", 4, flush_}, {"SetEndOfFile", 4, set_end},
  {"FindFirstFileA", 8, ff_a}, {"FindFirstFileW", 8, ff_w}, {"FindNextFileA", 8, fn_a}, {"FindNextFileW", 8, fn_w}, {"FindClose", 4, close_}, {"CreateDirectoryW", 8, mkdir_w}, {"DeleteFileA", 4, del_a}, {"DeleteFileW", 4, del_w}, {"GetCurrentDirectoryA", 8, getcwd_}, {"SetCurrentDirectoryW", 4, setcwd_w},
  {"GetModuleFileNameW", 12, modname_w}, {"GetCommandLineW", 0, cmdline_w}, {"SHGetSpecialFolderPathA", 16, folder_a}, {"SHGetSpecialFolderPathW", 16, folder_w}, {"GetTempPathA", 8, temp_a}, {"GetWindowsDirectoryW", 8, windir_w}, {"GetDiskFreeSpaceExA", 16, disk_ex}, {"GetDiskFreeSpaceExW", 16, disk_ex},
  {"MultiByteToWideChar", 24, to_wide}, {"WideCharToMultiByte", 32, to_narrow}, {"CreateEventA", 16, event_a}, {"OpenEventA", 12, open_event}, {"SetEvent", 4, set_ev}, {"WSACreateEvent", 0, ws_event}, {"WSASetEvent", 4, set_ev}, {"WSAResetEvent", 4, reset_ev}, {"WSACloseEvent", 4, close_}, {"WSAWaitForMultipleEvents", 20, wait_many}, {"CreateMutexA", 12, mutex_}, {"CreateMutexW", 12, mutex_}, {"ReleaseMutex", 4, rel_mx}, {"CreateSemaphoreA", 16, sem_}, {"ReleaseSemaphore", 12, rel_sem}, {"WaitForSingleObject", 8, wait_},
  {"CreateThread", 24, create_thread}, {"_beginthreadex", 0, begin_thread}, {"ResumeThread", 4, resume_}, {"DuplicateHandle", 28, dup_}, {"GetExitCodeThread", 8, exit_code}, {"SetThreadPriority", 8, one}, {"GetThreadPriority", 4, zero}, {"SetThreadIdealProcessor", 8, zero}, {"GetPriorityClass", 4, one}, {"SetPriorityClass", 8, one},
  {"RegOpenKeyExA", 20, reg_open_a}, {"RegOpenKeyExW", 20, reg_open_w}, {"RegCreateKeyExA", 36, reg_create}, {"RegQueryValueExA", 24, reg_get_a}, {"RegQueryValueExW", 24, reg_get_w}, {"RegSetValueExA", 24, zero}, {"RegCloseKey", 4, zero}, {0}};
