// The Options screen (menu.cpp) and what is set there beyond the game's own Options.cs.
#pragma once
#include "rt.h"
union SDL_Event;
enum Act { FORWARD, BACK, LEFT, RIGHT, JUMP, RUN, USE, MODIFY, WEAPON, DRAW, VIEW, CENTER, CURSOR, MAP, BAR, ACTS };
struct Settings {
    int mouse = 50, invert = 0, height = 0, original = 0, lens = 99,
        full = 0; // height: of the world's picture, 0 as sharp as the window can show; lens: degrees across in first
                  // person, in 16:9
    u8 key[ACTS] = {'W', 'S', 'A', 'D', 32, 'R', 'E', 16, 9, 'F', 'V', 36, 'Q', 'M', 'I'}; // Windows key codes
};
extern Settings set;
void load_settings();
extern bool menu_open; // one of our pages is up: it gets the input, and is shown instead of the game's picture
void menu_look();
bool loading_look();                 // a world is being loaded: menu_draw() has a wide picture for it
bool menu_event(const SDL_Event &e); // true: used up
void film_label(std::string words);  // a film title in the corner
void bars_at(
    int &high,
    int &low); // the last row of the upper inventory bar and the first of the lower one, wherever they have slid to
void overlay(int w, int h); // over the picture of the world: message boxes, the pointer, and what fingers can press
void film_overlay(int w, int h);                                        // over one of the big films
void pointer_picture(const void *rgba, int w, int h, float x, float y); // x, y: from the point it points with
unsigned menu_draw(int w, int h); // returns a texture, upside down like the game's own picture
int vk(int scancode);             // user.cpp
void full_screen(bool on);
bool is_full_screen();
