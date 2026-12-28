#include <deque>
#include "modern.h"
#include "menu.h"
#include "preview.h"
#include "smooth.h"
#include "touch.h"
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_stdinc.h>
#include <math.h>
#include <algorithm>
#include <vector>

Look look;
bool looking, want_cursor, center_view;
u8 dirs;
int dot = -1;
bool box_open;
bool use_next, attack_held;
static bool first_person;
float film_turn;
static float yaw, pitch, dist = 2600, shown = 2600; // the camera
static u32 connor, mover;
struct V {
    float x, y, z;
};
static V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
static float dotp(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float len(V a) { return sqrtf(dotp(a, a)); }
static V rdv(u32 p) { return {F32(p), F32(p + 4), F32(p + 8)}; }
static void wrv(u32 p, V v) {
    F32(p) = v.x;
    F32(p + 4) = v.y;
    F32(p + 8) = v.z;
}
static V eye, right_, fwd, up_;
static bool have_eye;
static float half; // the camera as drawn, after the game's wall check; half the angle across the game's own 640 columns
extern float cursor_x, cursor_y;
static V pointed() {
    float t = tanf(half) / 320;
    V d = fwd + right_ * ((cursor_x - dot_x) * t) + up_ * ((dot_y - cursor_y) * t);
    return d * (1 / len(d));
} // where the game's pointer points: straight ahead, unless a finger put it elsewhere
static bool project(V p, float &x, float &y) {
    V d = p - eye;
    float z = dotp(d, fwd), t = tanf(half) / 320;
    if (!have_eye || z < 200) return false;
    x = dot_x + dotp(d, right_) / z / t;
    y = dot_y - dotp(d, up_) / z / t;
    return true;
} // and back
static float slack() {
    return !touch ? 0 : cursor_x == dot_x && cursor_y == dot_y ? .3f : .05f;
} // the thumb on the button does not aim; a finger on the thing nearly does

// --- the game's objects ---
static u32 lookup(u32 id) {
    u32 save = cur->r[ECX];
    cur->r[ECX] = M32(connor + 0x14);
    u32 r = guest_call(0x535fa0, {id});
    cur->r[ECX] = save;
    return r;
}
static u32 cast(u32 p, u32 from, u32 to) { return p ? guest_call(0x576154, {p, 0, from, to, 0}) : 0; }
static u32 world() {
    return !connor ? 0 : cast(lookup(0x80c), 0x5ad938, 0x5b1150);
} // no Connor yet just after the menu
static const char *name(u32 o) {
    u32 p = M32(o + 0x20);
    return p ? S(p) : "?";
}
static V where(u32 o) { return rdv(M32(o + 0x268) + 0xb0); }
static int state(u32 o) {
    u32 s = M32(o + 0x105c), save = cur->r[ECX];
    if (!s) return 0;
    cur->r[ECX] = s;
    u32 r = guest_call(M32(M32(s) + 0x20), {});
    cur->r[ECX] = save;
    return r;
}
struct Thing {
    u32 obj, mask;
    V lo, hi;
    V mid() const { return (lo + hi) * .5f; }
};
static std::vector<Thing> things() {
    std::vector<Thing> r;
    u32 w = connor ? world() : 0;
    if (!w) return r;
    for (u32 p = M32(w + 0x28), n = M32(w + 0x1c); n--; p += 4) {
        u32 e = M32(p), o = M32(e + 8);
        if (o && !(M32(o + 4) & 1) && o != connor) r.push_back({o, M32(e + 0x74), rdv(e + 0x5c), rdv(e + 0x68)});
    }
    return r;
}

// --- aim: a click needs only to be near something, and starts from the camera as drawn ---
enum { HAND = 0, RANGED = 1, SHEATHED = 4 };
static int mode() { return M32(connor + 0xc6c); }
static u32 kind(const std::vector<Thing> &all, u32 o) {
    for (auto &t : all)
        if (t.obj == o) return t.mask;
    return 8;
} // 0x20 can be used, 0x40 can be hit, 8 buildings and ground
static bool monster(u32 o) { return M32(o) == 0x58139c; }
static bool enemy(u32 o, u32 mask) { return monster(o) && (mask & 0x40); }
static u32 hit(V from, V to, u32 mask) { // the first object in the way
    static u32 buf = gmalloc(32);
    u32 w = world(), save = cur->r[ECX];
    if (!w) return 0;
    wrv(buf, from);
    wrv(buf + 12, to);
    M32(buf + 24) = 0;
    cur->r[ECX] = w;
    guest_call(0x463600, {buf, buf + 24, 0, mask, 0, 1});
    cur->r[ECX] = save;
    return cast(M32(buf + 24), 0, 0x5adc80);
}
static float clear(V from, V to, u32 mask) { // how much of the way is free, 0 to 1, with a little room to spare
    static u32 buf = gmalloc(256);
    u32 w = world(), save = cur->r[ECX];
    if (!w) return 1;
    wrv(buf, from);
    wrv(buf + 12, to);
    M32(buf + 24) = 0;
    cur->r[ECX] = w;
    u32 found = guest_call(0x463600, {buf, buf + 24, 0, mask, buf + 32, 1});
    cur->r[ECX] = save;
    float l = len(to - from);
    return found ? SDL_clamp((len(rdv(buf + 32) - from) - 260) / l, .05f, 1.f) : 1;
}
static float reach() { return mode() == RANGED ? 30000 : mode() == HAND ? 4000 : 3700; }
static bool handy(u32 o) { return M32(o) == 0x580684 || M32(o) == 0x582c84; } // things to pick up, and doors
struct Target {
    u32 obj, mask;
    V at;
    bool near_;
}; // near_: not under the dot itself, but at this place
static bool visible(u32 o, V feet,
                    V from) { // things stand on their position: find a point at which a ray meets this one
    V d = feet - from;
    float l = hypotf(d.x, d.y) + 1;
    V side = {-d.y / l, d.x / l, 0};
    for (float w : {0.f, 200.f, -200.f})
        for (float h : {700.f, 0.f, 150.f, 400.f, 1000.f, 1500.f}) {
            V at = feet + side * w + V{0, 0, h};
            if (hit(from, at + (at - from) * .2f, 0x68) == o) return true;
        }
    return false;
}
static Target aim(V dir) { // what a click along dir means
    int md = mode();
    u32 mask = md == HAND ? 0x60 : md == RANGED ? 0x68 : 0x20;
    V me = where(connor) + V{0, 0, 900};
    auto all = things();
    bool finger = touch && slack() < .1f; // which he follows to where it points
    if (u32 o = hit(eye, eye + dir * 60000, mask); o && o != connor)
        if (u32 m = kind(all, o); !(m & 8) && ((m & 0x20) || enemy(o, m))) return {o, m, {}, false};
    struct C {
        float score;
        u32 obj, mask;
        V at;
    };
    std::vector<C> v;
    if (md == HAND) { // a fight: whoever is nearest, ahead first, but anyone close enough to strike counts
        for (auto &t : all)
            if (enemy(t.obj, t.mask)) {
                V to = t.mid() + V{0, 0, 900} - me;
                float d = len(to), side = (to.x * dir.x + to.y * dir.y) / (d + 1);
                if (d < 3500 && (side > -.2f || d < 1900)) v.push_back({d * (1.5f - side), t.obj, t.mask, t.mid()});
            }
        std::sort(v.begin(), v.end(), [](const C &a, const C &b) { return a.score < b.score; });
        for (auto &k : v)
            if (u32 o = hit(me, k.at + V{0, 0, 900}, 0x68); !o || o == k.obj)
                return {k.obj, k.mask, k.at, true}; // no wall between
        v.clear();
    }
    for (auto &t : all)
        if (((t.mask & 0x28) == 0x20 && (md != HAND || handy(t.obj))) ||
            ((md == RANGED || finger) && md != SHEATHED && enemy(t.obj, t.mask))) {
            V feet = t.mid(), to = feet + V{0, 0, enemy(t.obj, t.mask) ? 700.f : 0.f} - eye;
            float d = len(to), off = acosf(SDL_clamp(dotp(to, dir) / (d + 1), -1.f, 1.f));
            float away = len(feet - me);
            if (away < (finger ? 16000 : reach()) &&
                off < atanf(500 / d) +
                          (md == RANGED  ? .04f
                           : away < 2400 ? .25f
                                         : .08f) +
                          slack() * (md == RANGED ? .4f : 1)) // things at his feet are hard to point at from behind him
                v.push_back({off, t.obj, t.mask, feet});
        }
    std::sort(v.begin(), v.end(), [](const C &a, const C &b) { return a.score < b.score; });
    for (size_t i = 0; i < v.size() && i < 3; i++)
        if (visible(v[i].obj, v[i].at, eye)) { // seen, and no wall between it and Connor either
            u32 o = hit(me + V{0, 0, 500}, v[i].at + V{0, 0, 200}, 0x68);
            if (!o || o == v[i].obj || !(kind(all, o) & 8)) return {v[i].obj, v[i].mask, v[i].at, true};
        }
    return {};
}
static u32 chosen;
static V chosen_at;
u32 errand;
static u64 errand_since;
void f_45aa20_game(Ctx *c);
void click_ray(Ctx *c) { // screen point in ecx -> world ray in edx
    u32 out = c->r[EDX];
    chosen = 0;
    f_45aa20_game(c);
    if (!have_eye || !connor) return;
    V dir = rdv(out + 12) - rdv(out);
    dir = dir * (1 / len(dir));
    wrv(out, eye);
    wrv(out + 12, eye + dir * 60000);
    u32 save = c->r[EAX];
    Target t = aim(dir);
    c->r[EAX] = save;
    if (t.near_) chosen = t.obj, chosen_at = t.at;
    static bool log = getenv("KQ_INPUT");
    if (log) logf_("PICK mode %d %s%s\n", mode(), t.obj ? name(t.obj) : "nothing", t.near_ ? " (near)" : "");
}
u32 picked(u32 obj) { return chosen ? chosen : obj; } // what a click with the ordinary cursor found
void f_464170_game(Ctx *c);
void weapon_pick(Ctx *c) { // the same for weapons: arguments point, mask, place and object found
    u32 place = M32(c->r[ESP] + 12), obj = M32(c->r[ESP] + 16);
    f_464170_game(c);
    if (chosen) {
        M32(obj) = chosen;
        V at = chosen_at;
        if (monster(chosen)) at.z += 700;
        wrv(place, at);
    }
}
void f_48a770_game(Ctx *c);
void on_click(Ctx *c) { // ecx Connor
    u32 me = c->r[ECX];
    connor = me;
    bool use = use_next;
    use_next = false;
    auto go_there = [&](const Target &t) { // a finger on something out of reach: he goes there first
        static bool log = getenv("KQ_INPUT");
        if (log)
            logf_("PICK finger mode %d on %s at %.0f %.0f\n", mode(), t.obj ? name(t.obj) : "nothing", cursor_x,
                  cursor_y);
        if (!touch || slack() > .1f || !t.obj || !have_eye) return false;
        V at = where(t.obj);
        for (auto &x : things())
            if (x.obj == t.obj) at = x.mid();
        V d = at - where(me);
        d.z = 0;
        if (len(d) < (enemy(t.obj, t.mask) ? 2200 : 3400) || len(d) > 16000 || !visible(t.obj, at, eye)) return false;
        errand = t.obj;
        errand_since = SDL_GetTicks();
        return true;
    };
    if (touch && go_there(aim(pointed()))) {
        c->r[EAX] = 1;
        c->r[ESP] += 8;
        return;
    }
    if (looking && !use && mode() == SHEATHED) { // clicking on an enemy means a fight
        M32(me + 0xc6c) = HAND;
        Target t = aim(pointed());
        M32(me + 0xc6c) = SHEATHED;
        if (t.obj && enemy(t.obj, t.mask) && !(t.mask & 0x20)) {
            go_there(t);
            ask_weapon(false);
            c->r[EAX] = 1;
            c->r[ESP] += 8;
            return;
        }
    }
    u32 md = mode();
    if (looking && !use && md != SHEATHED)
        if (Target t = aim(pointed()); t.obj && handy(t.obj)) use = true; // no need to put the weapon away
    if (use) M32(me + 0xc6c) = SHEATHED;
    f_48a770_game(c);
    if (use && M32(me + 0xc6c) == SHEATHED) M32(me + 0xc6c) = md;
}
// Hand weapons: distance used to be measured to the middle of a monster, however wide, and a swing only counted for the
// one clicked on.
double melee_bonus(u32 target) {
    if (!connor || !target || !monster(target)) return 0;
    V d = where(target) - where(connor);
    float up = fabsf(d.z) < 2000 ? len(d) - hypotf(d.x, d.y) : 0; // hovering overhead is still within reach
    for (auto &t : things())
        if (t.obj == target) return 400 + up + SDL_clamp((t.hi.x - t.lo.x - 4500) * .2f, 0.f, 1500.f);
    return 400 + up;
}
void melee_target(u32 who) {
    if (who != connor || M32(who + 0xc74)) return;
    V me = where(who), y = rdv(M32(who + 0x268) + 0x98) * -1;
    u32 best = 0;
    float bd = 1248;
    for (auto &t : things())
        if (enemy(t.obj, t.mask)) {
            V to = t.mid() - me;
            float d = len(to);
            if (dotp(to, y) > .5f * d && (d -= melee_bonus(t.obj)) < bd) best = t.obj, bd = d;
        }
    if (best) {
        u32 save = cur->r[ECX];
        cur->r[ECX] = who;
        guest_call(0x467950, {best});
        cur->r[ECX] = save;
    }
}

// --- the view and the weapon: the game refuses to change either while Connor is in the middle of something, so
// remember what was asked ---
static bool busy() { return M32(connor + 0x111c); }
static bool free_() {
    u32 s = state(connor);
    return !scene && !M32(connor + 0x1114) && !busy() && (s == 2 || s == 4);
} // standing or moving
static u64 view_asked;
void ask_view() { view_asked = view_asked ? 0 : SDL_GetTicks(); }
static void method(u32 obj, u32 fn, std::initializer_list<u32> args) {
    u32 save = cur->r[ECX];
    cur->r[ECX] = obj;
    guest_call(fn, args);
    cur->r[ECX] = save;
}
static void views(u32 f) { // Connor's flag (0x1120) is the truth: he changes model with it, and the camera must agree
    static u64 apart;
    u64 now = SDL_GetTicks();
    bool first = M32(connor + 0x1120);
    if (view_asked && now - view_asked > 3000) view_asked = 0; // a scripted place that insists on its own view
    if (view_asked && free_() && M32(connor + 0x1150) && !M32(f + 0x300)) {
        view_asked = 0;
        first = !first;
        M32(connor + 0x1120) = first;
        M32(connor + 0x264) = !first;
        method(connor, 0x485880, {});
        method(M32(connor + 0x105c), 0x43d170, {});
        method(f, 0x4321b0, {first});
        apart = 0;
        return;
    }
    if (scene || M32(f + 0x300) || !!M32(f + 0x324) == first)
        apart = 0;
    else if (!apart)
        apart = now;
    else if (now - apart > 300)
        apart = 0, logf_("view: camera brought back to Connor\n"), method(f, 0x4321b0, {first});
}
static int weapon_asked = -1, last_weapon = HAND;
static u64 weapon_when;
static bool has_bow() { // without one, the inventory holds a stand-in
    u32 save = cur->r[ECX];
    cur->r[ECX] = 0x51e;
    u32 none = guest_call(0x44e840, {});
    cur->r[ECX] = M32(connor + 0xd08);
    u32 r = guest_call(0x451350, {none});
    cur->r[ECX] = save;
    return !r;
}
int weapon_next = SHEATHED;
static int after(int m) { return m == SHEATHED ? HAND : m == HAND && has_bow() ? RANGED : SHEATHED; } // in turn
static void ask_for(int m) {
    weapon_asked = m == mode() ? -1 : m;
    weapon_when = SDL_GetTicks();
}
void ask_weapon(bool cycle) {
    if (!connor) return;
    int from = weapon_asked >= 0 ? weapon_asked : mode();
    if (last_weapon == RANGED && !has_bow()) last_weapon = HAND;
    ask_for(!cycle ? from == SHEATHED ? last_weapon : SHEATHED : after(from));
}
static void weapons() {
    if (mode() != SHEATHED) last_weapon = mode();
    if (weapon_asked < 0) return;
    if (weapon_asked == mode() || SDL_GetTicks() - weapon_when > 3000) {
        weapon_asked = -1;
        return;
    }
    if (!free_()) return;
    if (weapon_asked == SHEATHED) M32(connor + 0x1170) = mode() == RANGED; // the game draws this one next, too
    u32 s = M32(connor + 0x105c);
    method(s, M32(M32(s) + 0x34), {(u32)weapon_asked, 0});
    weapon_asked = -1;
}
static void jumps();
static void hold(bool u, bool d) {
    static bool up, down;
    if (u != up) press(38, up = u);
    if (d != down) press(40, down = d);
} // the game's own keys for walking and climbing
static bool on_rope() { return state(connor) == 0x1000; }
bool climbing() { return connor && playing && on_rope(); }
static void climb() {
    static bool was;
    bool is = on_rope();
    if (is || was) {
        float y = stick.on() ? stick.y : !!(dirs & 1) - !!(dirs & 4);
        hold(is && !box_open && y > .3f, is && !box_open && y < -.3f);
    }
    was = is;
}                        // up and down the rope, wherever the view points
static void watchdog() { // an action that never ends (its animation may not exist in the other view) would lock
                         // everything for good
    static u64 since;
    static u32 frame;
    u32 i = M32(connor + 0x818), n = i ? M32(i + 8) ^ M32(i + 4) : 0, s = state(connor);
    u64 now = SDL_GetTicks();
    if (!busy() || scene || M32(connor + 0x1114) || (s != 2 && s != 4) || (n != frame && !(i && M32(i + 0x10)))) {
        frame = n;
        since = now;
        return;
    } // a loop has no end to wait for
    if (now - since > 1500)
        logf_("freed from an action that never ended: %s\n", S(connor + 0x848)), M32(connor + 0x111c) = 0, since = now;
}
bool no_stagger(u32 o) { return o == connor && state(o) != 0x40; } // but a jump into a wall still ends there
// While Connor turns the cursed beast into a unicorn, his animation brings a beast of its own, and the real one waits just
// beside the picture: beside a 4:3 one, that is. The game's own switch hides it; the scene removes it at the end. No other
// scene in the game parks anyone where a wide picture sees them.
void scene_move(u32 o, u32 argv) {
    if (!strcmp(S(M32(argv + 8)), "0") && !SDL_strcasecmp(S(M32(argv + 4)), "Uglybeast")) method(o, 0x4baf60, {1});
}

// --- frame: called just before the game sets up its view ---
static int steps; // for KQ_VIEW
bool mark_on;
float mark_x, mark_y;
int weapon_out() { return connor ? mode() : SHEATHED; }
void f_4b8290_game(Ctx *c);
// Film camera for trailers (scripts only): "cine x,y,z,yaw,pitch,x2,y2,z2,yaw2,pitch2,SECONDS[,LENS[,EASE[,1]]]" glides
// between two places (1: heights count from Connor's feet); "orbit
// NAME,far,angle,height,far2,angle2,height2,SECONDS[,LENS[,AIM]]" circles a thing, or follows Connor, looking at it.
// "cine hide" only hides the cursor. "cine off" gives everything back.
static struct {
    int kind;
    float a[5], b[5], secs, lens, ease, aim;
    bool him;
    V mid;
    u64 t0;
} cine;
bool filming;
static struct {
    V to;
    float aside, rate;
} steer;
static u64 steering; // a script's player turns the view as a hand would
static struct {
    float y0, p0, y1, p1, secs;
    u64 t0;
} pan; // "pan yaw,pitch,SECONDS": the player's own view turns there, gently
static bool cine_view(V &at, V &r, V &fw, V &u) {
    if (!cine.kind) return false;
    float t = SDL_clamp((SDL_GetTicksNS() - cine.t0) / 1e9f / cine.secs, 0.f, 1.f),
          k = cine.ease ? t * t * (3 - 2 * t) : t, v[5];
    for (int i = 0; i < 5; i++) v[i] = cine.a[i] + (cine.b[i] - cine.a[i]) * k;
    float y = v[3], p = v[4];
    at = {v[0], v[1], v[2]};
    if (cine.kind == 2) {
        if (cine.him && connor) {
            Xf x = smooth_model(connor + 0x4c4);
            memcpy(&cine.mid, x.p, 12);
        }
        V m = cine.mid + V{0, 0, cine.aim};
        at = m + V{sinf(v[1]) * v[0], -cosf(v[1]) * v[0], v[2]};
        V d = m - at;
        y = atan2f(-d.x, d.y), p = atan2f(d.z, hypotf(d.x, d.y));
    }
    float sz = sinf(y), cz = cosf(y), sx = sinf(p), cx = cosf(p);
    r = {cz, sz, 0}, fw = {-sz * cx, cz * cx, sx}, u = {sz * sx, -cz * sx, cx};
    return true;
}
void camera_frame(Ctx *c) {
    static bool dismiss = getenv("KQ_DISMISS");
    static u64 pressed;
    if (dismiss && box_open && SDL_GetTicks() - pressed > 250)
        pressed = SDL_GetTicks(), press(13, true), press(13, false); // test scripts
    static u64 last;
    u64 now = SDL_GetTicks(), ns = SDL_GetTicksNS();
    float dt = SDL_min((ns - last) / 1e9f, .1f);
    last = ns;
    u32 cam = c->r[ECX], f = M32(cam + 0x90);
    mover = f;
    if (f && connor && playing && M32(connor + 0x105c)) { views(f), weapons(), watchdog(), jumps(), climb(); }
    static u64 boxed;
    if (box_open) boxed = now;
    bool dialog = now - boxed < 120;
    bool third = f && playing && !scene && !cine.kind && M32(f + 0x170) && !M32(f + 0x324) &&
                 !M32(f + 0x300); // following Connor in third person, not flying to a scripted spot
    static bool mine;
    static float reach_;
    bool was = mine;
    mine = third;
    first_person = f && playing && !scene && !cine.kind && M32(f + 0x324) && !M32(f + 0x300);
    static bool peeked;
    static float before[4];
    if (peeking && !first_person && f && connor) {
        if (!peeked) before[0] = yaw, before[1] = pitch, before[2] = shown, before[3] = dist;
        peeked = true;
        mine = false;
    } else if (peeked)
        peeked = false, was = mine, yaw = before[0], pitch = before[1], shown = before[2], dist = before[3];
    bool l = (mine || first_person || peeked) && !want_cursor && !dialog;
    if (l != looking) {
        looking = l;
        capture_mouse(l);
        look = {};
    }
    static bool fp;
    bool from_fp = fp;
    static float tilt;
    V centre = f ? rdv(f + 0x2a4) + V{0, 0, F32(f + 0x1dc)} : V{};
    if (f) smooth_point(0, &centre.x);
    if (!mine && !first_person) center_view = false;
    {
        static u32 then;
        u32 t = ticks();
        if (film_turn && then) yaw += film_turn * (t - then) / 1000;
        then = t;
    }
    {
        float k = set.mouse / 50.f;
        look.x *= k;
        look.y *= set.invert ? -k : k;
    }
    if (center_view && connor && (mine || first_person)) {
        V y = rdv(M32(connor + 0x268) + 0x98);
        static float left;
        float d = remainderf(atan2f(y.x, -y.y) - yaw, 2 * (float)M_PI), k = 1 - expf(-14 * dt);
        yaw += d * k;
        (mine ? pitch : tilt) += ((mine ? -.25f : 0) - (mine ? pitch : tilt)) * k;
        left = fabsf(d);
        if (left < .01f || look.x || look.y) center_view = false;
    }
    if (SDL_GetTicks() - steering < 150 && connor) {
        V d = steer.to - where(connor);
        yaw += remainderf(atan2f(-d.x, d.y) + steer.aside - yaw, 2 * (float)M_PI) * (1 - expf(-steer.rate * dt));
        if (mine && !pan.secs) pitch += (-.15f - pitch) * (1 - expf(-2 * dt));
    }
    if (pan.secs && f) {
        float t = SDL_min((SDL_GetTicksNS() - pan.t0) / 1e9f / pan.secs, 1.f), k = t * t * (3 - 2 * t);
        yaw = pan.y0 + (pan.y1 - pan.y0) * k;
        (fp ? tilt : pitch) = pan.p0 + (pan.p1 - pan.p0) * k;
        if (t == 1) pan.secs = 0;
    }
    if (mine) {
        if (!was) {
            if (!from_fp) yaw = F32(f + 0x26c);
            from_fp ? pitch = SDL_clamp(tilt, -1.2f, .5f) : pitch = F32(f + 0x264), shown = 1500;
        }
        if (looking)
            yaw -= look.x * .0025f, pitch = SDL_clamp(pitch - look.y * .0025f, -1.2f, .5f),
                                    dist *= powf(.9f, look.zoom);
        if (dist < 1400 && look.zoom > 0 && !view_asked) ask_view(); // closer than close: through his eyes
        dist = SDL_clamp(dist, 1400.f, 5000.f);
        look = {};
        float sz = sinf(yaw), cz = cosf(yaw), sx = sinf(pitch), cx = cosf(pitch);
        V r = {cz, sz, 0}, fw = {-sz * cx, cz * cx, sx}, u = {sz * sx, -cz * sx, cx}, pivot = centre;
        // The camera sits on one straight line from Connor, over his shoulder, so he keeps his place on the screen at
        // any distance.
        V line = fw * -1 + (r * 420 + u * 150) * (1 / 2600.f);
        float room = clear(pivot, pivot + line * dist, 0x1808) * dist;
        static float held, lift;
        if (!was) shown = room;
        held = room < shown - 20 ? .25f : held - dt;
        if (room < shown)
            shown = SDL_min(shown + (room - shown) * SDL_min(1.f, 15 * dt),
                            room + 200); // in quickly, using up the room to spare
        else if (held < 0)
            shown += (room - shown) * SDL_min(1.f, 5 * dt); // out gently, once it is really free
        float up = SDL_max(0.f, 1100 - shown) * .6f;
        lift = was ? lift + (up - lift) * SDL_min(1.f, 6 * dt) : up; // close by, look over his head
        V at = pivot + line * shown + V{0, 0, lift};
        reach_ = len(at - pivot);
        M32(f + 0x88) = 3;
        wrv(f + 0x8c, r);
        wrv(f + 0x98, fw);
        wrv(f + 0xa4, u);
        wrv(f + 0xb0, at);
        wrv(f + 0x200, at);
        F32(f + 0x264) = pitch;
        F32(f + 0x268) = 0;
        F32(f + 0x26c) = yaw; // so the game's camera carries on from here
    }
    bool was_fp = fp;
    fp = (first_person || peeked) && connor;
    view_model = 0;
    V eyes = f ? rdv(f + 0xb0) : V{};
    if (fp) { // the game's place for the eyes, but the view turns freely: the body follows in step_mover
        if (!was_fp && peeked)
            tilt = SDL_clamp(before[1] * .3f, -.15f, .15f);
        else if (!was_fp) {
            tilt = was ? pitch : 0;
            if (!was) {
                V y = rdv(M32(connor + 0x268) + 0x98);
                yaw = atan2f(y.x, -y.y);
            }
        }
        if (looking) yaw -= look.x * .0025f, tilt = SDL_clamp(tilt - look.y * .0025f, -1.4f, 1.4f);
        if (look.zoom < 0 && !view_asked) ask_view();
        look = {};
        float sz = sinf(yaw), cz = cosf(yaw), sx = sinf(tilt), cx = cosf(tilt);
        view_model = connor + 0x4c4, view_heading = yaw, view_tilt = tilt,
        view_hidden = peeked || (mode() == SHEATHED && !busy()); // empty-handed he is only a stand-in collar
        V p = rdv(f + 0x2a4) + V{0, 0, 1200};
        smooth_point(1, &p.x);
        memcpy(view_eye, &p, 12); // his eyes, whichever way his body happens to face
        wrv(f + 0x8c, {cz, sz, 0});
        wrv(f + 0x98, {-sz * cx, cz * cx, sx});
        wrv(f + 0xa4, {sz * sx, -cz * sx, cx});
        wrv(f + 0xb0, p);
    }
    Xf own;
    bool glide = f && playing && !mine && !fp;
    if (glide) {
        memcpy(&own, &M8(f + 0x88), 52);
        Xf x = smooth_camera(f + 0x88);
        memcpy(&M8(f + 0x88), &x, 52);
    }
    V cp, cr, cf, cu;
    bool cut = f && playing && cine_view(cp, cr, cf, cu);
    if (cut) {
        if (!glide) memcpy(&own, &M8(f + 0x88), 52);
        glide = true;
        M32(f + 0x88) = 3;
        wrv(f + 0x8c, cr);
        wrv(f + 0x98, cf);
        wrv(f + 0xa4, cu);
        wrv(f + 0xb0, cp);
    }
    static float lens;
    if (!lens) lens = F32(cam + 0x50); // half the angle a 4:3 picture would show: 69 degrees across there, 85 in 16:9
    if (float want = fp                 ? atanf(tanf(set.lens * (float)M_PI / 360) * .75f)
                     : cut && cine.lens ? cine.lens
                                        : lens;
        F32(cam + 0x50) != want)
        F32(cam + 0x50) = want, M32(cam + 0xac) = 1; // first person: as many degrees across in 16:9 as the player chose
    half = F32(cam + 0x50);
    f_4b8290_game(c);
    if (fp) wrv(f + 0xb0, eyes);
    if (glide) memcpy(&M8(f + 0x88), &own, 52);
    have_eye = false;
    if (f && M32(cam + 0x38)) { // where the wall check left it, from the world-to-view transform
        u32 m = M32(cam + 0x38) + 0x3c;
        V a = rdv(m), b = rdv(m + 12), d = rdv(m + 24), t = rdv(m + 36);
        eye = V{dotp(a, t), dotp(b, t), dotp(d, t)} * -1;
        right_ = {a.x, b.x, d.x};
        fwd = {a.y, b.y, d.y};
        up_ = {a.z, b.z, d.z};
        have_eye = true;
        if (mine) {
            float k = len(eye - centre) / reach_;
            if (k < .8f) shown *= k;
        }
    }
    static bool trace_view = getenv("KQ_VIEW");
    if (trace_view && connor && playing) {
        u32 i = M32(connor + 0x818);
        Xf feet = smooth_model(connor + 0x4c4);
        V p = where(connor), y = rdv(M32(connor + 0x268) + 0x98);
        logf_("VIEW %.2f pos %.1f %.1f eye %.1f %.1f %.1f look %.4f body %.4f frame %d at %.4f of %d rate %.3f ground "
              "%d ticks %d fov %.4f feet %.1f %.1f %.1f parts %d/%d\n",
              SDL_GetTicksNS() / 1e6, p.x, p.y, eye.x, eye.y, eye.z, atan2f(-fwd.x, fwd.y), atan2f(y.x, -y.y),
              M32(i + 8), F32(i + 0x14), M16(M32(i + 4) + 12), F32(i + 0x18), M32(i + 0x10), steps, F32(cam + 0x50),
              feet.p[0], feet.p[1], feet.p[2], parts_mixed / 3, parts_seen / 3);
        steps = parts_mixed = parts_seen = 0;
    }
    if (static bool watch = getenv("KQ_WATCH");
        watch && connor && playing && f) { // every change of view, weapon and animation
        static char was_[200];
        char is[200];
        snprintf(is, 200,
                 "cam_first %d connor_first %d may_switch %d forced_third %d hands_off %d busy %d mode %d wanted %d "
                 "state %x anim %s",
                 M32(f + 0x324), M32(connor + 0x1120), M32(connor + 0x1150), M32(connor + 0x1154), M32(connor + 0x1114),
                 M32(connor + 0x111c), mode(), M32(connor + 0x1108), state(connor), S(connor + 0x848));
        if (static u64 seen; now - seen > 2000) {
            seen = now;
            V p = where(connor);
            logf_("AT %.0f %.0f %.0f health %d\n", p.x, p.y, p.z, M32(connor + 0x3f0));
        }
        if (strcmp(is, was_)) logf_("WATCH %.2f %s\n", SDL_GetTicksNS() / 1e9, strcpy(was_, is));
    }
    static u64 aimed, swung;
    static u32 marked;
    if (!looking)
        dot = -1;
    else if (connor && now - aimed > 80) {
        aimed = now;
        Target t = aim(fwd);
        dot = !t.obj ? 0 : enemy(t.obj, t.mask) && !(t.mask & 0x20) ? 2 : 1;
        marked = t.obj;
        if (touch) weapon_next = after(mode());
    }
    mark_on = false;
    if (touch && dot > 0 && connor)
        for (auto &t : things())
            if (t.obj == marked) {
                V p = t.mid();
                p.z += SDL_min((t.hi.z - t.lo.z) * .3f, 1100.f);
                mark_on = project(p, mark_x, mark_y);
            }
    if (looking && attack_held && connor && mode() == HAND && dot == 2 && now - swung > 450) {
        swung = now;
        click();
    }
}
// Dynamic lighting. Sierra sent every texture again for each picture; that is only needed when a light changed. Their
// fires flicker 15 times a second, so those too far away to notice do not count.
bool lights_changed(u32 list) {
    static u32 before;
    u32 h = 2166136261u;
    if (list)
        for (u32 i = 0, n = M32(list), p = M32(list + 12); i < n; i++) {
            u32 e = M32(p + i * 4);
            if (M32(e + 0x1c) == 2)
                for (u32 o : {0x20, 0x24, 0x28, 0x2c, 0x60, 0x64, 0x80, 0x84, 0x88})
                    if (o < 0x24 || o > 0x2c || len(rdv(e + 0x80) - eye) < 15000 + F32(e + 0x60))
                        h = (h ^ M32(e + o)) * 16777619u;
        }
    if (snapping) {
        bool c = relight;
        relight = false;
        if (c) before = 0;
        return c;
    }
    bool c = h != before;
    before = h;
    return c;
}
void modern_swap() {
    if (!playing && looking) looking = false, dot = -1, capture_mouse(false);
    if (!playing) connor = chosen = 0, dirs = 0, attack_held = false;
}

// --- Connor's movement ---
// His strides surge and check, and starting to run even stumbles. Take steps of the average length: same speed, same
// animation.
static bool backing, going_on;
static float stride;              // his step in this tick
void even_step(u32 o, u32 step) { // step: a transform, his movement for this tick
    if (o != connor || scene || !(M32(step) & 2)) return;
    static float cruise[2];
    float &pace = stride;
    u32 i = step - 0x6c, q = M32(i + 4), n = M16(q + 0xc), first = M16(q + 0xa), g = M32(M32(i + 0x28) + 0x54);
    V d = rdv(step + 0x28);
    if (M32(i + 0x10)) { // a loop: walking or running
        float y = 0;
        for (u32 k = 0; k < n; k++)
            y += F32(g + (first + k ? first + k : n - 1) * 56 +
                     0x2c); // the very first is empty: the game takes the last for it
        y *= F32(i + 0x18) * F32(i + 0x1c) / 15;
        if (fabsf(y) < 10) {
            pace = 0;
            return;
        }
        cruise[backing] = y;
        d.x = 0;
        d.y = pace = y;
    } else if (going_on && cruise[backing] && M32(M32(o + 0x105c)) == 0x57fe84)
        d.x = 0, d.y = pace += (cruise[backing] - pace) * .5f; // setting off
    else {
        pace = d.y;
        return;
    }
    wrv(step + 0x28, d);
}
// S and Space: a backflip away from where you look, though S alone turns him round.
// Fingers are not exact: the order of the two keys does not matter, S beats a W held from before, and Space waits until
// he can jump.
u64 jump_asked, back_at, ahead_at;
bool back_arrow;
static u64 jumped_at;
static bool flip, flipped, meant; // meant: S was held at some moment since Space
bool flipping() { return flip; }
static bool jumping() { return connor && M32(M32(connor + 0x105c)) == 0x581764; }
static bool in_flip() { return flipped && jumping(); }
static bool want_flip() {
    return ((dirs & 4) || back_arrow || SDL_GetTicks() - back_at < 250) && (!(dirs & 1) || back_at > ahead_at);
}
static void face_view() {
    u32 m = M32(connor + 0x268);
    V y = rdv(m + 0xcc);
    float turn = remainderf(yaw - atan2f(y.x, -y.y), 2 * (float)M_PI);
    u32 bits;
    memcpy(&bits, &turn, 4);
    method(m, 0x497830, {0, bits});
    method(m, M32(M32(m) + 0x74), {});
}
static void jumps() {
    static u64 tried, asked, landed;
    u64 now = SDL_GetTicks();
    if (state(connor) == 0x40000) landed = now;
    if (jump_asked != asked) asked = jump_asked, meant = false;
    if (jump_asked && want_flip()) meant = true;
    if (jumping()) {
        if (jump_asked <= jumped_at) jump_asked = 0; // but one pressed since then is for the next jump
        if (!flipped && back_at >= jumped_at && now - jumped_at < 200 &&
            want_flip()) { // S came just after Space: he is still crouching
            flipped = true;
            face_view();
            u32 s = M32(connor + 0x105c);
            method(s, M32(M32(s) + 0x40), {M32(s + 0x24), 0});
            logf_("JUMP turned into a flip\n");
        }
    } else if (jump_asked && now - jump_asked > (now - landed < 100 ? 1500 : 600))
        jump_asked = 0; // in the air or landing he cannot yet
    else if (jump_asked && now - tried > 40)
        tried = now, press(32, true), press(32, false);
}
void f_471a80_game(Ctx *c);
void jump_start(Ctx *c) {
    flip = flipped = connor && (want_flip() || (jump_asked && meant));
    jumped_at = SDL_GetTicks();
    if (flip) face_view();
    static bool log = getenv("KQ_INPUT");
    f_471a80_game(c);
    if (log) logf_("JUMP flip %d\n", flip);
    flip = false;
}
static bool going;
static V goal;
static float near_; // test scripts
static float towards(V to, float aside, float rate) {
    steer = {to, aside, rate};
    steering = SDL_GetTicks();
    V d = to - where(connor);
    return remainderf(atan2f(-d.x, d.y) - yaw, 2 * (float)M_PI);
} // how far there is still to turn
// "fight SIDE": plays a fight as a person would: turns to the nearest enemy, closes in, strikes, goes on to the next
// one. SIDE: how far beside him the view stays.
static bool fighting;
static float fight_side;
static bool alive(const Thing &t) { return t.obj != connor && monster(t.obj) && M32(t.obj + 0x3f0) - 1 < 100000; }
static void fight() {
    static u32 foe;
    const Thing *f = nullptr;
    auto all = things();
    V me = where(connor);
    float best = 9000;
    for (auto &t : all)
        if (alive(t)) {
            float d = hypotf(t.mid().x - me.x, t.mid().y - me.y) - (t.obj == foe ? 1500 : 0);
            if (d < best) best = d, f = &t;
        }
    if (!f) {
        if (foe) logf_("FIGHT over\n");
        foe = 0;
        dirs = 0;
        attack_held = false;
        return;
    }
    if (foe != f->obj) logf_("FIGHT %s\n", name(f->obj));
    foe = f->obj;
    V at = f->mid();
    float d = hypotf(at.x - me.x, at.y - me.y), off = towards(at, fight_side, 4);
    attack_held = d < 1900;
    dirs = d > 1500 && fabsf(off) < .9f ? 1 : 0;
    if (attack_held && d < 1700) {
        static u64 hit;
        if (u64 n = SDL_GetTicks(); n - hit > 420) hit = n, chosen = 0, click();
    }
}
static void run_errand() { // straight there, and then the click again; he gives up where he can get no further
    static V before;
    static u64 checked;
    u64 now = SDL_GetTicks();
    V me = where(connor), at{};
    u32 mask = 0;
    for (auto &t : things())
        if (t.obj == errand) at = t.mid(), mask = t.mask;
    auto stop = [] {
        errand = 0;
        stick = {};
        dirs = 0;
    };
    if (!mask || box_open || now - errand_since > 9000) return stop();
    if (weapon_asked >= 0 || busy()) {
        stick = {};
        dirs = 0;
        checked = now;
        before = {};
        return;
    } // the weapon first
    V d = at - me;
    d.z = 0;
    if (len(d) < (enemy(errand, mask) ? 1500 : 2600)) {
        stop();
        float x, y;
        if (project(at + V{0, 0, 300}, x, y)) game_point(x, y), tap_soon();
        return;
    }
    if (now - checked > 500) {
        bool stuck = now - checked < 900 && len(me - before) < 200;
        before = me;
        checked = now;
        if (stuck) return stop();
    }
    float a = yaw - atan2f(-d.x, d.y);
    stick = {sinf(a), cosf(a)};
    dirs = 1;
}
void f_4974e0_game(Ctx *c);
float record_time();
void step_mover(Ctx *c) { // once per tick for everything that walks: ecx the mover, one argument, the time step
    u32 m = c->r[ECX], o = M32(m + 0x15c);
    if (o && M32(o + 0x10) == 0x80b) connor = o, steps++;
    bool on = o && o == connor && playing && !scene && !on_rope();
    if (o == connor && o) {
        if (fighting) fight();
        if (going) {
            V d = goal - where(o);
            d.z = 0;
            dirs = fabsf(towards(goal, 0, 5)) < .7f;
            if (len(d) < near_) {
                going = false;
                dirs = 0;
                logf_("ARRIVED\n");
            }
        }
        if (errand) on ? run_errand() : (void)(errand = 0);
        bool fp = on && first_person, back = on && dirs == 4 && (fp || mode() != SHEATHED),
             go = on && dirs && !back && dirs != 5 && dirs != 10;
        if (in_flip()) go = back = false;
        static bool down;
        backing = back || (!on && down);
        going_on = go || back;
        static bool boxed;
        if (boxed && !box_open) hold(!go, !back);
        boxed = box_open; // a message box swallows key releases: say it again
        if (!on_rope()) hold(go, back);
        down = back;
        if (static u64 asked; go && stick.on() && SDL_GetTicks() - asked > 300) {
            bool run = M32(m + 0x178);
            float l = hypotf(stick.x, stick.y);
            if (run ? l < .52f : l > .64f) asked = SDL_GetTicks(), press(35, true), press(35, false);
        } // a little is walking
        if (go || back ||
            (fp && !in_flip() && !M32(m + 0x174))) { // in first person the body turns at once: only the view shows
            float side = stick.on() ? stick.x : !!(dirs & 8) - !!(dirs & 2),
                  ahead = stick.on() ? stick.y : !!(dirs & 1) - !!(dirs & 4),
                  want = yaw - (go && !(fp && busy()) ? atan2f(side, ahead)
                                                      : 0); // he strikes where you look, even while sidestepping

            V y = rdv(m + 0xcc);
            float have = atan2f(y.x, -y.y), d = remainderf(want - have, 2 * (float)M_PI),
                  s = 12 * F32(M32(c->r[ESP] + 4)); // Connor faces down his y axis
            float turn = fp ? d : SDL_clamp(d, -s, s);
            u32 bits;
            memcpy(&bits, &turn, 4);
            M32(m + 0x174) = 0;
            if (fabsf(turn) > .001f) guest_call(0x497830, {0, bits});
        }
    }
    float rate = F32(m + 0x1b0);
    bool quick = on && M32(m + 0x174);
    if (quick) F32(m + 0x1b0) = rate * 3; // he turns to what was clicked first
    f_4974e0_game(c);
    if (quick) F32(m + 0x1b0) = rate;
    if (static bool script = getenv("KQ_INPUT");
        script && o &&
        o == connor) { // legs that run on the spot spoil a film: say when, and let go of the key as a person would
        static V was;
        static int n;
        V me = where(o);
        bool legs = on && going_on && M32(M32(o + 0x105c)) == 0x57fe84 && fabsf(stride) > 30;
        float moved = hypotf(me.x - was.x, me.y - was.y);
        was = me;
        n = legs && moved < .4f * fabsf(stride) ? n + 1 : 0;
        if (n >= 2)
            logf_("GRIND %.2f moved %.0f of %.0f at %.0f %.0f\n", record_time(), moved, fabsf(stride), me.x, me.y);
        if (n == 2 && going) going = false, dirs = 0;
    }
}

// --- debugging, from the KQ_INPUT script ---
bool debug_command(const char *w, const char *a) {
    if (!connor && strcmp(w, "ready")) return false;
    if (!strcmp(w, "list")) {
        if (box_open) press(13, true), press(13, false);
        V me = where(connor);
        V y = rdv(M32(connor + 0x268) + 0xcc);
        logf_("CONNOR %.0f %.0f %.0f heading %.2f yaw %.2f state %x weapon %d hp %d eye %.0f %.0f %.1f up %.2f\n", me.x,
              me.y, me.z, atan2f(y.x, -y.y), yaw, state(connor), M32(connor + 0xc6c), M32(connor + 0x3f0), eye.x, eye.y,
              eye.z, fwd.z);
        for (auto &t : things())
            if (float d = len(t.mid() - me); d < atof(a)) {
                u32 vt = M32(t.obj);
                logf_("THING %.0f hp %d %s vt %x mask %x shadow %x size %.0f %.0f %.0f at %.0f %.0f %.0f\n", d,
                      monster(t.obj) ? M32(t.obj + 0x3f0) : 0, vt ? name(t.obj) : "", vt, t.mask, M32(t.obj + 0x264),
                      t.hi.x - t.lo.x, t.hi.y - t.lo.y, t.hi.z - t.lo.z, t.mid().x, t.mid().y, t.mid().z);
            }
    } else if (!strcmp(w, "watch")) {
        char n[80];
        float sec = 1, up = 0;
        sscanf(a, "%79[^,],%f,%f", n, &sec, &up);
        for (auto &t : things())
            if (!SDL_strcasecmp(name(t.obj), n)) {
                V d = t.mid() + V{0, 0, up} - eye;
                pan = {yaw,
                       first_person ? asinf(fwd.z) : pitch,
                       yaw + remainderf(atan2f(-d.x, d.y) - yaw, 2 * (float)M_PI),
                       atan2f(d.z, hypotf(d.x, d.y)),
                       sec,
                       SDL_GetTicksNS()};
            }
    } // "watch NAME,SECONDS[,HIGHER]": turns to it, gently
    else if (!strcmp(w, "face")) {
        going = false;
        dirs = 0;
        for (auto &t : things())
            if (!SDL_strcasecmp(name(t.obj), a)) {
                V d = t.mid() - eye;
                yaw = atan2f(-d.x, d.y);
                pitch = atan2f(d.z, hypotf(d.x, d.y));
            }
    } else if (!strcmp(w, "go")) {
        float x, y, r = 300;
        if (sscanf(a, "%f,%f,%f", &x, &y, &r) >= 2)
            goal = {x, y, 0}, near_ = r, going = true;
        else
            for (auto &t : things())
                if (!SDL_strcasecmp(name(t.obj), a)) goal = t.mid(), near_ = 1500, going = true;
    } else if (!strcmp(w, "enter")) {
        u32 g = gstrdup(a), save = cur->r[ECX];
        cur->r[ECX] = M32(connor + 0x14);
        u32 o = guest_call(0x535fb0, {g});
        cur->r[ECX] = save;
        gfree(g);
        logf_("enter %s: %x\n", a, o ? M32(o) : 0);
        if (o && M32(o) == 0x57ec9c) method(o, 0x417530, {});
    } // a portal, by name
    else if (!strcmp(w, "fight")) {
        fighting = strcmp(a, "off");
        fight_side = atof(a);
        if (!fighting) dirs = 0, attack_held = false;
    } else if (!strcmp(w, "hold"))
        attack_held = atoi(a);
    else if (!strcmp(w, "health"))
        M32(connor + 0x3f0) = atoi(a);
    else if (!strcmp(w, "use"))
        use_next = true, click();
    else if (!strcmp(w, "probe")) {
        for (auto &t : things())
            if (monster(t.obj)) {
                V p = where(t.obj), me = where(connor) + V{0, 0, 900};
                logf_("PICK probe %s", name(t.obj));
                for (int m : {0x40, 0x60, 0x68, 0x42, -1})
                    for (float h : {400.f, 900.f, 1400.f}) {
                        V a = p + V{0, 0, h}, f = me + (a - me) * .3f;
                        u32 o = hit(f, a + (a - f) * .2f, m), q = hit(eye, a + (a - eye) * .2f, m);
                        logf_(" %x/%.0f:%s,%s", m, h, o ? name(o) : "-", q ? name(q) : "-");
                    }
                logf_("\n");
            }
    } else if (!strcmp(w, "why")) {
        auto all = things();
        V me = where(connor) + V{0, 0, 900};
        for (auto &t : all)
            if (!SDL_strcasecmp(name(t.obj), a)) {
                V to = t.mid() - eye;
                float d = len(to);
                u32 o = hit(me + V{0, 0, 500}, t.mid() + V{0, 0, 200}, 0x68);
                logf_("PICK why %s: from Connor %.0f, from eye %.0f, off %.3f of %.3f, seen %d, between %s kind %x\n",
                      a, len(t.mid() - me), d, acosf(SDL_clamp(dotp(to, fwd) / d, -1.f, 1.f)), atanf(500 / d) + .08f,
                      visible(t.obj, t.mid(), eye), o ? "something" : "-", o ? kind(all, o) : 0);
            }
    } else if (!strcmp(w, "turn")) {
        float y, p;
        if (sscanf(a, "%f,%f", &y, &p) == 2) yaw = y, pitch = p;
    } else if (!strcmp(w, "con")) {
        std::string t = a;
        for (char &c : t) c = c == '_' ? ' ' : c == '~' ? '_' : c;
        u32 g = gstrdup(t.c_str()), save = cur->r[ECX];
        cur->r[ECX] = M32(0x8a4568);
        guest_call(0x53a2b0, {g, 1});
        cur->r[ECX] = save;
        gfree(g);
    } // a console command, _ for spaces, ~ for _
    else if (!strcmp(w, "jam"))
        *a == 'v' ? M32(mover + 0x324) ^= 1
                  : M32(connor + 0x111c) = 1; // break it on purpose: the view, or an action that never ends
    else if (!strcmp(w, "crash"))
        M32(atoi(a)) = 1; // to try the crash report
    else if (!strcmp(w, "mark"))
        logf_("\nMARK %.2f %s\n", SDL_GetTicksNS() / 1e6, a);
    else if (!strcmp(w, "cine")) {
        auto &q = cine;
        float rel = 0;
        q = {};
        q.ease = 1;
        int n = sscanf(a, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f", q.a, q.a + 1, q.a + 2, q.a + 3, q.a + 4, q.b,
                       q.b + 1, q.b + 2, q.b + 3, q.b + 4, &q.secs, &q.lens, &q.ease, &rel);
        if (rel) q.a[2] += where(connor).z, q.b[2] += where(connor).z;
        q.kind = n >= 11;
        q.t0 = SDL_GetTicksNS();
        filming = strcmp(a, "off");
    } else if (!strcmp(w, "orbit")) {
        auto &q = cine;
        char s[80];
        q = {};
        q.ease = 1;
        int n = sscanf(a, "%79[^,],%f,%f,%f,%f,%f,%f,%f,%f,%f", s, q.a, q.a + 1, q.a + 2, q.b, q.b + 1, q.b + 2,
                       &q.secs, &q.lens, &q.aim);
        q.t0 = SDL_GetTicksNS();
        filming = true;
        if (n >= 8 && !SDL_strcasecmp(s, "Connor"))
            q.him = q.kind = 2;
        else if (n >= 8)
            for (auto &t : things())
                if (!SDL_strcasecmp(name(t.obj), s)) q.mid = t.mid(), q.kind = 2;
        if (!q.kind) logf_("orbit: no %s\n", s);
    } else if (!strcmp(w, "pan")) {
        float y, p, s;
        if (sscanf(a, "%f,%f,%f", &y, &p, &s) == 3)
            pan = {yaw, pitch, yaw + remainderf(y - yaw, 2 * (float)M_PI), p, s, SDL_GetTicksNS()};
    } else if (!strcmp(w, "stop"))
        going = false, dirs = 0;
    else if (!strcmp(w, "ready"))
        logf_("\nREADY %d playing %d scene %d box %d cursor %d mover 170:%x 324:%x 300:%x\n", playing && looking,
              playing, scene, box_open, want_cursor, mover ? M32(mover + 0x170) : 0, mover ? M32(mover + 0x324) : 0,
              mover ? M32(mover + 0x300) : 0);
    else
        return false;
    return true;
}
