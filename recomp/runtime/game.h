// The two games this project converts. They share an engine, but its data lies at other addresses in each.
#pragma once
typedef struct {
  const char *program, *sku, *saves;   // start of the program's file name, start of the archive list's name, folder for saved games and options
  unsigned camera, battle;             // the camera object; 1 while the battle takes input
  unsigned left_orders, loaded;        // the option AlternateMouseSetup; 1 from the start of a match to its end
  unsigned settings, resolution;       // the settings object; the text "%d%d" that the option "Resolution" is read with
  unsigned view;                       // the function that works out the camera's view
} Game;
extern const Game *game;
int game_choose(const char *file);     // by the name of the program; 0 if it is neither
