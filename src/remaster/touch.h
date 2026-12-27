// Fingers (touch.cpp): they ask for the same things as the keys and the mouse, in the same places. menu.cpp draws what
// they can press.
#pragma once
#include "rt.h"
union SDL_Event;
struct SDL_Rect;
extern bool touch; // the last thing used was a finger, not a key or a mouse
struct Stick {
    float x, y;
    bool on() const { return x || y; }
};
extern Stick stick; // the left thumb: right and ahead, at most 1 long
enum { B_ACT, B_JUMP, B_WEAPON, B_VIEW, B_MENU, B_BAG, BUTTONS };
struct Hud { // places in points of the window
    struct {
        float x, y, r;
        bool down;
    } b[BUTTONS];
    float x, y, knob_x, knob_y, r;
    bool held; // the stick: its middle never moves, only the knob goes with the thumb
    struct {
        float x, y, w, h;
    } skip;
    bool can_skip; // the word that ends a scene, shown for a while after a tap
};
extern Hud hud;
extern bool film; // movie.mm: one of the big films is showing
void touch_event(const SDL_Event &e);
void touch_frame();                // once per picture
void box_snap(float &x, float &y); // menu.cpp: on Sierra's message box, in the game's pixels
bool map_open();                   // menu.cpp
void safe_area(SDL_Rect &r);
void tap_soon();     // a click where the game's pointer now is, once it has arrived there
extern bool holding; // glide.cpp: the game's pointer is a thing from the bag, not the arrow
extern u32 errand;   // modern.cpp: what he is walking to because it was tapped from too far away
// user.cpp
bool to_game(float &x, float &y); // from the window to the game's 640x480 screen; false beside it
void game_point(float x, float y);
void game_click(bool twice);
void game_release();
void game_describe();
void type_key(int vk);
void type_letter(char c);
