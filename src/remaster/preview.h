// Previews in the options (preview.cpp): what a setting does, shown where the player stands, or else in Daventry.
#pragma once
#include "rt.h"
// --- taking the pictures: in the moment after Escape, before the menu opens ---
bool preview_ask();     // Escape in play: true if it has to wait for the pictures
bool preview_step();    // glide.cpp, once per picture drawn: true if this one is not for the screen
bool preview_restore(); // glide.cpp, when the picture has its usual size again
extern bool snapping;   // some are being taken: no inventory bars, no dot
extern bool relight; // while they are, fires do not flicker, or that would be the difference between two pictures; this
                     // lets one change of light through
extern bool peeking; // this one is through Connor's eyes, whatever the view
void preview_film(const std::string &what); // for the films in the app (previews.py)
// --- showing them ---
struct View {
    unsigned tex = 0;
    float u0, v0, u1, v1, ratio;
    const char *where;
}; // ratio: width to height; where: a word about the place
enum Subject { P_LIGHT, P_CONNOR, P_MONSTER, P_CHARACTER, P_OBJECT, P_HEIGHT, P_MODE, P_LENS, P_BRIGHT, SUBJECTS };
View preview(Subject s, int value); // tex 0: nothing to show
// glide.cpp
unsigned game_picture(float *side, int *w = nullptr,
                      int *h = nullptr); // what the game drew, how much wider than 4:3 it is, and its size
