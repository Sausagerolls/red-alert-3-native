// Loads the user's program image, connects its imports and starts the translated entry point.
#include "game.h"
#include "clock.h"
#include "host.h"
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
u8 *G; __thread Cpu *cpu; const char *game_dir; char program_path[256], command_line[512]; u32 image_size;
enum { IMPORT = 0x7f000000, PAGES0 = 0x10000000, PAGES1 = 0x7e000000 };
extern const Module mod_d3dx;
const Module *const modules[] = {&mod_game, &mod_d3dx}; const unsigned module_len = 2;
static const Module *owner(u32 a) { for (unsigned k = 0; k < module_len; k++) if (a - modules[k]->base < modules[k]->size) return modules[k]; return 0; }
static const Host *bound[4096]; static unsigned bound_len; static int trace;

// ---- guest memory: page ranges, with a small-block heap carved out of them
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
typedef struct { u32 at, size; } Range;
static Range *ranges; static unsigned range_len, range_cap;           // in use, sorted by address
static u32 pages_locked(u32 size) {
  u32 at = PAGES0; unsigned i = 0;
  for (; i < range_len; i++) { if (ranges[i].at - at >= size) break; at = ranges[i].at + ranges[i].size; }
  if (at > PAGES1 || PAGES1 - at < size) return 0;
  if (range_len == range_cap) ranges = realloc(ranges, sizeof *ranges * (range_cap = range_cap * 2 + 64));
  memmove(ranges + i + 1, ranges + i, sizeof *ranges * (range_len++ - i)); ranges[i] = (Range){at, size}; return at;
}
u32 guest_pages(u32 size) { if (!size || size > PAGES1 - PAGES0) return 0; pthread_mutex_lock(&lock); u32 p = pages_locked((size + 0xffff) & ~0xffffu); pthread_mutex_unlock(&lock); return p; }
int guest_range(u32 a, u32 *at, u32 *size) { int r = 0; pthread_mutex_lock(&lock); for (unsigned i = 0; i < range_len; i++) if (a - ranges[i].at < ranges[i].size) { *at = ranges[i].at; *size = ranges[i].size; r = 1; break; } pthread_mutex_unlock(&lock); return r; }
int guest_unpages(u32 a) { int r = 0; pthread_mutex_lock(&lock); for (unsigned i = 0; i < range_len; i++) if (ranges[i].at == a) {
    mmap(G + a, ranges[i].size, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);   // reads as zero when reused
    memmove(ranges + i, ranges + i + 1, sizeof *ranges * (--range_len - i)); r = 1; break; } pthread_mutex_unlock(&lock); return r; }
static u32 chunk, chunk_end, freelist[20];
enum { MAGIC = 0xa110ca7e };
// Blocks up to 512 KB come from power-of-two classes; larger ones get their own page range (class 0).
u32 guest_alloc(u32 size, u32 align) {
  if (align < 16) align = 16;
  u64 need = (u64)size + 16 + (align > 16 ? align : 0); u32 b, k = 5; while (k < 20 && (1ull << k) < need) k++;
  if (k == 20) { if (need > 0x7f000000 || !(b = guest_pages((u32)need))) return 0; k = 0; }
  else {
    pthread_mutex_lock(&lock); b = freelist[k];
    if (b) freelist[k] = *(u32 *)PTR(b);
    else { if (chunk_end - chunk < 1u << k) { chunk = pages_locked(4 << 20); chunk_end = chunk ? chunk + (4 << 20) : 0; } b = chunk; if (b) chunk += 1u << k; }
    pthread_mutex_unlock(&lock); if (!b) return 0;
  }
  u32 p = (b + 16 + align - 1) & ~(align - 1), *h = PTR(p - 16); h[0] = b; h[1] = k; h[2] = size; h[3] = MAGIC; return p;
}
void guest_free(u32 p) { if (!p) return; u32 *h = PTR(p - 16); if (h[3] != MAGIC) die(cpu, "free of bad pointer %08x", p); h[3] = 0; u32 b = h[0], k = h[1];
  if (!k) { guest_unpages(b); return; } pthread_mutex_lock(&lock); *(u32 *)PTR(b) = freelist[k]; freelist[k] = b; pthread_mutex_unlock(&lock); }
u32 guest_size(u32 p) { return ((u32 *)PTR(p - 16))[2]; }
u32 guest_str(const char *s) { u32 p = guest_alloc(strlen(s) + 1, 0); strcpy(STR(p), s); return p; }

// ---- calls
static void where(Cpu *c) {
  fprintf(stderr, "eax %08x ecx %08x edx %08x ebx %08x esp %08x ebp %08x esi %08x edi %08x\nreturn addresses:", c->r[0], c->r[1], c->r[2], c->r[3], c->r[4], c->r[5], c->r[6], c->r[7]);
  int n = 0; for (u32 a = c->r[4]; n < 14 && a < c->r[4] + 0x2000; a += 4) { u32 v = R32(c, a); if (owner(v) && (G[v - 5] == 0xe8 || G[v - 2] == 0xff || G[v - 3] == 0xff || G[v - 6] == 0xff)) { fprintf(stderr, " %08x", v); n++; } }
  fputc('\n', stderr);
}
// The last calls into the host, kept in memory because writing every call out slows the program many times over.
static struct { const char *name; u32 a[3], from, fs; } ring[256]; static u32 ring_at;
static void last_calls(int n) { for (u32 e = ring_at, i = e > (u32)n ? e - n : 0; i < e; i++) { typeof(ring[0]) *r = &ring[i & 255]; fprintf(stderr, "  [%x] %s(%x, %x, %x) from %08x\n", r->fs, r->name, r->a[0], r->a[1], r->a[2], r->from); } }
static void timeout_(int s) { fprintf(stderr, "\nTIME LIMIT\n"); last_calls(40); _exit(14); }
void die(Cpu *c, const char *fmt, ...) { va_list v; va_start(v, fmt); fflush(stdout); fprintf(stderr, "\nSTOP: "); vfprintf(stderr, fmt, v); fputc('\n', stderr); if (c) where(c); last_calls(12); _exit(3); }
void unsupported(Cpu *c, u32 a) { die(c, "untranslated code at %08x", a); }
const char *host_name(u32 a) { return a >= IMPORT && a < IMPORT + 4 * bound_len ? bound[(a - IMPORT) / 4]->name : ""; }
void dispatch(Cpu *c, u32 t) {
  if (t >= IMPORT && t < IMPORT + 4 * bound_len) {
    const Host *h = bound[(t - IMPORT) / 4];
    if (!h->fn) die(c, "Windows function not implemented yet: %s", h->name);
    if (trace) { typeof(ring[0]) *r = &ring[__atomic_fetch_add(&ring_at, 1, __ATOMIC_RELAXED) & 255]; r->name = h->name; r->a[0] = A(0); r->a[1] = A(1); r->a[2] = A(2); r->from = R32(c, c->r[4]); r->fs = c->fs; }
    u32 v = h->fn(c); c->r[0] = v; c->r[4] += 4 + h->pop; return;
  }
  const Module *m = owner(t); void (*f)(Cpu *) = m ? find(m, t) : 0; if (!f) die(c, "jump to unknown address %08x", t);
  if (trace && m != modules[0]) {
    const Symbol *x = m->exports; while (x->name && x->at != t) x++;
    if (x->name) { u32 a[8]; for (int i = 0; i < 8; i++) a[i] = A(i); f(c); if (c->r[0] >> 31) fprintf(stderr, "%s failed: %x (%x %x %x %x %x %x %x %x) data %08x %08x\n", x->name, c->r[0], a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[1] > 0x10000 ? R32(c, a[1]) : 0, a[1] > 0x10000 ? R32(c, a[1] + 4) : 0); static int once; if (c->r[0] >> 31 && getenv("TRACE_FAIL") && !once++) last_calls(200); return; }
  }
  f(c);
}
u32 call_guest(Cpu *c, u32 fn, int n, const u32 *args) { u32 sp = c->r[4]; while (n) push(c, args[--n]); push(c, 0xdeadbeef); dispatch(c, fn); c->r[4] = sp; return c->r[0]; }
static u32 bind_name(const char *full) {
  const char *name = strstr(full, "!#") ? full : strchr(full, '!') + 1; const Host *h = 0;
  static const Host *const tables[] = {crt_imports, win_imports, sys_imports, stdio_imports, misc_imports, user_imports, d3d_imports, lib_imports, sound_imports};
  for (int k = 0; k < 9 && !h; k++) for (const Host *t = tables[k]; t->name && !h; t++) if (!strcmp(t->name, name)) h = t;
  if (h && h->pop == -1) return h->fn(0);                       // data import: address of a variable
  if (!h) for (unsigned k = 1; k < module_len; k++) for (const Symbol *x = modules[k]->exports; x->name; x++) if (!strcmp(x->name, name)) return x->at;
  if (!h) { if (getenv("LIST_MISSING")) fprintf(stderr, "missing %s\n", full); Host *n = calloc(1, sizeof *n); n->name = strdup(full); h = n; }
  bound[bound_len] = h; return IMPORT + 4 * bound_len++;
}
u32 guest_fn(const Host *h) { if (bound_len == 4096) die(cpu, "too many host functions"); bound[bound_len] = h; return IMPORT + 4 * bound_len++; }
u32 host_import(const char *name) {
  for (unsigned i = 0; i < bound_len; i++) if (!strcmp(bound[i]->name, name) && bound[i]->fn) return IMPORT + 4 * i;
  const Host *all[] = {crt_imports, win_imports, sys_imports, stdio_imports, misc_imports, user_imports, lib_imports};
  for (int k = 0; k < 7; k++) for (const Host *t = all[k]; t->name; t++) if (!strcmp(t->name, name)) { bound[bound_len] = t; return IMPORT + 4 * bound_len++; }
  return 0;
}
void cpuid(Cpu *c) { u32 f = c->r[0]; u32 v[4] = {0, 0, 0, 0};              // a plain SSE2 single-core Pentium 4 class CPU
  if (f == 0) { v[0] = 1; memcpy(&v[1], "Genu", 4); memcpy(&v[3], "ineI", 4); memcpy(&v[2], "ntel", 4); } else if (f == 1) { v[0] = 0xf29; v[3] = 0x07808111 | 1 << 15; }
  c->r[0] = v[0]; c->r[3] = v[1]; c->r[1] = v[2]; c->r[2] = v[3]; }
u64 guest_tsc(void) { return now_ns() * 2; }
static void on_fault(int s, siginfo_t *i, void *u) { u64 a = (u64)i->si_addr - (u64)G; if (a >> 32) die(cpu, "host fault at %p", i->si_addr); die(cpu, "bad guest memory access at %08llx", a); }

void thread_setup(Cpu *c, u32 stack) {
  static u32 tls_src, tls_len; const u32 *opt = PTR(0x400000 + *(u32 *)PTR(0x40003c) + 24); u32 dir = opt[(96 + 9 * 8) / 4];
  memset(c, 0, sizeof *c); c->m = G; c->fcw = 0x27f; cpu = c;
  u32 top = guest_pages(stack) + stack, teb = guest_alloc(0x1000, 4096); memset(PTR(teb), 0, 0x1000); c->r[4] = top - 64; c->fs = teb;
  W32(c, teb, ~0u); W32(c, teb + 4, top); W32(c, teb + 8, top - stack); W32(c, teb + 0x18, teb);
  if (dir) { const u32 *t = PTR(0x400000 + dir); u32 n = t[1] - t[0], b = guest_alloc(n + t[4] + 16, 0), arr = guest_alloc(256, 0); memset(PTR(b), 0, n + t[4]); memcpy(PTR(b), PTR(t[0]), n); W32(c, arr + 4 * *(u32 *)PTR(t[2]), b); W32(c, teb + 0x2c, arr); }
}
static int load_image(const char *path, const Module *m) {
  FILE *f = fopen(path, "rb"); if (!f) { perror(path); return 1; }
  fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); u8 *d = malloc(n); if (fread(d, 1, n, f) != (size_t)n) return 1; fclose(f);
#define D32(o) (*(u32 *)(d + (o)))
  u32 pe = D32(60), tab = pe + 24 + *(u16 *)(d + pe + 20), delta = m->base - D32(pe + 52); memcpy(G + m->base, d, 0x1000);
  if (((D32(pe + 80) + 0xfff) & ~0xfffu) != ((m->size + 0xfff) & ~0xfffu)) { fprintf(stderr, "%s is not the file this program was built from\n", path); return 1; }
  for (int i = 0; i < *(u16 *)(d + pe + 6); i++) { u32 q = tab + 40 * i, vs = D32(q + 8), rs = D32(q + 16); memcpy(G + m->base + D32(q + 12), d + D32(q + 20), rs < vs ? rs : vs); }
  if (delta) for (u32 q = m->base + D32(pe + 160), end = q + D32(pe + 164); q < end;) { u32 page = *(u32 *)PTR(q), len = *(u32 *)PTR(q + 4); if (len < 8) break;
    for (u32 k = 8; k < len; k += 2) { u16 e = *(u16 *)PTR(q + k); if (e >> 12 == 3) { u32 v; memcpy(&v, PTR(m->base + page + (e & 0xfff)), 4); v += delta; memcpy(PTR(m->base + page + (e & 0xfff)), &v, 4); } } q += len; }
  free(d); return 0;
}
int main(int argc, char **argv) {
  if (argc < 4) { fprintf(stderr, "usage: %s <your ra3_1.12.game or ra3ep1_1.0.game> <your game folder> <your d3dx9_35.dll>\n", argv[0]); return 2; }
  trace = getenv("TRACE") != 0; signal(SIGALRM, timeout_); if (getenv("LIMIT")) alarm(atoi(getenv("LIMIT"))); game_dir = argv[2];
  // "ra3_1.12.game" runs with the matching list of data archives, RA3_english_1.12.SkuDef.
  const char *name = strrchr(argv[1], '/'); name = name ? name + 1 : argv[1]; char ver[16] = "";
  if (!game_choose(name) || sscanf(strchr(name, '_'), "_%15[0-9.]", ver) != 1) { fprintf(stderr, "expected ra3_1.12.game, or ra3ep1_1.0.game for Uprising\n"); return 2; }
  size_t vl = strlen(ver); if (vl && ver[vl - 1] == '.') ver[vl - 1] = 0;
  snprintf(program_path, sizeof program_path, "E:\\RA3\\Data\\%s", name);
  snprintf(command_line, sizeof command_line, "\"%s\" -config \"E:\\RA3\\%s_english_%s.SkuDef\"%s%s", program_path, game->sku, ver, getenv("RA3_ARGS") ? " " : "", getenv("RA3_ARGS") ? getenv("RA3_ARGS") : "");
  G = mmap(0, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0); if (G == MAP_FAILED) { perror("mmap"); return 2; }
  mprotect(G, 0x10000, PROT_NONE);
  for (unsigned k = 0; k < module_len; k++) if (load_image(argv[k ? 3 : 1], modules[k])) return 2;
  image_size = mod_game.size;
  struct sigaction sa = {.sa_sigaction = on_fault, .sa_flags = SA_SIGINFO}; sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0);
  static Cpu c; thread_setup(&c, 1 << 20);
  for (unsigned k = 0; k < module_len; k++) for (const Symbol *i = modules[k]->imports; i->name; i++) W32(&c, i->at, bind_name(i->name));
  for (unsigned k = 1; k < module_len; k++) if (!call_guest(&c, modules[k]->entry, 3, (u32[]){modules[k]->base, 1, 0})) die(&c, "%s failed to start", modules[k]->name);
  call_guest(&c, mod_game.entry, 0, 0); return 0;
}
