// A helper program, fed through its standard input. Where there are no others to start (iPad), it does nothing.
#pragma once
#include "rt.h"
#include <SDL3/SDL.h>
#include <vector>

struct Tool {
    SDL_Process *p;
    explicit Tool(const std::vector<std::string> &words) {
        std::vector<const char *> v;
        for (auto &w : words) v.push_back(w.c_str());
        v.push_back(nullptr);
        SDL_PropertiesID o = SDL_CreateProperties();
        SDL_SetPointerProperty(o, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, v.data());
        SDL_SetNumberProperty(o, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
        if (!(p = SDL_CreateProcessWithProperties(o))) logf_("cannot start %s: %s\n", v[0], SDL_GetError());
        SDL_DestroyProperties(o);
    }
    Tool(const Tool &) = delete;
    void write(const void *data, size_t n) {
        for (auto *to = p ? SDL_GetProcessInput(p) : nullptr; to && n;) {
            size_t k = SDL_WriteIO(to, data, n);
            data = (const char *)data + k, n -= k;
            if (k) continue;
            if (SDL_GetIOStatus(to) != SDL_IO_STATUS_NOT_READY) return;
            SDL_DelayNS(200000);
        }
    }
    ~Tool() {
        if (!p) return;
        SDL_CloseIO(SDL_GetProcessInput(p));
        SDL_WaitProcess(p, true, nullptr);
        SDL_DestroyProcess(p);
    }
};
