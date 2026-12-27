// Modern controls: mouse camera, camera-relative WASD, centre dot and forgiving aim (modern.cpp).
#pragma once
#include "rt.h"
struct Look {
    float x, y, zoom;
}; // mouse movement since the last frame
extern Look look;
extern bool looking;                      // the mouse turns the view, and there is no cursor
extern bool want_cursor;                  // the key that shows the cursor is held
extern bool center_view;                  // asked to look the way Connor does
extern u8 dirs;                           // movement keys held: 1 forward, 2 left, 4 back, 8 right
extern bool playing, scene;               // user.cpp: the 3D world is on screen; a scripted scene is running
extern int dot;                           // what is under the centre dot: 0 nothing, 1 usable, 2 enemy; -1 hides it
extern bool box_open;                     // something flat, such as a message box, covered the middle of the last frame
constexpr float dot_x = 320, dot_y = 240; // on the game's 640x480 screen: the middle of the view
void press(int vk, bool down);            // user.cpp: a key as the game sees it
void click();                             // user.cpp: the game's left click, where the cursor or dot is
extern bool use_next, attack_held;        // the next click uses things even with a weapon out; the left button is down
extern u64 jump_asked, back_at, ahead_at; // when Space, S and W were last pressed
extern bool mark_on;
extern float mark_x, mark_y; // for fingers: what the big button would use or hit, on the game's screen (dot says which)
extern int weapon_next;      // and what the button for weapons changes that to
int weapon_out();            // 0 hand weapon or fists, 1 bow, 4 put away
extern bool back_arrow;      // the Down arrow is held
// What the player asked for. One place each decides (views() and weapons() in modern.cpp), for both views, as soon as
// Connor is free.
void ask_view();             // first or third person
void ask_weapon(bool cycle); // Tab: put away, hand weapon, bow in turn; F: draw the last one or put it away
void modern_swap();          // once per frame shown
void capture_mouse(bool on);
bool debug_command(const char *w, const char *a);
bool climbing(); // on the rope: Sierra's camera, but his hands are free to go up and down
