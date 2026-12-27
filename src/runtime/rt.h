// Runtime shared by the native replacements for the Windows libraries.
#pragma once
#include "cpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <initializer_list>
#include <string>
#include <tuple>
#include <type_traits>

extern thread_local Ctx *cur; // guest CPU of this thread
extern bool trace;
constexpr bool PAD = TARGET_OS_IPHONE; // an iPad or iPhone
extern std::string game_dir;
extern std::string data_dir; // where the archives of the worlds are, if they could not be linked into game_dir
u32 guest_call(u32 fn, std::initializer_list<u32> args); // stdcall or cdecl, returns eax
u32 thunk_addr(Fn f);                                    // guest-callable address for a native function
u32 gmalloc(u32 n);                                      // zeroed guest memory
void gfree(u32 p);
u32 gsize(u32 p);
u32 gstrdup(const char *s);
[[noreturn]] void fatal(const char *fmt, ...);
void logf_(const char *fmt, ...);
void reg(const char *name, Fn f);
Fn find_fn(const std::string &name); // null if not implemented
std::string host_path(const char *guest);
std::string real_path(
    const std::string &p); // as it is spelled on the disk: the game does not care about capitals, an iPad does
std::string gformat(const char *fmt, u32 args);
u32 ticks();
// Skipping an in-game scene: its scripts must all run, so the game's clock, timers and sound rush ahead together
// instead.
#include <atomic>
extern std::atomic<bool> skipping;
void skip_ahead(u32 ms); // advance the game's clock
void sound_ahead(u32 ms);

// One thread runs guest code at a time (the game was written for one CPU); blocking calls release it.
void gil_lock();
void gil_unlock();
void gil_yield();
struct Unlocked {
    Unlocked() { gil_unlock(); }
    ~Unlocked() { gil_lock(); }
};
void run_guest_thread(u32 fn, u32 arg); // on a new host thread: run fn(arg) with its own stack

static inline char *S(u32 a) { return a ? (char *)&M8(a) : nullptr; }

template <class T> static inline T rdarg(u32 &sp) {
    T v;
    memcpy(&v, &M8(sp), sizeof v);
    sp += sizeof v;
    return v;
}
static inline void fpush(Ctx *c, double v) {
    c->top = (c->top - 1) & 7;
    c->st[c->top] = v;
}
static inline double fpop(Ctx *c) {
    double v = c->st[c->top];
    c->top = (c->top + 1) & 7;
    return v;
}
template <class R, class... A> void do_call(Ctx *c, R (*f)(A...), bool std) {
    u32 sp = c->r[ESP] + 4;
    std::tuple<A...> a{rdarg<A>(sp)...};
    if constexpr (std::is_void_v<R>)
        std::apply(f, a);
    else {
        R r = std::apply(f, a);
        if constexpr (std::is_floating_point_v<R>)
            fpush(c, r);
        else
            c->r[EAX] = (u32)r;
    }
    c->r[ESP] = std ? sp : c->r[ESP] + 4;
}
template <auto F, bool Std> void native(Ctx *c) { do_call(c, F, Std); }
#define STD(name, ...) reg(name, &native<+[] __VA_ARGS__, true>)
#define CDECL(name, ...) reg(name, &native<+[] __VA_ARGS__, false>)

void init_crt();
void init_kernel();
void init_user();
void init_glide();
void init_sound();
void init_movie();
