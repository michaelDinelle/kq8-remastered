// USER32/GDI32: one SDL window, a message queue, hooks and input.
#include "rt.h"
#include "video.h"
#include "modern.h"
#include "menu.h"
#include "preview.h"
#include "touch.h"
#include <SDL3/SDL.h>
#include <deque>
#include <future>
#include <map>
#include <unistd.h>

void quit_game(int code);
SDL_Window *win;
static SDL_GLContext glc;
struct Class {
    u32 proc;
};
static std::map<std::string, Class> classes;
struct Win {
    u32 proc, style, ex, parent, user;
    s32 x, y, w, h;
    bool dead, paint;
};
static std::map<u32, Win> wins;
static u32 next_wnd = 0x10010, main_wnd, focus_wnd;
struct Msg {
    u32 h, m, w, l;
};
static std::deque<Msg> q;
static u32 hooks[16];
static u8 keys[256];
float cx = 320, cy = 240;             // the game's cursor, on its 640x480 screen
float cursor_x = 320, cursor_y = 240; // where it really is: beyond 0..639 at the sides of a wide window
int bar_top = 480, bar_bottom = 0;    // where the lower inventory bar begins and the upper one ends
double wide_ratio = 1;
bool wide_changed() {
    static double last;
    bool r = last != wide_ratio;
    last = wide_ratio;
    return r;
}
void update_wide() {
    int w, h;
    SDL_GetWindowSizeInPixels(win, &w, &h);
    if (h) wide_ratio = set.original ? 1 : SDL_clamp(w * 480.0 / (h * 640.0), 1.0, 2.0);
}
static void set_cursor(float x, float y) {
    float e = 320 * (wide_ratio - 1);
    cursor_x = SDL_clamp(x, -e, 639 + e);
    cursor_y = SDL_clamp(y, 0.f, 479.f);
    cx = SDL_clamp(x, 0.f, 639.f);
    cy = cx == x ? cursor_y
                 : SDL_clamp(cursor_y, (float)bar_bottom, bar_top - 1.f); // beside a bar is not on its last button
}
// The world is squeezed into the game's 640 columns and spread over the window afterwards; the cursor is not.
double pick_x(double x) {
    if ((int)x == (int)cx) x = cursor_x;
    return (x + 320 * (wide_ratio - 1)) / wide_ratio;
}
double pick_y(double y) { return (int)y == (int)cy ? cursor_y : y; }
bool is_full_screen() { return SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN; }
static u32 cursor_ms;
static int cursor_shown = 0;

static u32 send(u32 h, u32 m, u32 w, u32 l) {
    auto i = wins.find(h);
    if (i == wins.end() || i->second.dead || !i->second.proc) return 0;
    return guest_call(i->second.proc, {h, m, w, l});
}
static void destroy(u32 h) {
    auto i = wins.find(h);
    if (i == wins.end() || i->second.dead) return;
    for (auto &[k, w] : wins)
        if (w.parent == h && k != h) destroy(k);
    send(h, 2, 0, 0);
    send(h, 0x82, 0, 0);
    wins[h].dead = true;
    if (h == main_wnd) main_wnd = 0;
}
static u32 defproc(u32 h, u32 m, u32 w, u32 l) {
    if (m == 0x10) destroy(h); // WM_CLOSE
    if (m == 0x0f) wins[h].paint = false;
    return m == 0x81 || m == 0x14 || m == 0x20;
}
static u32 create(u32 ex, u32 cls, u32 title, u32 st, u32 x, u32 y, u32 w, u32 h, u32 parent, u32 menu, u32 inst,
                  u32 param) {
    std::string cn = S(cls);
    auto c = classes.find(cn);
    u32 id = next_wnd;
    next_wnd += 0x10;
    if (x == 0x80000000) x = y = 0;
    if (w == 0x80000000) w = 640, h = 480;
    wins[id] = {
        c == classes.end() ? 0 : c->second.proc, st, ex, parent, 0, (s32)x, (s32)y, (s32)w, (s32)h, false, false};
    if (!parent) main_wnd = focus_wnd = id;
    u32 cs = gmalloc(64);
    u32 v[] = {param, inst, menu, parent, h, w, y, x, st, title, cls, ex};
    memcpy(S(cs), v, sizeof v);
    if (hooks[5]) {
        M32(cs + 48) = cs;
        M32(cs + 52) = 0;
        guest_call(hooks[5], {3, id, cs + 48});
    }
    if (!send(id, 0x81, 0, cs) && wins[id].proc) logf_("WM_NCCREATE refused for %s\n", cn.c_str());
    if (send(id, 1, 0, cs) == ~0u) {
        destroy(id);
        return 0;
    }
    send(id, 5, 0, h << 16 | (w & 0xffff));
    send(id, 3, 0, y << 16 | (x & 0xffff));
    if (st & 0x10000000) wins[id].paint = true;
    if (!parent)
        for (Msg m : {Msg{id, 0x18, 1, 0}, Msg{id, 0x1c, 1, 0}, Msg{id, 6, 1, 0}, Msg{id, 7, 0, 0}})
            q.push_back(m); // a new top-level window becomes active
    return id;
}
static void activate(u32 h) {
    if (focus_wnd == h || wins[h].parent) return;
    focus_wnd = main_wnd = h;
    send(h, 0x1c, 1, 0);
    send(h, 6, 1, 0);
    send(h, 7, 0, 0);
}

int vk(int s) {
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return 'A' + s - SDL_SCANCODE_A;
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return '1' + s - SDL_SCANCODE_1;
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) return 0x70 + s - SDL_SCANCODE_F1;
    if (s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_9) return 0x61 + s - SDL_SCANCODE_KP_1;
    switch (s) {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER: return 13;
    case SDL_SCANCODE_ESCAPE: return 27;
    case SDL_SCANCODE_BACKSPACE: return 8;
    case SDL_SCANCODE_TAB: return 9;
    case SDL_SCANCODE_SPACE: return 32;
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT: return 16;
    case SDL_SCANCODE_LCTRL:
    case SDL_SCANCODE_RCTRL: return 17;
    case SDL_SCANCODE_LALT:
    case SDL_SCANCODE_RALT: return 18;
    case SDL_SCANCODE_CAPSLOCK: return 20;
    case SDL_SCANCODE_PAUSE: return 19;
    case SDL_SCANCODE_PAGEUP: return 33;
    case SDL_SCANCODE_PAGEDOWN: return 34;
    case SDL_SCANCODE_END: return 35;
    case SDL_SCANCODE_HOME: return 36;
    case SDL_SCANCODE_LEFT: return 37;
    case SDL_SCANCODE_UP: return 38;
    case SDL_SCANCODE_RIGHT: return 39;
    case SDL_SCANCODE_DOWN: return 40;
    case SDL_SCANCODE_INSERT: return 45;
    case SDL_SCANCODE_DELETE: return 46;
    case SDL_SCANCODE_KP_0: return 0x60;
    case SDL_SCANCODE_KP_PERIOD: return 0x6e;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x6a;
    case SDL_SCANCODE_KP_PLUS: return 0x6b;
    case SDL_SCANCODE_KP_MINUS: return 0x6d;
    case SDL_SCANCODE_KP_DIVIDE: return 0x6f;
    case SDL_SCANCODE_SEMICOLON: return 0xba;
    case SDL_SCANCODE_EQUALS: return 0xbb;
    case SDL_SCANCODE_COMMA: return 0xbc;
    case SDL_SCANCODE_MINUS: return 0xbd;
    case SDL_SCANCODE_PERIOD: return 0xbe;
    case SDL_SCANCODE_SLASH: return 0xbf;
    case SDL_SCANCODE_GRAVE: return 0xc0;
    case SDL_SCANCODE_LEFTBRACKET: return 0xdb;
    case SDL_SCANCODE_BACKSLASH: return 0xdc;
    case SDL_SCANCODE_RIGHTBRACKET: return 0xdd;
    case SDL_SCANCODE_APOSTROPHE: return 0xde;
    default: return 0;
    }
}
static u8 ascii(u32 k) {
    bool sh = keys[16] & 0x80, caps = keys[20] & 1;
    if (keys[17] & 0x80) return k >= 'A' && k <= 'Z' ? k - 64 : 0;
    if (k >= 'A' && k <= 'Z') return sh != caps ? k : k + 32;
    if (k >= '0' && k <= '9') return sh ? ")!@#$%^&*("[k - '0'] : k;
    if (k >= 0x60 && k <= 0x69) return '0' + k - 0x60;
    static const char *t =
        "\xba;:\xbb=+\xbc,<\xbd-_\xbe.>\xbf/?\xc0`~\xdb[{\xdc\\|\xdd]}\xde'\"\x6a**\x6b++\x6d--\x6e..\x6f//\x20  "
        "\x0d\x0d\x0d\x08\x08\x08\x09\x09\x09\x1b\x1b\x1b";
    for (const char *p = t; *p; p += 3)
        if ((u8)*p == k) return p[sh ? 2 : 1];
    return 0;
}
// Where the 4:3 picture sits inside the window, in window points.
static SDL_FRect picture() {
    int w, h;
    SDL_GetWindowSize(win, &w, &h);
    float s = SDL_min(w / 640.f, h / 480.f);
    return {(w - 640 * s) / 2, (h - 480 * s) / 2, 640 * s, 480 * s};
}
// While the world is on screen the keys do what the player chose (menu.cpp); some of that is ours, the rest the game
// knows by its own keys. In menus they stay letters, for typing save names. A key is released as whatever it was
// pressed as.
bool playing;
static int remap(int k, bool down) {
    static u8 sent[256], dir[256];
    static bool shows[256];
    if (k == 40) back_arrow = down;
    if (down && k == 40) back_at = SDL_GetTicks();
    if (down && k == 38) ahead_at = SDL_GetTicks();
    if (!down) {
        if (dir[k]) {
            dirs &= ~dir[k];
            dir[k] = 0;
            return 0;
        }
        if (shows[k]) {
            want_cursor = shows[k] = false;
            return 0;
        }
        int was = sent[k];
        sent[k] = 0;
        return was ? was : k;
    }
    int act = -1;
    if (playing)
        for (int a = 0; a < ACTS; a++)
            if (set.key[a] == k) act = a;
    if (playing && act < 0 && k == 113) act = VIEW; // F2, as in 1998
    auto game = [&](int as) { return sent[k] = as; };
    switch (act) {
    case FORWARD:
    case LEFT:
    case BACK:
    case RIGHT: { // step_mover() steers
        if (act == BACK) back_at = SDL_GetTicks();
        if (act == FORWARD) ahead_at = SDL_GetTicks();
        dirs |= dir[k] = act == FORWARD ? 1 : act == LEFT ? 2 : act == BACK ? 4 : 8;
        return 0;
    }
    case JUMP: jump_asked = SDL_GetTicks(); return 0; // jumps() in modern.cpp
    case RUN: return game(35);
    case MODIFY: return game(16);
    case MAP: return game('M');
    case BAR: return game(9);
    case USE:
        if (looking) use_next = true, click();
        return 0;
    case WEAPON:
    case DRAW: ask_weapon(act == WEAPON); return 0;
    case VIEW: ask_view(); return 0;
    case CENTER: center_view = true; return 0;
    case CURSOR: want_cursor = shows[k] = true; return 0;
    }
    if (playing && (k == 32 || k == 9 || k == 16 || k == 36 || k == 'M'))
        return 0; // the game's own key for something that is now elsewhere
    return game(k);
}
// The game calls this to take control from the player for a scripted scene, and to give it back.
bool scene;
static u64 skip_start;
void f_48c570_game(Ctx *c);
void hands_off(Ctx *c) {
    logf_("hands off %d %d from %x\n", M32(c->r[ESP] + 4), M32(c->r[ESP] + 8), M32(c->r[ESP]));
    scene = M32(c->r[ESP] + 4);
    f_48c570_game(c);
}
bool skip_frame() { // once per frame: true while skipping
    if (!skipping) return false;
    if (!scene || SDL_GetTicks() - skip_start > 10000) {
        skipping = false;
        SDL_GL_SetSwapInterval(1);
        logf_("scene skipped in %d ms\n", (int)(SDL_GetTicks() - skip_start));
        return false;
    } // a scene that waits for the player is not skippable
    skip_ahead(33);
    sound_ahead(33);
    return true;
}
static void send_key(int k, SDL_Scancode sc, bool down, bool rep) {
    bool was = keys[k] & 0x80;
    keys[k] = down ? (keys[k] & 1) ^ (was ? 0 : 1) | 0x80 : keys[k] & 1;
    bool ext = (k >= 33 && k <= 46);
    u32 l = 1 | (u32)(sc & 0xff) << 16 | (ext ? 1u << 24 : 0) | (down ? (rep ? 1u << 30 : 0) : 0xC0000000u);
    q.push_back({focus_wnd, down ? 0x100u : 0x101u, (u32)k, l});
}
bool to_game(float &x, float &y) {
    SDL_FRect r = picture();
    x = (x - r.x) * 640 / r.w;
    y = (y - r.y) * 480 / r.h;
    return x >= 0 && x < 640 && y >= 0 && y < 480;
}
void press(int k, bool down) { send_key(k, SDL_SCANCODE_UNKNOWN, down, false); }
static void push_key(int k, SDL_Scancode sc, bool down, bool rep) {
    if (k == 13 && down && !rep && scene && playing && !skipping) {
        skipping = true;
        skip_start = SDL_GetTicks();
        SDL_GL_SetSwapInterval(0);
        return;
    } // Enter skips the scene
    static bool asked;
    if (k == 27 && !down && asked) {
        asked = false;
        return;
    }
    if (k == 27 && down && !rep && playing && !scene && preview_ask()) {
        asked = true;
        return;
    } // the menu opens when the previews are taken
    static bool log = getenv("KQ_WATCH");
    if (log && down && !rep && playing)
        logf_("KEY %d %s\n", k, SDL_GetScancodeName(sc)); // only in play: names typed for saves are nobody's business
    if ((k = remap(k, down))) send_key(k, sc, down, rep);
}
void type_key(int k) {
    push_key(k, SDL_SCANCODE_UNKNOWN, true, false);
    push_key(k, SDL_SCANCODE_UNKNOWN, false, false);
}
void type_letter(char c) { // from a keyboard on the screen, which has no keys: the nearest one, and bit 27 says that
                           // the letter comes along
    u32 k = isalpha(c) ? toupper(c) : 32;
    for (u32 i = 32; i < 256; i++)
        if (ascii(i) == c) {
            k = i;
            break;
        }
    for (u32 m : {0x100, 0x101}) q.push_back({focus_wnd, m, k, 1 | 1 << 27 | (u32)c << 16 | (m & 1 ? 0xc0000000u : 0)});
}
void capture_mouse(bool on) {
    if (!getenv("KQ_INPUT") && !touch) {
        SDL_SetWindowRelativeMouseMode(win, on);
        SDL_FRect r = picture();
        if (!on) SDL_WarpMouseInWindow(win, r.x + dot_x * r.w / 640, r.y + dot_y * r.h / 480);
    }
    set_cursor(dot_x, dot_y);
}
static u32 clicked_at = ~0u; // for the menus with a new face: a pointer and clicks in Sierra's own places
void game_point(float x, float y) {
    set_cursor(x, y);
    q.push_back({focus_wnd, 0x200, 0, (u32)cy << 16 | (u32)cx});
}
void game_click(bool twice) {
    clicked_at = (u32)cy << 16 | (u32)cx;
    q.push_back({focus_wnd, twice ? 0x203u : 0x201u, 0, clicked_at});
}
void game_release() {
    if (clicked_at != ~0u) q.push_back({focus_wnd, 0x202, 0, clicked_at});
    clicked_at = ~0u;
}
void game_describe() {
    u32 at = (u32)cy << 16 | (u32)cx;
    q.push_back({focus_wnd, 0x204, 0, at});
    q.push_back({focus_wnd, 0x205, 0, at});
} // the right button
void click() {
    u32 at = (u32)cy << 16 | (u32)cx;
    q.push_back({focus_wnd, 0x201, 0, at});
    q.push_back({focus_wnd, 0x202, 0, at});
}
void full_screen(bool on) {
    if (getenv("KQ_HIDDEN"))
        logf_("full screen %d\n", on);
    else
        SDL_SetWindowFullscreen(win, on);
}
static void on_event(SDL_Event &e) {
    bool motion = e.type == SDL_EVENT_MOUSE_MOTION,
         button = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP,
         finger = (motion && e.motion.which == SDL_TOUCH_MOUSEID) || (button && e.button.which == SDL_TOUCH_MOUSEID);
    if (e.type >= SDL_EVENT_FINGER_DOWN && e.type <= SDL_EVENT_FINGER_CANCELED) {
        if (!touch) {
            touch = true;
            if (looking) SDL_SetWindowRelativeMouseMode(win, false);
        }
        touch_event(e);
        return;
    }
    if (finger && (film || (playing && !menu_open)))
        return; // SDL also reports fingers as a mouse, which is just right for the menus
    if (touch && !finger && !SDL_TextInputActive(win) &&
        (e.type == SDL_EVENT_KEY_DOWN || button || (motion && fabsf(e.motion.xrel) + fabsf(e.motion.yrel) > 3))) {
        touch = false;
        if (looking) capture_mouse(true);
    }
#ifdef __APPLE__
    const auto COMMAND = SDL_KMOD_GUI;
    const auto FULL = SDL_SCANCODE_F;
#else
    const auto COMMAND = SDL_KMOD_ALT;
    const auto FULL = SDL_SCANCODE_RETURN;
#endif
    bool command = (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) && (e.key.mod & COMMAND);
    if (!command && !film && menu_event(e)) return;
    switch (e.type) {
    case SDL_EVENT_QUIT:
        logf_("asked to quit\n");
        q.push_back({main_wnd, 0x10, 0, 0});
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        bool d = e.type == SDL_EVENT_KEY_DOWN;
        if (command) {
            if (d && e.key.scancode == FULL && !e.key.repeat) full_screen(!is_full_screen());
            break;
        }
        push_key(vk(e.key.scancode), e.key.scancode, d, e.key.repeat);
        break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
        if (looking) {
            look.x += e.motion.xrel;
            look.y += e.motion.yrel;
            break;
        }
        SDL_FRect r = picture();
        set_cursor((e.motion.x - r.x) * 640 / r.w, (e.motion.y - r.y) * 480 / r.h);
        if (!menu_open) q.push_back({focus_wnd, 0x200, 0, (u32)cy << 16 | (u32)cx});
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL: look.zoom += e.wheel.y; break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        bool d = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        if (static bool log = getenv("KQ_WATCH"); log && d)
            logf_("MOUSE %d%s\n", e.button.button, playing ? "" : " in a menu");
        if (e.button.button == 1) attack_held = d && looking;
        if (looking && e.button.button == 3) {
            if (d) use_next = true, click();
            break;
        }
        int b = e.button.button;
        u32 m = b == 1 ? 0x201 : b == 3 ? 0x204 : 0x207;
        keys[b == 1 ? 1 : b == 3 ? 2 : 4] = d ? 0x80 : 0;
        q.push_back({focus_wnd, d ? (e.button.clicks == 2 ? m + 2 : m) : m + 1, 0, (u32)cy << 16 | (u32)cx});
        break;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        logf_("another app in front\n");
        dirs = 0;
        attack_held = want_cursor = false;
        for (int k = 0; k < 256; k++)
            if (keys[k] & 0x80) {
                keys[k] &= 1;
                if (k > 4) q.push_back({focus_wnd, 0x101, (u32)k, 0xC0000001});
            }
        break;
    }
}
static void sleep_if_away();
static void pump() {
    SDL_Event e;
    static bool scripted = getenv("KQ_INPUT"), started;
    if (!started) {
        started = true;
        if (set.full) full_screen(true);
    } // once the window is up
    while (SDL_PollEvent(&e))
        if (!scripted) on_event(e);
    if (scripted) script_input();
    sleep_if_away();
}
// Test input: KQ_INPUT is a file of "ms key VK [hold_ms]", "ms click X Y [right]", "ms move X Y", "ms look DX DY MS"
// (spread over MS), "ms shot FILE", "ms quit" lines.
void script_input() {
    static FILE *f = fopen(getenv("KQ_INPUT"), "r");
    static std::deque<std::pair<u32, Msg>> later;
    static char l[512];
    static bool have;
    static u64 t0 = SDL_GetTicks();
    if (!f) return;
    u32 now = (u32)(SDL_GetTicks() - t0);
    static float ldx, ldy;
    static u32 l0, l1;
    static u32 lt;
    if (u32 e = SDL_min(now, l1); e > lt) {
        look.x += ldx * (e - lt) / (l1 - l0);
        look.y += ldy * (e - lt) / (l1 - l0);
        lt = e;
    }
    for (size_t i = 0; i < later.size();)
        if (later[i].first <= now) {
            Msg m = later[i].second;
            later.erase(later.begin() + i);
            if (m.m == 0x101)
                push_key(m.w, SDL_SCANCODE_UNKNOWN, false, false);
            else
                q.push_back(m);
        } else
            i++;
    for (;;) {
        if (!have) {
            if (!fgets(l, sizeof l, f)) {
                clearerr(f);
                return;
            }
            have = true;
        }
        u32 t;
        char w[32] = "", a[200] = "";
        float x = 0, y = 0;
        if (sscanf(l, "%u %31s %199s", &t, w, a) < 2) {
            have = false;
            continue;
        }
        if (t > now) return;
        have = false;
        if (!strcmp(w, "key")) {
            u32 k, h = 80;
            sscanf(l, "%*u %*s %u %u", &k, &h);
            push_key(k, SDL_SCANCODE_UNKNOWN, true, false);
            later.push_back({now + h, {0, 0x101, k, 0}});
        } else if (!strcmp(w, "click") || !strcmp(w, "move")) {
            char r[8] = "";
            sscanf(l, "%*u %*s %f %f %7s", &x, &y, r);
            set_cursor(x, y);
            u32 p = (u32)cy << 16 | (u32)cx, m = *r ? 0x204 : 0x201;
            q.push_back({focus_wnd, 0x200, 0, p});
            if (*w == 'c') {
                q.push_back({focus_wnd, m, 0, p});
                later.push_back({now + 80, {focus_wnd, m + 1, 0, p}});
            }
        } else if (!strcmp(w, "look")) {
            u32 d;
            sscanf(l, "%*u %*s %f %f %u", &ldx, &ldy, &d);
            l0 = lt = SDL_max(t, now);
            l1 = l0 + d;
        } else if (!strcmp(w, "ev")) { // "ev A X Y": what SDL would report: A = motion, wheel, down or up (X the
                                       // button), kdown or kup (X the scancode), quit
            SDL_Event e{};
            int id = 1;
            sscanf(l, "%*u %*s %*s %f %f %d", &x, &y, &id);
            bool k = *a == 'k', d = strstr(a, "down");
            if (*a == 't') {
                char t[2] = {l[strcspn(l, "_") + 1], 0};
                e.type = SDL_EVENT_TEXT_INPUT;
                e.text.text = t;
                on_event(e);
                continue;
            } // text _c
            if (*a ==
                'f') { // fdown, fmove or fup X Y [FINGER], in points: SDL tells it twice, as a finger and as a mouse
                int w, h;
                SDL_GetWindowSize(win, &w, &h);
                e.type = d ? SDL_EVENT_FINGER_DOWN : a[1] == 'm' ? SDL_EVENT_FINGER_MOTION : SDL_EVENT_FINGER_UP;
                e.tfinger.fingerID = id;
                e.tfinger.x = x / w;
                e.tfinger.y = y / h;
                on_event(e);
                SDL_Event m{};
                m.type = SDL_EVENT_MOUSE_MOTION;
                m.motion.which = SDL_TOUCH_MOUSEID;
                m.motion.x = x;
                m.motion.y = y;
                on_event(m);
                if (a[1] == 'm') continue;
                m = {};
                m.type = d ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                m.button.which = SDL_TOUCH_MOUSEID;
                m.button.button = m.button.clicks = 1;
                on_event(m);
                continue;
            }
            if (*a == 'm')
                e.type = SDL_EVENT_MOUSE_MOTION, e.motion.xrel = x, e.motion.yrel = y, e.motion.x = x, e.motion.y = y;
            else if (*a == 'w')
                e.type = SDL_EVENT_MOUSE_WHEEL, e.wheel.y = x;
            else if (*a == 'q')
                e.type = SDL_EVENT_QUIT;
            else if (k)
                e.type = d ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP, e.key.scancode = (SDL_Scancode)(int)x;
            else
                e.type = d ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP, e.button.button = (int)x,
                e.button.clicks = 1;
            on_event(e);
        } else if (!strcmp(w, "hud")) { // where everything for fingers is: shapes.py checks that nothing is cut off or
                                        // on top of something else
            SDL_Rect s;
            safe_area(s);
            int ww, wh;
            SDL_GetWindowSize(win, &ww, &wh);
            SDL_FRect r = picture();
            float g = r.h / 480;
            logf_("HUD %s window %d %d safe %d %d %d %d low %.0f high %.0f bar %.0f %.0f picture %.0f %.0f", a, ww, wh,
                  s.x, s.y, s.x + s.w, s.y + s.h, r.y + bar_top * g, r.y + bar_bottom * g, r.x, r.x + r.w, r.y,
                  r.y + r.h);
            for (auto &b : hud.b) logf_(" %.0f,%.0f,%.0f", b.x, b.y, b.r);
            logf_(" %.0f,%.0f,%.0f\n", hud.x, hud.y, hud.r);
        } else if (!strcmp(w, "button")) {
            auto &b = hud.b[atoi(a) % BUTTONS];
            int ww, wh;
            SDL_GetWindowSize(win, &ww, &wh);
            for (auto t : {SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_UP}) {
                SDL_Event e{};
                e.type = t;
                e.tfinger.fingerID = 9;
                e.tfinger.x = b.x / ww;
                e.tfinger.y = b.y / wh;
                on_event(e);
            }
        } else if (!strcmp(w, "controls")) {
            void list_controls();
            list_controls();
        } else if (debug_command(w, a)) {
        } else if (!strcmp(w, "rec"))
            record_take(a);
        else if (!strcmp(w, "label"))
            film_label(a);
        else if (!strcmp(w, "shot"))
            request_shot(a);
        else if (!strcmp(w, "flicker")) {
            void preview_flicker(const std::string &);
            preview_flicker(a);
        } else if (!strcmp(w, "film")) {
            char b[400];
            if (sscanf(l, "%*u %*s %399s", b) == 1) preview_film(b);
        } else if (!strcmp(w, "quit"))
            quit_game(0);
    }
}
static bool hook(const Msg &m) { // returns true when the message is swallowed
    if (m.m >= 0x100 && m.m <= 0x101 && hooks[2]) return guest_call(hooks[2], {0, m.w, m.l});
    if (m.m >= 0x200 && m.m <= 0x209 && hooks[7]) {
        u32 p = gmalloc(24);
        M32(p) = m.l & 0xffff;
        M32(p + 4) = m.l >> 16;
        M32(p + 8) = m.h;
        M32(p + 12) = 1;
        bool r = guest_call(hooks[7], {0, m.m, p});
        gfree(p);
        return r;
    }
    return false;
}
static u32 peek(u32 p, u32, u32, u32, u32 rm) {
    static u64 polled;
    u64 before = SDL_GetTicks();
    bool busy = before - polled > 400;
    gil_yield();
    pump();
    polled = SDL_GetTicks();
    if (busy && std::erase_if(q, [](const Msg &m) { return m.m == 0x100 && m.w == 27; }))
        logf_("dropped Escape pressed while loading\n"); // the menu over a half-started game: loading a save from there
                                                         // crashes
    for (;;) {
        if (q.empty())
            for (auto &[h, w] : wins)
                if (w.paint && !w.dead) {
                    w.paint = false;
                    q.push_back({h, 0x0f, 0, 0});
                    break;
                }
        if (q.empty()) { // the game polls in a tight loop until its next frame is due
            extern u32 frames;
            static u32 last;
            if (last == frames && !skipping) {
                Unlocked u;
                usleep(500);
            }
            last = frames;
            return 0;
        }
        Msg m = q.front();
        if (rm & 1) q.pop_front();
        if (m.m != 0x12 && (!wins.count(m.h) || wins[m.h].dead)) {
            if (!(rm & 1)) q.pop_front();
            continue;
        }
        if ((rm & 1) && hook(m)) continue;
        u32 v[] = {m.h, m.m, m.w, m.l, ticks(), (u32)cx, (u32)cy};
        memcpy(S(p), v, sizeof v);
        return 1;
    }
}
bool take_key() {
    pump();
    bool hit = false;
    std::erase_if(q, [&](const Msg &m) {
        bool k = m.m == 0x100 || m.m == 0x201 || m.m == 0x204;
        hit |= k || m.m == 0x10; /* asked to quit: that stays in the queue */
        return k || m.m == 0x101 || (m.m >= 0x200 && m.m <= 0x209);
    });
    return hit;
}
// An app that is swiped away must not draw, and stands still soon after; the game's clock should not notice.
static std::atomic<bool> asleep;
static std::atomic<u64> slept_at;
static bool on_sleep(void *, SDL_Event *e) {
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND)
        slept_at = ticks(), asleep = true;
    else if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND)
        asleep = false;
    return true;
}
static void sleep_if_away() {
    if (!asleep) return;
    logf_("away\n");
    while (asleep) {
        SDL_PumpEvents();
        SDL_Delay(20);
    }
    skip_ahead((u32)slept_at - ticks());
    logf_("back\n");
    if (playing && !scene && !menu_open) type_key(27); // back to a quiet menu, not into a fight
}
static std::future<void> sound_awake;
void sound_ready() { if (sound_awake.valid()) sound_awake.wait(); }
void video_wake() {
    if (getenv("KQ_HIDDEN")) SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"); // tests are never heard
    if (!SDL_Init(SDL_INIT_VIDEO)) fatal("SDL: %s", SDL_GetError());
#if defined(__APPLE__) && !TARGET_OS_IPHONE
    auto how = std::launch::async; // the system's sound service takes its time: meanwhile the window opens
#else
    auto how = std::launch::deferred; // when it is wanted
#endif
    sound_awake = std::async(how, [] { if (!SDL_Init(SDL_INIT_AUDIO)) logf_("no sound: %s\n", SDL_GetError()); });
}
void video_open() {
    if (win) return;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, PAD ? 3 : 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, PAD ? 0 : 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, PAD ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    if (PAD)
        SDL_AddEventWatch(on_sleep, nullptr),
            SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "1"); // hidden, and one swipe leaves; "2" would ask for two
    SDL_Rect r{0, 0, 1280, 720};
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &r);
    int wh = SDL_min(r.h * 85 / 100, r.w * 85 / 100 * 9 / 16), ww = wh * 16 / 9;
    if (const char *k = getenv("KQ_WINDOWED")) sscanf(k, "%dx%d", &ww, &wh); // KQ_WINDOWED=1600x900
    win = SDL_CreateWindow(
        "King's Quest: Mask of Eternity", ww, wh,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (getenv("KQ_COARSE") ? 0 : SDL_WINDOW_HIGH_PIXEL_DENSITY) |
            (PAD ? SDL_WINDOW_FULLSCREEN : 0) |
            (getenv("KQ_HIDDEN") ? SDL_WINDOW_HIDDEN : 0)); // macOS does the rest: green button, a space of its own.
                                                            // KQ_COARSE: for simulators, which draw slowly
    if (!win || !(glc = SDL_GL_CreateContext(win))) fatal("OpenGL: %s", SDL_GetError());
    if (!load_gl()) fatal("this computer's graphics driver is too old: OpenGL 4.1 is needed");
    SDL_GL_SetSwapInterval(1);
    SDL_HideCursor();
    load_settings();
    update_wide();
}
static void rect(u32 p, s32 a, s32 b, s32 c, s32 d) {
    M32(p) = a;
    M32(p + 4) = b;
    M32(p + 8) = c;
    M32(p + 12) = d;
}

void init_user() {
    video_open();
    STD(
        "RegisterClassA", (u32 p)->u32 {
            classes[S(M32(p + 36))] = {M32(p + 4)};
            return 0xC001;
        });
    STD(
        "CreateWindowExA", (u32 ex, u32 c, u32 t, u32 st, u32 x, u32 y, u32 w, u32 h, u32 p, u32 m, u32 i, u32 l)->u32 {
            return create(ex, c, t, st, x, y, w, h, p, m, i, l);
        });
    STD(
        "CreateMDIWindowA", (u32 c, u32 t, u32 st, u32 x, u32 y, u32 w, u32 h, u32 p, u32 i, u32 l)->u32 {
            u32 m = gmalloc(36);
            u32 v[] = {c, t, i, x, y, w, h, st, l};
            memcpy(S(m), v, 36);
            return create(0x40, c, t, st | 0x50000000, x, y, w, h, p, 0, i, m);
        });
    STD(
        "DestroyWindow", (u32 h)->u32 {
            destroy(h);
            return 1;
        });
    STD("DefWindowProcA", (u32 h, u32 m, u32 w, u32 l)->u32 { return defproc(h, m, w, l); });
    STD("DefMDIChildProcA", (u32 h, u32 m, u32 w, u32 l)->u32 { return defproc(h, m, w, l); });
    STD(
        "CallWindowProcA",
        (u32 f, u32 h, u32 m, u32 w, u32 l)->u32 { return f ? guest_call(f, {h, m, w, l}) : defproc(h, m, w, l); });
    STD("SendMessageA", (u32 h, u32 m, u32 w, u32 l)->u32 { return send(h, m, w, l); });
    STD("PeekMessageA", (u32 p, u32 h, u32 a, u32 b, u32 r)->u32 { return peek(p, h, a, b, r); });
    STD("DispatchMessageA", (u32 p)->u32 { return send(M32(p), M32(p + 4), M32(p + 8), M32(p + 12)); });
    STD(
        "TranslateMessage", (u32 p)->u32 {
            if (M32(p + 4) == 0x100)
                if (u8 c = M32(p + 12) >> 27 & 1 ? M32(p + 12) >> 16 : ascii(M32(p + 8)))
                    q.push_front({M32(p), 0x102, c, M32(p + 12)});
            return 1;
        });
    STD("TranslateAcceleratorA", (u32, u32, u32)->u32 { return 0; });
    STD("IsDialogMessageA", (u32, u32)->u32 { return 0; });
    STD("PostQuitMessage", (u32 c) { q.push_back({0, 0x12, c, 0}); });
    STD(
        "MsgWaitForMultipleObjects", (u32, u32, u32, u32 ms, u32)->u32 {
            Unlocked u;
            SDL_Delay(ms > 5 ? 5 : ms);
            return 0;
        });
    STD(
        "SetWindowsHookExA", (u32 k, u32 f, u32, u32)->u32 {
            if (k < 16) hooks[k] = f;
            return 0x500 + k;
        });
    STD(
        "UnhookWindowsHookEx", (u32 h)->u32 {
            if (h - 0x500 < 16) hooks[h - 0x500] = 0;
            return 1;
        });
    STD("CallNextHookEx", (u32, u32, u32, u32)->u32 { return 0; });
    STD(
        "ShowWindow", (u32 h, u32 c)->u32 {
            if (wins.count(h) && c) {
                wins[h].style |= 0x10000000;
                wins[h].paint = true;
                send(h, 0x18, 1, 0);
                activate(h);
            }
            return 0;
        });
    STD(
        "UpdateWindow", (u32 h)->u32 {
            if (wins.count(h) && wins[h].paint) {
                wins[h].paint = false;
                send(h, 0x0f, 0, 0);
            }
            return 1;
        });
    STD(
        "InvalidateRect", (u32 h, u32, u32)->u32 {
            if (wins.count(h)) wins[h].paint = true;
            return 1;
        });
    STD(
        "ValidateRect", (u32 h, u32)->u32 {
            if (wins.count(h)) wins[h].paint = false;
            return 1;
        });
    STD(
        "GetWindowLongA", (u32 h, u32 i)->u32 {
            Win &w = wins[h];
            return i == ~3u ? w.proc : i == ~15u ? w.style : i == ~19u ? w.ex : i == ~20u ? w.user : 0;
        });
    STD(
        "SetWindowLongA", (u32 h, u32 i, u32 v)->u32 {
            Win &w = wins[h];
            u32 &r = i == ~3u ? w.proc : i == ~15u ? w.style : i == ~19u ? w.ex : w.user;
            u32 o = r;
            r = v;
            return o;
        });
    STD(
        "GetWindowRect", (u32 h, u32 p)->u32 {
            Win &w = wins[h];
            rect(p, w.x, w.y, w.x + w.w, w.y + w.h);
            return 1;
        });
    STD(
        "GetClientRect", (u32 h, u32 p)->u32 {
            Win &w = wins[h];
            rect(p, 0, 0, w.w, w.h);
            return 1;
        });
    STD(
        "ScreenToClient", (u32 h, u32 p)->u32 {
            Win &w = wins[h];
            M32(p) -= w.x;
            M32(p + 4) -= w.y;
            return 1;
        });
    STD(
        "SetWindowPos", (u32 h, u32, u32 x, u32 y, u32 w, u32 t, u32 f)->u32 {
            Win &o = wins[h];
            bool sz = !(f & 1) && (o.w != (s32)w || o.h != (s32)t);
            if (!(f & 2)) o.x = x, o.y = y;
            if (!(f & 1)) o.w = w, o.h = t;
            if (sz) send(h, 5, 0, t << 16 | (w & 0xffff));
            return 1;
        });
    STD(
        "MoveWindow", (u32 h, u32 x, u32 y, u32 w, u32 t, u32)->u32 {
            Win &o = wins[h];
            bool sz = o.w != (s32)w || o.h != (s32)t;
            o.x = x;
            o.y = y;
            o.w = w;
            o.h = t;
            if (sz) send(h, 5, 0, t << 16 | (w & 0xffff));
            return 1;
        });
    STD("AdjustWindowRect", (u32, u32, u32)->u32 { return 1; });
    STD("AdjustWindowRectEx", (u32, u32, u32, u32)->u32 { return 1; });
    STD(
        "SetRect", (u32 p, u32 a, u32 b, u32 c, u32 d)->u32 {
            rect(p, a, b, c, d);
            return 1;
        });
    STD(
        "PtInRect", (u32 p, u32 x, u32 y)->u32 {
            return (s32)x >= (s32)M32(p) && (s32)x < (s32)M32(p + 8) && (s32)y >= (s32)M32(p + 4) &&
                   (s32)y < (s32)M32(p + 12);
        });
    STD("GetParent", (u32 h)->u32 { return wins[h].parent; });
    STD("GetMenu", (u32)->u32 { return 0; });
    STD("GetSubMenu", (u32, u32)->u32 { return 0; });
    STD("GetFocus", ()->u32 { return focus_wnd; });
    STD("GetActiveWindow", ()->u32 { return main_wnd; });
    STD("GetForegroundWindow", ()->u32 { return main_wnd; });
    STD(
        "SetFocus", (u32 h)->u32 {
            u32 o = focus_wnd;
            focus_wnd = h;
            if (o != h) send(h, 7, o, 0);
            return o;
        });
    STD(
        "SetForegroundWindow", (u32 h)->u32 {
            activate(h);
            return 1;
        });
    STD(
        "GetWindowThreadProcessId", (u32, u32 p)->u32 {
            if (p) M32(p) = 77;
            return 1;
        });
    STD("GetSystemMetrics", (u32 i)->u32 { return i == 0 ? 640 : i == 1 ? 480 : 0; });
    STD(
        "GetCursorPos", (u32 p)->u32 {
            M32(p) = (u32)cx;
            M32(p + 4) = (u32)cy;
            return 1;
        });
    STD(
        "SetCursorPos", (u32 x, u32 y)->u32 {
            if ((u32)cx != x || (u32)cy != y) {
                set_cursor((s32)x, (s32)y);
                SDL_FRect r = picture();
                if (!getenv("KQ_INPUT"))
                    SDL_WarpMouseInWindow(win, r.x + (x + .5f) * r.w / 640, r.y + (y + .5f) * r.h / 480);
            }
            return 1;
        });
    STD("ShowCursor", (u32 s)->u32 { return s ? ++cursor_shown : --cursor_shown; });
    STD("ClipCursor", (u32)->u32 { return 1; });
    STD("LoadCursorA", (u32, u32)->u32 { return 1; });
    STD(
        "GetKeyboardState", (u32 p)->u32 {
            memcpy(S(p), keys, 256);
            return 1;
        });
    STD(
        "ToAscii", (u32 k, u32 l, u32, u32 o, u32)->u32 {
            u8 c = l >> 27 & 1 ? l >> 16 : ascii(k);
            M16(o) = c;
            return c ? 1 : 0;
        });
    STD("IsCharAlphaNumericA", (u32 c)->u32 { return isalnum(c & 0xff) != 0; });
    STD("MessageBeep", (u32)->u32 { return 1; });
    STD(
        "MessageBoxA", (u32, u32 t, u32 c, u32 f)->u32 {
            logf_("[message box] %s: %s\n", c ? S(c) : "", t ? S(t) : "");
            if (!getenv("KQ_INPUT")) {
                SDL_SetWindowFullscreen(win, false);
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, c ? S(c) : "King's Quest", t ? S(t) : "", win);
            }
            return (f & 7) == 4 ? 6 : 1;
        });
    // GDI is only used for the start-up splash and debug text; the game draws through Glide
    static u32 dib = 0;
    STD("GetDC", (u32)->u32 { return 0x900; });
    STD("ReleaseDC", (u32, u32)->u32 { return 1; });
    STD("CreateCompatibleDC", (u32)->u32 { return 0x901; });
    STD("DeleteDC", (u32)->u32 { return 1; });
    STD(
        "GetDeviceCaps", (u32, u32 i)->u32 {
            return i == 8 ? 640 : i == 10 ? 480 : i == 12 ? 16 : i == 14 ? 1 : i == 104 ? 256 : i == 38 ? 0x7e99 : 0;
        });
    STD(
        "CreateDIBSection", (u32, u32 bi, u32, u32 pp, u32, u32)->u32 {
            u32 w = M32(bi + 4), h = abs((s32)M32(bi + 8)), b = M16(bi + 14);
            dib = gmalloc(((w * b + 31) / 32 * 4) * h);
            if (pp) M32(pp) = dib;
            return dib;
        });
    STD("SelectObject", (u32, u32)->u32 { return 0x902; });
    STD("DeleteObject", (u32)->u32 { return 1; });
    STD("GetStockObject", (u32)->u32 { return 0x903; });
    STD("SetMapMode", (u32, u32)->u32 { return 1; });
    STD("CreatePalette", (u32)->u32 { return 0x904; });
    STD("SelectPalette", (u32, u32, u32)->u32 { return 0x905; });
    STD("RealizePalette", (u32)->u32 { return 0; });
    STD("AnimatePalette", (u32, u32, u32, u32)->u32 { return 1; });
    STD("SetDIBColorTable", (u32, u32, u32 n, u32)->u32 { return n; });
    STD(
        "GetDIBColorTable", (u32, u32, u32 n, u32 p)->u32 {
            memset(S(p), 0, n * 4);
            return n;
        });
    STD(
        "GetSystemPaletteEntries", (u32, u32, u32 n, u32 p)->u32 {
            if (p) memset(S(p), 0, n * 4);
            return n;
        });
    STD("BitBlt", (u32, u32, u32, u32, u32, u32, u32, u32, u32)->u32 { return 1; });
    STD("StretchBlt", (u32, u32, u32, u32, u32, u32, u32, u32, u32, u32, u32)->u32 { return 1; });
    STD("SetBkMode", (u32, u32)->u32 { return 1; });
    STD("SetTextColor", (u32, u32)->u32 { return 0; });
    STD(
        "TextOutA", (u32, u32, u32, u32 s, u32 n)->u32 {
            if (trace) logf_("TextOut %.*s\n", n, S(s));
            return 1;
        });
    STD("DrawTextA", (u32, u32, u32, u32, u32)->u32 { return 16; });
    STD("TabbedTextOutA", (u32, u32, u32, u32, u32, u32, u32, u32)->u32 { return 16 << 16; });
    STD("CreateFontA", (u32, u32, u32, u32, u32, u32, u32, u32, u32, u32, u32, u32, u32, u32)->u32 { return 0x906; });
    STD(
        "GetTextMetricsA", (u32, u32 p)->u32 {
            memset(S(p), 0, 56);
            M32(p) = 16;
            M32(p + 4) = 12;
            M32(p + 20) = 8;
            M32(p + 24) = 16;
            return 1;
        });
}
