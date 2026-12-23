// Translates raw shader files and writes one Metal source per group. usage: shaders <out prefix> <groups> <files...>
#include <stdio.h>
#include <stdlib.h>
#include "../gfx/d3dsl.h"
int main(int n, char **v) {
  int g = atoi(v[2]), bad = 0, ok = 0; FILE **f = calloc(g, sizeof *f); char p[1024]; static char out[1 << 20]; static uint32_t w[1 << 16];
  for (int i = 0; i < g; i++) { snprintf(p, sizeof p, "%s%02d.metal", v[1], i); f[i] = fopen(p, "w"); fputs(sl_prelude, f[i]); }
  for (int i = 3; i < n; i++) { FILE *in = fopen(v[i], "rb"); size_t k = fread(w, 4, 1 << 16, in); fclose(in); SlInfo s; char name[32]; snprintf(name, sizeof name, "s%d", i - 3); size_t z = sl_translate(w, k, name, 0, out, sizeof out, &s); if (z) { fwrite(out, 1, z, f[i % g]); ok++; } else if (bad++ < 10) printf("%s: %s\n", v[i], s.error); }
  printf("translated %d, failed %d\n", ok, bad); for (int i = 0; i < g; i++) fclose(f[i]); return bad != 0;
}
