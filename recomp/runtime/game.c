#include "game.h"
#include <string.h>
#include <strings.h>
static const Game games[] = {
  {"ra3_1.12.", "RA3", "Red Alert 3", 0xce0954, 0xce650c, 0xce817c, 0xcd7ad8, 0xce08bc, 0xc16b3c, 0x62a350},
  {"ra3ep1_1.0.", "RA3EP1", "Red Alert 3 Uprising", 0xcf32fc, 0xcf8eec, 0xcfab7c, 0xcea458, 0xcf3264, 0xc2449c, 0x638110},
};
const Game *game = games;
int game_choose(const char *file) {
  for (unsigned i = 0; i < sizeof games / sizeof *games; i++) if (!strncasecmp(file, games[i].program, strlen(games[i].program))) { game = &games[i]; return 1; }
  return 0;
}
