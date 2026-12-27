#include "touch.h"
#include "menu.h"
#include "modern.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <algorithm>
#include <deque>
#include <vector>

extern SDL_Window *win;
extern int bar_top, bar_bottom;
bool touch = PAD;
Stick stick;
Hud hud;
static float unit = 1;                                            // how large things are on this screen
enum { LOOK = -1, STICK = -2, POINT = -3, DRAG = -4, IDLE = -5 }; // what a finger does; from 0: the button it is on
struct Finger {
    SDL_FingerID id;
    int role;
    float x0, y0, x, y;
    u64 since;
    bool moved;
};
static std::vector<Finger> fingers;
struct Later {
    u64 at;
    int what;
    float x, y;
};
static std::deque<Later> later;
static u64 skip_until, boxed; // boxed: since when a message box is there

// The game only believes a click where its pointer has already been: point, press and let go, one after the other.
static void tap(float x, float y) {
    u64 t = SDL_GetTicks();
    game_point(x, y);
    later.push_back({t + 40, 1, x, y});
    later.push_back({t + 100, 2, x, y});
}
void tap_soon() {
    u64 t = SDL_GetTicks();
    later.push_back({t + 40, 1, -1});
    later.push_back({t + 100, 2, -1});
}
void safe_area(SDL_Rect &s) { // what no notch, round corner or home bar covers; KQ_SAFE=left,top,right,bottom pretends
                              // there are some
    int w, h, l = 0, t = 0, r = 0, b = 0;
    SDL_GetWindowSize(win, &w, &h);
    static const char *k = getenv("KQ_SAFE");
    if (k && sscanf(k, "%d,%d,%d,%d", &l, &t, &r, &b) == 4)
        s = {l, t, w - l - r, h - t - b};
    else
        SDL_GetWindowSafeArea(win, &s);
}
static void size(float &w, float &h) {
    int a, b;
    SDL_GetWindowSize(win, &a, &b);
    w = a;
    h = b;
}
static void act(bool down) {
    attack_held = down;
    if (down) game_point(dot_x, dot_y), click();
}

static void push_stick(const Finger &f) {
    float x = f.x - hud.x, y = hud.y - f.y, l = hypotf(x, y);
    u8 was = dirs;
    if (l > hud.r) x *= hud.r / l, y *= hud.r / l; // a thumb beyond the ring means all the way
    hud.knob_x = hud.x + x;
    hud.knob_y = hud.y - y;
    x /= hud.r;
    y /= hud.r;
    l = hypotf(x, y);
    if (l < .18f) x = y = 0;
    stick = {x, y};
    errand = 0;
    dirs = (y > .38f * l ? 1 : 0) | (x < -.38f * l ? 2 : 0) | (y < -.38f * l ? 4 : 0) | (x > .38f * l ? 8 : 0);
    if (!stick.on()) dirs = 0;
    if (dirs & ~was & 4) back_at = SDL_GetTicks();
    if (dirs & ~was & 1) ahead_at = SDL_GetTicks();
}
static void let_go(const Finger &f) {
    if (f.role == STICK) stick = {}, dirs = 0, hud.held = false;
    if (f.role == B_ACT) act(false);
    if (f.role >= 0) hud.b[f.role].down = false;
}
void touch_event(const SDL_Event &e) {
    float w, h;
    size(w, h);
    float x = e.tfinger.x * w, y = e.tfinger.y * h, gx = x, gy = y;
    bool inside = to_game(gx, gy);
    if (inside) gy = SDL_clamp(gy, 3.f, 476.f); /* a pointer at the very edge moves the bars */
    u64 now = SDL_GetTicks();
    auto i = std::find_if(fingers.begin(), fingers.end(), [&](const Finger &f) { return f.id == e.tfinger.fingerID; });
    auto on_skip = [&] {
        auto &s = hud.skip;
        return hud.can_skip && x > s.x - 20 && x < s.x + s.w + 20 && y > s.y - 20 && y < s.y + s.h + 20;
    };
    if (film) {
        if (e.type == SDL_EVENT_FINGER_DOWN) on_skip() ? type_key(13) : (void)(skip_until = now + 3500);
        return;
    }
    if (e.type == SDL_EVENT_FINGER_DOWN) {
        if (!playing || menu_open || i != fingers.end()) return;
        int role = LOOK;
        auto taken = [&](int r) {
            return std::any_of(fingers.begin(), fingers.end(), [&](const Finger &f) { return f.role == r; });
        };
        if (scene) {
            role = IDLE;
            if (on_skip())
                type_key(13);
            else
                skip_until = now + 3500;
        } else if (box_open || (inside && (gy >= bar_top || gy < bar_bottom || (gx < 325 && map_open()))))
            role = box_open && now - boxed < 350 ? IDLE : POINT,
            role == POINT ? game_point(gx, gy) : (void)0; // nobody has read a box that has just appeared
        else {
            float best = 1.25f;
            for (int b = 0; b < BUTTONS; b++)
                if (float d = hypotf(x - hud.b[b].x, y - hud.b[b].y) / hud.b[b].r; d < best && !taken(b))
                    best = d, role = b;
            if (float near_ = 1.7f * hud.r; role == LOOK && x < hud.x + near_ && y > hud.y - near_ && !taken(STICK))
                role = STICK, hud.held = true; // the whole corner around it: thumbs are not exact
        }
        if (role >= 0) hud.b[role].down = true, errand = 0;
        switch (role) {
        case B_ACT: act(true); break;
        case B_JUMP: jump_asked = now; break;
        case B_WEAPON: ask_weapon(true); break;
        case B_VIEW: ask_view(); break;
        case B_BAG: game_point(320, bar_bottom > 0 ? 240 : 0); break;
        } // the upper bar comes down to a pointer at the very top
        fingers.push_back({e.tfinger.fingerID, role, x, y, x, y, now, false});
        if (role == STICK) push_stick(fingers.back());
        return;
    }
    if (i == fingers.end()) return;
    Finger &f = *i;
    float dx = x - f.x, dy = y - f.y;
    if (e.type == SDL_EVENT_FINGER_MOTION) {
        Finger *two = nullptr;
        if (f.role == LOOK)
            for (auto &o : fingers)
                if (&o != &f && o.role == LOOK) two = &o;
        if (two) {
            if (float a = hypotf(f.x - two->x, f.y - two->y), b = hypotf(x - two->x, y - two->y); a > 20 && b > 20)
                look.zoom += logf(a / b) / logf(.9f);
            f.moved = two->moved = true;
        } // a pinch
        else if (f.role == LOOK || f.role == B_ACT) {
            float k = 2.1f * sqrtf(834 / SDL_min(h, 834.f));
            if (!f.moved && f.role == LOOK && hypotf(x - f.x0, y - f.y0) < 6) return;
            look.x += dx * k;
            look.y += dy * k;
        }
        f.x = x;
        f.y = y;
        f.moved |= hypotf(x - f.x0, y - f.y0) > 10;
        if (f.role == STICK) push_stick(f);
        if (f.role == POINT && f.moved && !box_open && !map_open()) {
            float ax = f.x0, ay = f.y0;
            to_game(ax, ay);
            f.role = DRAG;
            tap(ax, ay);
        } // take it out of the bag
        if (f.role == DRAG && later.empty()) game_point(gx, gy - 24 * unit);
        return;
    }
    if (e.type == SDL_EVENT_FINGER_UP) { // a short touch is a click on whatever is there
        bool quick = !f.moved && now - f.since < 350;
        if (quick && f.role == LOOK) tap(gx, gy);
        if (f.role == POINT && (!f.moved || (box_open && hypotf(x - f.x0, y - f.y0) < 40)) && f.since) {
            if (box_open) box_snap(gx, gy);
            tap(gx, gy);
        }
        if (f.role == DRAG && holding) tap(gx, gy - 24 * unit);
        if (f.role == B_MENU && hypotf(x - hud.b[B_MENU].x, y - hud.b[B_MENU].y) < hud.b[B_MENU].r * 1.5f) type_key(27);
    }
    let_go(f);
    fingers.erase(i);
}
void touch_frame() {
    u64 now = SDL_GetTicks();
    while (later.size() && later[0].at <= now) {
        Later l = later[0];
        later.pop_front();
        if (l.x >= 0) game_point(l.x, l.y);
        l.what == 1 ? game_click(false) : game_release();
    }
    if ((!playing || menu_open || !touch || film) && fingers.size()) {
        for (auto &f : fingers) let_go(f);
        fingers.clear();
    }
    for (auto &f : fingers) {
        if (f.role == POINT && !f.moved && f.since && now - f.since > 450 && !box_open) f.since = 0, game_describe();
        if (scene && f.role != IDLE && f.role != POINT && f.role != DRAG) let_go(f), f.role = IDLE;
    } // resting on a thing asks about it
    if (!box_open) boxed = now;
    static bool filmed;
    if (film && !filmed) skip_until = now + 5000;
    filmed = film; /* a film shows it by itself */
    if (!scene && !film) skip_until = 0;
    hud.can_skip = (scene || film) && now < skip_until;
    float w, h;
    size(w, h);
    SDL_Rect s{0, 0, (int)w, (int)h};
    safe_area(s);
    float u = unit = SDL_clamp(SDL_min(w, h) / 834, .74f, 1.2f), R = SDL_min(s.x + s.w + 0.f, w - 12 * u),
          L = SDL_max(s.x + 0.f, 12 * u), B = SDL_min(s.y + s.h + 0.f, h - 12 * u), T = SDL_max(s.y + 0.f, 12 * u);
    float g = SDL_min(w / 640, h / 480), low = h / 2 + (416 - 240) * g, high = h / 2 + (bar_bottom - 240) * g;
    bool beside = w / 2 + 320 * g < R - 250 * u || h / 2 + 240 * g < B - 220 * u;
    if (!beside) B = SDL_min(B, low - 14 * u); /* always above the lower bar, there or not: thumbs remember places */
    if (bar_bottom > 0 && !beside)
        T = SDL_max(T, high + 10 * u); // the bars stay free; held upright, there is room below the picture
    auto put = [&](int b, float x, float y, float r) {
        hud.b[b].x = x;
        hud.b[b].y = y;
        hud.b[b].r = r * u;
    };
    put(B_ACT, R - 66 * u, B - 62 * u, 52);
    put(B_JUMP, R - 174 * u, B - 44 * u, 39);
    put(B_WEAPON, R - 56 * u, B - 172 * u, 33);
    put(B_VIEW, R - 146 * u, B - 140 * u, 31);
    put(B_MENU, R - 34 * u, T + 32 * u, 28);
    put(B_BAG, R - 104 * u, T + 32 * u, 28);
    hud.r = 72 * u;
    hud.x = L + 116 * u;
    hud.y = B - 96 * u;
    hud.skip = {R - 150 * u, SDL_min(s.y + s.h + 0.f, h - 12 * u) - 70 * u, 130 * u, 52 * u};
}
