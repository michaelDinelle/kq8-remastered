// The world moves 15 times a second. Draw it in between: everything glides from where it was at the last tick but one
// to where it is now.
#pragma once
#include "rt.h"
struct Xf {
    u32 flags;
    float m[9], p[3];
};                                     // the game's transform: three rows and a position
Xf smooth_model(u32 image);            // where a model is drawn now
Xf smooth_camera(u32 mover_transform); // the game's own camera
void smooth_point(int slot, float *p); // the same for a point that moves with the ticks; one slot each
// first person: this model (Connor, just his arms) moves with the view, or is not drawn at all
extern u32 view_model;
extern bool view_hidden;
extern float view_heading, view_tilt, view_eye[3];
extern int parts_seen, parts_mixed;
extern float refresh; // glide.cpp: seconds between two pictures on this screen
