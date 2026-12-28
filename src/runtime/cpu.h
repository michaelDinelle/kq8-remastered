// Guest CPU state and helpers used by the generated code.
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef u16 __attribute__((aligned(1), may_alias)) u16a;
typedef u32 __attribute__((aligned(1), may_alias)) u32a;
typedef u64 __attribute__((aligned(1), may_alias)) u64a;
typedef float __attribute__((aligned(1), may_alias)) f32a;
typedef double __attribute__((aligned(1), may_alias)) f64a;

// The 4 GB guest address space is mapped at this fixed host address.
// Where the game's memory lies: on a Mac above the range reserved for the graphics card, on an iPad below the end of
// what an app gets, on Windows between what it hands out from the bottom and from the top, each time elsewhere.
#include "platform.h"
#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR
#define MB 0x300000000ull
#define MEMORY 0x40000000ull // how much of its 4 GB can be used
#elif defined _WIN32
#define MB 0x200000000000ull
#define MEMORY 0x100000000ull
#else
#define MB 0x10000000000ull
#define MEMORY 0x100000000ull
#endif
#define M8(a) (*(u8 *)(MB + (u32)(a)))
#define M16(a) (*(u16a *)(MB + (u32)(a)))
#define M32(a) (*(u32a *)(MB + (u32)(a)))
#define M64(a) (*(u64a *)(MB + (u32)(a)))
#define F32(a) (*(f32a *)(MB + (u32)(a)))
#define F64(a) (*(f64a *)(MB + (u32)(a)))

enum { EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI };
struct Ctx {
    u32 r[8];
    double st[8];
    u32 top;
    u16 fsw, fcw; // fsw holds only C0..C3
    u32 fsbase;
};
typedef void (*Fn)(Ctx *);
extern double wide_ratio; // window aspect relative to 4:3
bool wide_changed();
double pick_x(double x);
double melee_bonus(u32 target);
void on_tick(u32 event);
u32 smooth_bone(u32 part);
bool lights_changed(u32 list);
u32 after_credits();
void smooth_vertex(u32 packed, u32 point, u32 normal);
void even_step(u32 obj, u32 step);
bool flipping();
bool no_stagger(u32 obj);
void scene_move(u32 obj, u32 argv);
u32 picked(u32 obj);
void melee_target(u32 who);
double pick_y(double y);
void camera_rect(u32 r);
struct CodeEntry {
    u32 a;
    Fn f;
};
struct ImportEntry {
    u32 iat;
    const char *name;
};
extern const CodeEntry code_table[];
extern const ImportEntry import_table[];
extern const int import_count;
extern Fn import_fn[];
void call_addr(Ctx *c, u32 addr);
[[noreturn]] void bad_insn(Ctx *c, u32 addr);

void clobbered(Ctx *c, u32 ret, u32 ebx, u32 ebp, u32 esi, u32 edi);
#define TEXT_LO 0x401000u
#define TEXT_HI 0x57d200u

static inline u32 parity(u32 r) { return !__builtin_parity(r & 0xff); }
static inline void fcmp(Ctx *c, double a, double b) {
    c->fsw = (a != a || b != b) ? 0x4500 : a < b ? 0x0100 : a == b ? 0x4000 : 0;
}
static inline double fround_cw(Ctx *c, double x) {
    switch ((c->fcw >> 10) & 3) {
    case 0: return __builtin_roundeven(x);
    case 1: return floor(x);
    case 2: return ceil(x);
    default: return trunc(x);
    }
}
static inline u32 fist32(Ctx *c, double x) {
    x = fround_cw(c, x);
    return (x >= -2147483648.0 && x <= 2147483647.0) ? (u32)(s32)x : 0x80000000u;
}
static inline u16 fist16(Ctx *c, double x) {
    x = fround_cw(c, x);
    return (x >= -32768.0 && x <= 32767.0) ? (u16)(s16)x : 0x8000u;
}
static inline u64 fist64(Ctx *c, double x) {
    x = fround_cw(c, x);
    return (x >= -9223372036854775808.0 && x < 9223372036854775808.0) ? (u64)(s64)x : 0x8000000000000000ull;
}
double load80(u32 a);
void store80(u32 a, double v);

static inline void rep_movs(u32 &di, u32 &si, u32 n, u32 sz, int df) {
    if (df) {
        for (; n; n--, di -= sz, si -= sz) memmove(&M8(di), &M8(si), sz);
        return;
    }
    u32 len = n * sz;
    if (di - si >= len)
        memmove(&M8(di), &M8(si), len);
    else
        for (u32 i = 0; i < len; i += sz) memmove(&M8(di + i), &M8(si + i), sz);
    di += len;
    si += len;
}
static inline void rep_stos(u32 &di, u32 v, u32 n, u32 sz, int df) {
    for (; n; n--, di += df ? -sz : sz) memcpy(&M8(di), &v, sz);
}
