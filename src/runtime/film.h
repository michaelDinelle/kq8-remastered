// Reads a film (H.264 in MP4) picture by picture, with the decoder that comes with the system.
#pragma once
#include "cpu.h"
#include <SDL3/SDL.h>
#include <memory>
#include <string>
#include <vector>

struct Film {
    int w = 0, h = 0;
    double due = 0, lasts = 1 / 30.; // when this picture is shown and for how long, in seconds
    std::vector<u8> px;              // BGRA, w * h
    virtual bool next() = 0;         // on to the next picture; false after the last
    virtual ~Film() {}
};
std::unique_ptr<Film> open_film(const std::string &file); // null if it cannot be played
bool film_sound(const std::string &file, SDL_AudioSpec &, Uint8 *&data, Uint32 &size); // packed without loss; to be freed with SDL_free
