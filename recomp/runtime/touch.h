#pragma once
// Camera and battle panels for touch screens, see touch.c. Points are in the game's own pixels.
enum { ON_MAP, ON_PANEL, ON_MINIMAP, ON_NOTHING };
typedef struct { float s, x, y; int clip[4]; } Place; // drawn at s * point + (x, y), inside clip
void touch_pan(float x0, float y0, float x1, float y1); // the ground at the first point moves to the second
void touch_zoom(float factor); void touch_turn(float radians); struct Cpu; void touch_apply(struct Cpu *);
int touch_battle(void);                                 // a battle is on and no menu covers it
int touch_menu_side(int w, int h);                       // width to cover at each side of a menu on a screen wider than 16:9
void panels_setup(int w, int h, float finger, float left, float right, float top); // finger: wanted size of a build button; the rest: space to leave free
void panels_frame(void); int panels_place(const float box[4], Place out[4]);
int panels_hit(float x, float y, float *gx, float *gy);  // what is under a finger, and the point the game knows it by
void panels_pointer(float gx, float gy);                 // where the game's mouse pointer is
float panels_commander(void);                            // right edge of the co-commander's panel in game pixels, or 0 when it is not shown
extern float panels_scale;                               // of the build panel, or 0 when the panels are left alone
extern float touch_view[2];                              // the camera's width and height factors, from the graphics code
