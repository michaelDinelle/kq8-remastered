#pragma once
#include "rt.h"
void video_open();
bool load_gl(); // glide.cpp: once the window is there; false if the graphics driver is too old
void script_input();
void request_shot(const char *file);
// Show a 32-bit BGRA movie frame full screen.
void show_frame(const void *bgra, int w, int h, int stride);
void record_frame(int w, int h);
void record_take(const char *name);
