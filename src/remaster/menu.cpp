// The menus in widescreen, drawn with Sierra's own lettering, stone and mask. Sierra's pages stay open underneath and
// do the work. Options is a page of ours that covers theirs and takes the input. The main menu, loading, saving and the
// credits are only a new face: what they show is read from Sierra's controls for every picture, keys go straight to
// them, and a click here becomes a click there.
#include "menu.h"
#include "pack.h"
#include "modern.h"
#include "preview.h"
#include "touch.h"
#include <SDL3/SDL.h>
#include "gl.h"
#include <algorithm>
#include <functional>
#include <math.h>
#include <string>
#include <vector>
#include <dirent.h>
#include <map>
#include <sys/stat.h>
#include <time.h>
#ifdef __APPLE__
#define FULL_KEYS "Command and F"
#else
#define FULL_KEYS "Alt and Enter"
#endif

Settings set;
bool menu_open;
extern SDL_Window *win;

// --- settings.txt, next to the game's own Options.cs ---
static const char *act_names[ACTS] = {"forward", "back", "left", "right",  "jump",   "run", "use", "modify",
                                      "weapon",  "draw", "view", "center", "cursor", "map", "bar"};
static struct {
    const char *name;
    int *v, lo, hi;
} numbers[] = {{"mouse_speed", &set.mouse, 1, 100},          {"invert_look", &set.invert, 0, 1},
               {"picture_height", &set.height, 0, 2160},     {"original_1998", &set.original, 0, 1},
               {"first_person_degrees", &set.lens, 80, 120}, {"full_screen", &set.full, 0, 1}};
void load_settings() {
    FILE *f = fopen((game_dir + "/settings.txt").c_str(), "r");
    if (!f) return;
    char n[64];
    int v;
    while (fscanf(f, "%63s %d", n, &v) == 2) {
        for (auto &x : numbers)
            if (!strcmp(n, x.name)) *x.v = SDL_clamp(v, x.lo, x.hi);
        for (int a = 0; a < ACTS; a++)
            if (!strncmp(n, "key_", 4) && !strcmp(n + 4, act_names[a]) && v > 0 && v < 256) set.key[a] = v;
    }
    fclose(f);
}
static void save_settings() {
    std::string file = game_dir + "/settings.txt", part = file + ".new";
    FILE *f = fopen(part.c_str(), "w");
    if (!f) {
        logf_("cannot save settings.txt\n");
        return;
    }
    for (auto &x : numbers) fprintf(f, "%s %d\n", x.name, *x.v);
    for (int a = 0; a < ACTS; a++) fprintf(f, "key_%s %d\n", act_names[a], set.key[a]);
    if (fclose(f) || rename(part.c_str(), file.c_str())) logf_("cannot save settings.txt\n");
}

// --- the game's side ---
static u32 page;     // Sierra's options page, while it is open
static bool credits; // opened from here: come back here
u32 after_credits() {
    bool c = credits;
    credits = false;
    return c ? 2 : 0;
}
static u32 method(u32 obj, u32 fn, std::initializer_list<u32> a) {
    u32 save = cur->r[ECX];
    cur->r[ECX] = obj;
    u32 r = guest_call(fn, a);
    cur->r[ECX] = save;
    return r;
}
static void command(const std::string &s) {
    u32 g = gstrdup(s.c_str());
    method(M32(0x8a4568), 0x53a2b0, {g, 1});
    gfree(g);
}
static void click_sound(bool chosen) { command(chosen ? "KQSound::play intrface.wav" : "KQSound::play click.aud"); }
static int volume(int bit) { return lroundf(F32(0x8a4acc + bit * 16) * 100); }
static void set_volume(u32 mask, int v) {
    float f = v / 100.f;
    u32 bits;
    memcpy(&bits, &f, 4);
    method(mask, 0x544ae0, {bits});
}
static u32 gamma() { // the light of the whole picture, as the game finds it when it saves
    u32 o = method(M32(M32(0x5b64c8) + 0x30), 0x535fa0, {0x10848});
    if (o) o = guest_call(0x576154, {o, 0, 0x5ad938, 0x5adcc0, 0});
    return o ? method(o + 0x110, 0x4bcd40, {}) : 0;
}
static int brightness() {
    u32 p = gamma();
    return p ? lroundf((F32(p + 0x2c) - F32(0x588500)) * F32(0x588504)) : 50;
}
static void set_brightness(int v) {
    M32(0x61f144) = v;
    if (u32 p = gamma()) F32(p + 0x2c) = v / F32(0x588504) + F32(0x588500), method(p, M32(M32(p) + 4), {});
}
static bool captions() {
    u32 g = gstrdup("Options::Captions");
    bool r = method(M32(0x8a4568), 0x53c610, {g, 0});
    gfree(g);
    return r;
}

// --- pages ---
struct Item {
    enum Kind { HEAD, INFO, CHOICE, SLIDER, KEY, BUTTON } kind;
    const char *name;
    std::string help;
    std::function<int()> get;
    std::function<void(int)> put;
    std::vector<const char *> options;
    int lo = 0, hi = 100, step = 5, look = -1;
}; // look: what its preview shows
struct Rect {
    float x, y, w, h;
    bool has(float a, float b) const { return a >= x && a < x + w && b >= y && b < y + h; }
};
struct Page {
    const char *name, *about;
    std::vector<Item> items;
    std::vector<Rect> at;
};
static std::vector<Page> pages;
static int tab, sel[8], asking = -1;
static u64 noted;
static std::string note; // asking: the action whose new key we wait for
enum { ROWS, TABS, HOME };
static int focus;
static Page by_finger,
    by_key; // where the arrows are: in the rows, or above them on the page names or on the way back to the main menu
static Item toggle(const char *n, const char *h, std::function<int()> g, std::function<void(int)> p) {
    return {Item::CHOICE, n, h, g, p, {"Off", "On"}};
}
static Item shadow(const char *n, const char *h, u32 bit) {
    return toggle(
        n, h, [bit] { return !!(M32(0x5b8c0c) & bit); },
        [bit](int v) { command("setShadowMask " + std::to_string(v ? M32(0x5b8c0c) | bit : M32(0x5b8c0c) & ~bit)); });
}
static Item loudness(const char *n, const char *h, u32 mask, int bit,
                     bool sample) { // under a tenth the game's scale is all but silent: that is off
    return {Item::SLIDER, n, h, [bit] { return volume(bit); },
            [mask, bit, sample](int v) {
                if (v && v < 10) v = v < volume(bit) ? 0 : 10;
                set_volume(mask, v);
            }};
}
static void reset_controls() {
    Settings n;
    memcpy(set.key, n.key, sizeof set.key);
    set.mouse = n.mouse;
    set.invert = n.invert;
    note = "Back to the usual controls";
    noted = SDL_GetTicks();
    click_sound(true);
    save_settings();
}
static Item action(const char *n, const char *h, Act a) {
    return {Item::KEY, n, h, [a] { return set.key[a]; },
            [a](int k) {
                for (u8 &o : set.key)
                    if (o == k) o = set.key[a];
                set.key[a] = k;
            }};
}
static const int heights[] = {0, 480, 720, 1080, 1440, 2160};
static void build() {
    pages = {
        {"Graphics",
         "The picture, light and shadow, and the camera.",
         {
             {Item::HEAD, "Display"},
             {Item::CHOICE,
              "Display Mode",
              "Play in a window or on the whole screen. The game starts the way you choose here. " FULL_KEYS
              " switch at any time.",
              [] { return (int)is_full_screen(); },
              [](int v) {
                  set.full = v;
                  full_screen(v);
              },
              {"Window", "Full Screen"}},
             {Item::CHOICE,
              "Resolution",
              "How finely the world is drawn. Automatic is as sharp as your screen can show.",
              [] { return (int)(std::find(heights, heights + 5, set.height) - heights); },
              [](int v) { set.height = heights[v]; },
              {"Automatic", "854 x 480", "1280 x 720", "1920 x 1080", "2560 x 1440", "3840 x 2160"}},
             {Item::CHOICE,
              "Graphics Mode",
              "Modern is widescreen, sharp and smooth. Original shows the game as it looked in 1998: square picture, "
              "640 x 480 and 15 steps a second.",
              [] { return set.original; },
              [](int v) { set.original = v; },
              {"Modern", "Original 1998"}},
             {Item::HEAD, "Light and Shadow"},
             {Item::SLIDER, "Brightness", "Lightens the whole picture, this page too.", [] { return brightness(); },
              set_brightness},
             toggle(
                 "Dynamic Lighting", "Fires, candles and lanterns flicker and light up what is near them.",
                 [] { return M32(0x5ae0d0) != 0; },
                 [](int v) { command(v ? "useDynamicLighting 1" : "useDynamicLighting 0"); }),
             shadow("Connor Shadows", "Connor casts a shadow.", 1),
             shadow("Monster Shadows", "Monsters cast shadows.", 2),
             shadow("Character Shadows", "The people you meet cast shadows.", 4),
             shadow("Object Shadows", "Barrels, signs and other things cast shadows.", 8),
             {Item::HEAD, "Camera"},
             {Item::SLIDER,
              "First Person View",
              "How wide you see through Connor's eyes, in degrees. Wider shows more, but everything looks further "
              "away.",
              [] { return set.lens; },
              [](int v) { set.lens = v; },
              {},
              80,
              120,
              1},
         }},
        {"Sound",
         "Music, noises, voices and subtitles.",
         {
             {Item::HEAD, "Volume"},
             loudness("Music", "How loud the music plays.", 0x30, 4, false),
             loudness("Sound Effects", "Footsteps, swords, doors and everything else that makes a noise.", 7, 0, true),
             loudness("Speech", "How loud people speak.", 8, 3, false),
             {Item::HEAD, "Words on Screen"},
             toggle(
                 "Subtitles", "Shows what people say as text.", [] { return (int)captions(); },
                 [](int v) { command(v ? "set Options::Captions true" : "set Options::Captions false"); }),
         }},
        {"Controls",
         "The mouse, and which key does what.",
         {
             {Item::HEAD, "Mouse"},
             {Item::SLIDER,
              "Mouse Speed",
              "How far the view turns when you move the mouse.",
              [] { return set.mouse; },
              [](int v) { set.mouse = SDL_max(v, 1); },
              {},
              1,
              100,
              5},
             toggle(
                 "Invert Look", "Moving the mouse up looks down, as in a plane.", [] { return set.invert; },
                 [](int v) { set.invert = v; }),
             {Item::HEAD, "Keys"},
             action("Forward", "Run away from the camera.", FORWARD),
             action("Back", "Run towards the camera. Together with Jump: a backflip.", BACK),
             action("Left", "Run to the left. In first person: step to the side.", LEFT),
             action("Right", "Run to the right. In first person: step to the side.", RIGHT),
             action("Jump", "Jump. Together with Back: a backflip.", JUMP),
             action("Walk or Run", "Switches between walking and running.", RUN),
             action("Use", "Use, open, talk or pick up, even with a weapon out. The right mouse button does the same.",
                    USE),
             action("Modify Action", "Sierra's own key for changing what a click does.", MODIFY),
             action("Next Weapon", "Hand weapon, bow, put away, in turn.", WEAPON),
             action("Draw or Put Away", "Draws the weapon you used last, or puts it away.", DRAW),
             action("First Person", "Switches between Connor's eyes and the view from behind. F2 does the same.", VIEW),
             action("Center Camera", "Brings the view back behind Connor.", CENTER),
             action("Show Cursor", "Hold it to use the pointer, for example on the inventory.", CURSOR),
             action("Open or Close Map", "Shows the map, once you have found it.", MAP),
             action("Open or Close Bar", "Shows or hides the bar at the bottom.", BAR),
             {Item::BUTTON,
              "Usual Controls",
              "Puts the mouse and every key back to the usual controls.",
              {},
              [](int) { reset_controls(); },
              {"Reset"}},
         }},
        {"Game",
         "Tips for new players, and the credits.",
         {
             {Item::HEAD, "Help"},
             toggle(
                 "Help Getting Started", "Shows short tips the first time you meet something new.",
                 [] { return !M32(0x61e838); }, [](int v) { M32(0x61e838) = !v; }),
             {Item::HEAD, "About"},
             {Item::BUTTON,
              "Credits",
              "The people who made King's Quest: Mask of Eternity in 1998.",
              {},
              [](int) {
                  credits = true;
                  method(8, 0x54df70, {});
              },
              {"View"}},
         }}};
    static const std::pair<const char *, Subject> looks[] = {
        {"Resolution", P_HEIGHT},           {"Graphics Mode", P_MODE},    {"Brightness", P_BRIGHT},
        {"Dynamic Lighting", P_LIGHT},      {"Connor Shadows", P_CONNOR}, {"Monster Shadows", P_MONSTER},
        {"Character Shadows", P_CHARACTER}, {"Object Shadows", P_OBJECT}, {"First Person View", P_LENS}};
    for (auto &i : pages[0].items)
        for (auto &[n, l] : looks)
            if (!strcmp(i.name, n)) i.look = l;
    auto info = [](const char *n, const char *how) { return Item{Item::INFO, n, "", {}, {}, {how}}; };
    by_finger = {"Controls",
                 "What your fingers can do.",
                 {
                     {Item::HEAD, "Looking Around"},
                     {Item::SLIDER,
                      "Look Speed",
                      "How far the view turns when you drag.",
                      [] { return set.mouse; },
                      [](int v) { set.mouse = SDL_max(v, 1); },
                      {},
                      1,
                      100,
                      5},
                     toggle(
                         "Invert Look", "Dragging up looks down, as in a plane.", [] { return set.invert; },
                         [](int v) { set.invert = v; }),
                     {Item::HEAD, "With Your Fingers"},
                     info("Move", "The stick: a little to walk, further to run"),
                     info("Look", "Drag anywhere else"),
                     info("Zoom", "Pinch. All the way in is first person"),
                     info("Use, talk, pick up", "Tap it, and Connor walks there"),
                     info("Fight", "Tap a monster, or hold the big button"),
                     info("Backflip", "Pull the stick back and tap jump"),
                     info("Use a thing from the bag", "Tap it, then tap where. Or drag it there"),
                     info("Ask about it", "Keep your finger on it"),
                 }};
    pages.push_back(by_finger);
    if (PAD) pages[0].items.erase(pages[0].items.begin() + 1); // no windows there
    for (auto &p : pages) {                                    // where every row is, on a page of 1920 x 1080
        float y = 186;
        int keys = 0, n = 0;
        bool dense = false;
        for (auto &i : p.items) keys += i.kind == Item::KEY;
        if (keys) y = 166;
        float top = 0;
        for (auto &i : p.items) {
            if (i.kind == Item::HEAD) {
                y += 10;
                p.at.push_back({120, y, 1060, 30});
                y += 42;
            } else if (i.kind == Item::KEY || (keys && i.kind == Item::BUTTON)) {
                if (!n) top = y;
                int half = (keys + 1) / 2, c = n / half;
                p.at.push_back({c ? 660.f : 100.f, top + n % half * 62 - 12, c ? 540.f : 546.f, 60});
                n++;
            } else {
                p.at.push_back({100, y - 12, 1100, 60});
                y += 60;
            }
        }
        sel[&p - &pages[0]] = 1;
    }
    by_finger = pages.back();
    pages.pop_back();
    by_key = pages[2];
}
static std::string key_name(int k) {
    if ((k >= 'A' && k <= 'Z') || (k >= '0' && k <= '9')) return std::string(1, (char)k);
    if (k >= 0x70 && k <= 0x7b) return "F" + std::to_string(k - 0x6f);
    if (k >= 0x60 && k <= 0x69) return "Pad " + std::to_string(k - 0x60);
    static const std::pair<int, const char *> t[] = {
        {8, "Backspace"},  {9, "Tab"},      {16, "Shift"},   {17, "Ctrl"},      {18, "Option"},  {19, "Pause"},
        {20, "Caps Lock"}, {32, "Space"},   {33, "Page Up"}, {34, "Page Down"}, {35, "End"},     {36, "Home"},
        {37, "Left"},      {38, "Up"},      {39, "Right"},   {40, "Down"},      {45, "Insert"},  {46, "Delete"},
        {0x6a, "Pad *"},   {0x6b, "Pad +"}, {0x6d, "Pad -"}, {0x6e, "Pad ."},   {0x6f, "Pad /"}, {0xba, ";"},
        {0xbb, "="},       {0xbc, ","},     {0xbd, "-"},     {0xbe, "."},       {0xbf, "/"},     {0xc0, "`"},
        {0xdb, "["},       {0xdc, "\\"},    {0xdd, "]"},     {0xde, "'"}};
    for (auto &[c, n] : t)
        if (c == k) return n;
    return "Key " + std::to_string(k);
}

// --- pictures: everything is packed into one texture ---
struct Img {
    int x, y, w, h;
};
struct Col {
    float r, g, b, a;
};
static const int AW = 2048, AH = 2048;
static std::vector<u32> atlas;
static int ax, ay, arow;
static u32 palette[256];
static Img pack(const std::vector<u32> &p, int w, int h) {
    if (ax + w + 4 > AW) ax = 0, ay += arow + 4, arow = 0;
    if (ay + h + 4 > AH) {
        logf_("options: too many pictures\n");
        return {};
    }
    Img i{ax + 2, ay + 2, w, h};
    ax += w + 4;
    arow = SDL_max(arow, h);
    for (int y = 0; y < h; y++) memcpy(&atlas[(i.y + y) * AW + i.x], &p[y * w], w * 4);
    return i;
}
static std::vector<u8> file(const char *n) {
    std::vector<u8> b;
    if (FILE *f = open_packed(real_path(game_dir + "/GAME/8Gui/" + n).c_str())) {
        fseek(f, 0, SEEK_END);
        b.resize(ftell(f));
        rewind(f);
        b.resize(fread(b.data(), 1, b.size(), f));
        fclose(f);
    }
    return b;
}
static u32 at32(const std::vector<u8> &b, size_t o) {
    u32 v = 0;
    if (o + 4 <= b.size()) memcpy(&v, &b[o], 4);
    return v;
}
static std::vector<Img> pictures(const std::vector<u8> &b, int clear,
                                 bool art = false) { // every picture in a file; clear: the colour that is see-through
    std::vector<Img> r;
    for (size_t o = 0; o + 48 < b.size();) {
        if (memcmp(&b[o], "PBMP", 4)) {
            o++;
            continue;
        }
        u32 w = at32(b, o + 20), h = at32(b, o + 24), s = (w + 3) & ~3u;
        size_t d = o + 28;
        while (d + 8 < b.size() && memcmp(&b[d], "data", 4)) d++;
        d += 8;
        if (!w || !h || w > 800 || h > 600 || d + (size_t)s * h > b.size()) break;
        std::vector<u32> p(w * h);
        for (u32 y = 0; y < h; y++)
            for (u32 x = 0; x < w; x++)
                if (int c = b[d + y * s + x]; c != clear && !(art && y > 440 && x < 150))
                    p[y * w + x] = palette[c]; // the corner: Sierra's emblem would lie under the hints
        r.push_back(pack(p, w, h));
        o = d + s * h;
    }
    return r;
}
struct Font {
    std::vector<Img> g;
    s16 map[224];
    const Img *of(char c) const {
        int i = (u8)c < 32 ? -1 : map[(u8)c - 32];
        return i < 0 || i >= (int)g.size() ? nullptr : &g[i];
    }
};
static Font small_, mid, big;
static Img stone, emblem, mask, knob, pointer, white;
static std::vector<Img> fly, round_;
static bool ready, broken;
static bool load() {
    if (ready || broken) return ready;
    atlas.assign(AW * AH, 0);
    auto p = file("Menus.ppl");
    if (p.size() > 28 + 1024)
        for (int i = 0; i < 256; i++) palette[i] = (at32(p, 28 + i * 4) & 0xffffff) | 0xff000000;
    white = pack(std::vector<u32>(64, ~0u), 8, 8);
    white.x += 4;
    white.y += 4;
    white.w = white.h = 0;
    for (auto [f, n] : {std::pair{&small_, "20.pft"}, {&mid, "27.pft"}, {&big, "45.pft"}}) {
        auto b = file(n);
        if (b.size() < 0x7c + 448) {
            broken = true;
            break;
        }
        memcpy(f->map, &b[0x7c], 448);
        f->g = pictures(b, 0);
        broken |= f->g.empty();
    }
    auto one = [](const char *n, int clear, size_t i, bool art = false) {
        auto v = pictures(file(n), clear, art);
        if (i < v.size()) return v[i];
        logf_("options: no picture in %s\n", n);
        broken = true;
        return Img{};
    };
    if (auto b = file("buttons.rgba"); b.size() > 8)
        for (u32 n = at32(b, 0), i = 0; i < at32(b, 4) && b.size() >= 8 + (i + 1) * n * n * 4; i++) {
            std::vector<u32> p(n * n);
            memcpy(p.data(), &b[8 + i * n * n * 4], n * n * 4);
            round_.push_back(pack(p, n, n));
        }
    emblem = one("Main18.pbm", 0xd1, 0);
    emblem = {emblem.x, emblem.y + 441, 116, 39};
    stone = one("gm_win2.pbm", -1, 0);
    knob = one("slider.pba", 0xb7, 1);
    pointer = one("Cursgui.pba", 0, 0);
    mask = one("Main18.pbm", -1, 0, true);
    fly = pictures(file("mskicng.pba"), 0);
    broken |= fly.empty();
    if (broken) logf_("options: Sierra's page is shown instead\n");
    build();
    return ready = !broken;
}

// --- drawing: places are on a page of 1920 x 1080 in the middle of the window ---
struct Corner {
    float x, y, u, v;
    Col c;
    float hw, hh, r, line;
};
static std::vector<Corner> vb;
static struct Extra {
    size_t from;
    GLuint tex;
    bool lighter;
} extra[8];
static int extras;
static float S_, ox, oy, fade = 1;
static float now_, dt_;
static void quad(Rect a, float u0, float v0, float u1, float v1, Col c, Col c2, float hw = 0, float hh = 0, float r = 0,
                 float line = 0) { // c on the left, c2 on the right
    c.a *= fade;
    c2.a *= fade;
    float x0 = ox + a.x * S_, y0 = oy + a.y * S_, x1 = x0 + a.w * S_, y1 = y0 + a.h * S_;
    Corner p[4] = {{x0, y0, u0, v0, c, hw, hh, r, line},
                   {x1, y0, u1, v0, c2, hw, hh, r, line},
                   {x0, y1, u0, v1, c, hw, hh, r, line},
                   {x1, y1, u1, v1, c2, hw, hh, r, line}};
    for (int i : {0, 1, 2, 2, 1, 3}) vb.push_back(p[i]);
}
static void image(const Img &i, Rect a, Col c = {1, 1, 1, 1}) { quad(a, i.x, i.y, i.x + i.w, i.y + i.h, c, c); }
static void fill(Rect a, Col c, Col c2) { quad(a, white.x, white.y, white.x, white.y, c, c2); }
static void fill(Rect a, Col c) { fill(a, c, c); }
static void box(Rect a, float r, Col c, float line = 0) {
    float hw = a.w * S_ / 2, hh = a.h * S_ / 2, m = 1;
    Rect b{a.x - m / S_, a.y - m / S_, a.w + 2 * m / S_, a.h + 2 * m / S_};
    quad(b, -hw - m, -hh - m, hw + m, hh + m, c, c, hw, hh, r * S_, line * S_);
} // round corners; line: only its edge
static float width(const Font &f, const std::string &s, float k) {
    float w = 0;
    for (char c : s)
        if (auto *g = f.of(c)) w += g->w * k;
    return w;
}
static float text(const Font &f, const std::string &s, float x, float y, float k, float bright = 1, float place = 0,
                  float alpha = 1) { // place: 0 left, .5 middle, 1 right
    float w = width(f, s, k);
    x -= w * place;
    for (char c : s)
        if (auto *g = f.of(c)) {
            image(*g, {x, y, g->w * k, g->h * k}, {bright, bright, bright, alpha});
            x += g->w * k;
        }
    return w;
}
static void tiles(Rect a, Img s, float k, float dark) {
    for (float y = 0; y < a.h - .01f; y += s.h * k)
        for (float x = 0; x < a.w - .01f; x += s.w * k) {
            float w = SDL_min(s.w * k, a.w - x), h = SDL_min(s.h * k, a.h - y);
            quad({a.x + x, a.y + y, w, h}, s.x, s.y, s.x + w / k, s.y + h / k, {dark, dark, dark, 1},
                 {dark, dark, dark, 1});
        }
}
static void slab(Rect a, float k, float dark) { // the game's stone panel, at any size
    const int e = 14;
    float b = e * k;
    const Img &s = stone;
    auto part = [&](int x, int y, int w, int h) { return Img{s.x + x, s.y + y, w, h}; };
    int R = s.w - e, B = s.h - e;
    float x1 = a.x + a.w - b, y1 = a.y + a.h - b;
    tiles({a.x + b, a.y + b, a.w - 2 * b, a.h - 2 * b}, part(24, 24, s.w - 48, s.h - 48), k, dark);
    tiles({a.x + b, a.y, a.w - 2 * b, b}, part(e, 0, s.w - 2 * e, e), k, dark);
    tiles({a.x + b, y1, a.w - 2 * b, b}, part(e, B, s.w - 2 * e, e), k, dark);
    tiles({a.x, a.y + b, b, a.h - 2 * b}, part(0, e, e, s.h - 2 * e), k, dark);
    tiles({x1, a.y + b, b, a.h - 2 * b}, part(R, e, e, s.h - 2 * e), k, dark);
    tiles({a.x, a.y, b, b}, part(0, 0, e, e), k, dark);
    tiles({x1, a.y, b, b}, part(R, 0, e, e), k, dark);
    tiles({a.x, y1, b, b}, part(0, B, e, e), k, dark);
    tiles({x1, y1, b, b}, part(R, B, e, e), k, dark);
}
static const Col gold{.84f, .635f, .28f, 1}, bronze{.33f, .267f, .157f, 1};
static void outside(GLuint tex, Rect a, float u0, float v0, float u1, float v1, float bright = 1, bool lighter = false,
                    float alpha = 1, float alpha2 = -1) { // lighter: only where it is brighter than what is there
    if (extras == 8) return;
    extra[extras++] = {vb.size(), tex, lighter};
    quad(a, u0, v0, u1, v1, {bright, bright, bright, alpha}, {bright, bright, bright, alpha2 < 0 ? alpha : alpha2}, -1,
         lighter ? .04f : 0); // the game's black is a very dark grey
}
static float ease(float &v, float to, float speed = 16) {
    v += (to - v) * (1 - expf(-speed * dt_));
    if (fabsf(v - to) < .05f) v = to;
    return v;
}

static u64 appeared;
static float mx = 960, my = 540;
static bool pointing;
static u64 let_go;
static int hover = -1, dragging = -1, hot_hint = -1;
static std::vector<std::pair<Rect, int>> hints;
static Rect tab_at[8]; // hints: what each does as a key
static Rect track(const Rect &r) { return {r.x + r.w - 394, r.y + 26, 270, 8}; }
static float value_x(const Rect &r) { return r.x + r.w - 184; }
static std::vector<std::string> wrap(const std::string &s, float k, float w) {
    std::vector<std::string> r(1);
    for (size_t i = 0; i < s.size();) {
        size_t e = s.find(' ', i);
        if (e == s.npos) e = s.size();
        std::string word = s.substr(i, e - i), next = r.back().empty() ? word : r.back() + " " + word;
        if (!r.back().empty() && width(small_, next, k) > w)
            r.push_back(word);
        else
            r.back() = next;
        i = e + 1;
    }
    return r;
}

static Rect home_at;
static float header(const char *to, bool on) { // the way back comes first on every page
    bool over = on || (pointing && !touch && home_at.has(mx, my));
    float b = over ? 1 : .6f;
    text(small_, "<", 118, 76, 1.8f, b);
    float x = 154;
    x += text(mid, to, x, 70, 1.25f, b);
    home_at = {92, 56, x - 64, 80};
    fill({x + 36, 66, 2, 52}, bronze);
    return x + 74;
}

// --- Sierra's pages with a new face ---
void game_point(float x, float y);
void game_click(bool twice);
void game_release(); // user.cpp
static u32 screen;   // the one that is open
enum { MAIN = 0x5887dc, LOADING_ = 0x588c04, SAVING = 0x58836c, CREDITS = 0x588b1c };
static u32 field(u32 o) { return M32(screen + o); }
static Rect place(u32 w) {
    u32 c = M32(w + 0x14);
    float a = (s32)M32(c + 0x38), b = (s32)M32(c + 0x3c);
    return {a, b, (s32)M32(c + 0x40) - a, (s32)M32(c + 0x44) - b};
}
static bool shown(u32 w) { return place(w).y < 480; } // what is not needed waits below the screen
static bool enabled(u32 w) { return M32(w + 0x24); }
static const char *words(u32 w) {
    u32 t = M32(w + 0x2c);
    return t ? S(t) : "";
} // of a line of text
static const char *label(u32 w) {
    u32 t = M32(M32(w + 0x14) + 0x50);
    return t ? S(t) : "";
} // of a button
struct Spot {
    Rect at;
    u32 control;
    int row;
};
static std::vector<Spot> spots;
static bool question, aside, up_there, played, settled;
static u64 opened;
static u32 hot;
static int hot_row;
enum { WAY_BACK = 1 }; // what can be clicked now, and what the pointer is on

static void dim(float k) { fill({-2000, -2000, 6000, 6000}, {0, 0, 0, k}); }
static void glow(Rect a, float k) {
    fill(a, {gold.r, gold.g, gold.b, .26f * k}, {gold.r, gold.g, gold.b, 0});
    fill({a.x, a.y + a.h - 2, a.w, 2}, {gold.r, gold.g, gold.b, k}, {gold.r, gold.g, gold.b, 0});
}
static std::vector<u32> in_order(std::initializer_list<u32> v) {
    std::vector<u32> r;
    for (u32 w : v)
        if (shown(w)) r.push_back(w);
    std::stable_sort(r.begin(), r.end(), [](u32 a, u32 b) {
        Rect p = place(a), q = place(b);
        return p.x + p.y < q.x + q.y;
    });
    return r;
} // the chosen one is a button of its own, which Sierra puts in the place of another
static void button(Rect a, u32 w, bool chosen, float k = 1.5f) {
    bool on = enabled(w);
    if (on) spots.push_back({a, w, -1});
    bool over = on && hot == w;
    tiles(a, {stone.x + 24, stone.y + 24, stone.w - 48, stone.h - 48}, 1.5f, chosen ? .95f : over ? .8f : .55f);
    box(a, 0, chosen || over ? gold : Col{.43f, .345f, .19f, 1}, 2);
    text(small_, label(w), a.x + a.w / 2, a.y + a.h / 2 - 11 * k, k, !on ? .4f : chosen || over ? 1 : .8f, .5f);
}
static void popup(std::initializer_list<u32> lines, std::initializer_list<u32> buttons,
                  u32 chosen) { // Sierra's warnings and questions
    std::vector<std::string> l;
    for (u32 w : lines)
        if (shown(w))
            for (auto &x : wrap(words(w), 1.7f, 820)) l.push_back(x);
    auto v = in_order(buttons);
    int n = v.size();
    if (!n) settled = true;
    if (!n || (!settled && SDL_GetTicks() - opened < 500)) return;
    question = true; // on opening a page Sierra first lays out every question it has, and puts them away a moment later
    static u32 was;
    static u64 since;
    if (was != screen || SDL_GetTicks() - since > 200) was = screen, appeared = SDL_GetTicks();
    since = SDL_GetTicks();
    float keep = fade;
    fade *= SDL_clamp((SDL_GetTicks() - appeared) / 130.f, 0.f, 1.f);
    spots.clear();
    dim(.62f);
    float h = 190 + 48 * l.size(), y = 540 - h / 2;
    slab({460, y, 1000, h}, 1.8f, .8f);
    y += 46;
    for (auto &x : l) text(small_, x, 960, y, 1.7f, 1, .5f), y += 48;
    y += 22;
    float x = 960 - (n * 250 - 30) / 2;
    for (u32 b : v) button({x, y, 220, 62}, b, b == chosen, 1.6f), x += 250;
    fade = keep;
}
static void draw_main() {
    u32 list = field(0x84);
    float y = 372;
    int cur = field(0xb0);
    static const char *better[] = {"New Game", "Load Game", "Save Game"};
    static float at;
    static u64 seen;
    bool jump = SDL_GetTicks() - seen > 200;
    seen = SDL_GetTicks();
    text(big, "KING'S QUEST", 340, 96, 2.05f, 1, .5f);
    fill({120, 190, 440, 5}, gold);
    text(big, "MASK of ETERNITY", 340, 196, 2.05f, 1, .5f);
    std::vector<int> v;
    for (int i = 0; i < 7; i++)
        if (enabled(M32(list + i * 4)) && !(PAD && i == 5)) v.push_back(i);
    if (v.size() < 7) y += 40; // Save and Back to Game only show while there is a game; an iPad app is left, not quit
    u32 b[] = {field(0x9c), field(0xa0), field(0xa4), field(0xa8), field(0xac)};
    static int last;
    bool back = jump && !played && last != cur && enabled(M32(list + last * 4));
    played = false;
    if (!back && std::find(v.begin(), v.end(), cur) != v.end())
        last = cur;
    else if (in_order({b[0], b[1], b[2], b[3], b[4]}).empty() && enabled(M32(list + last * 4)))
        method(screen, 0x55e920,
               {M32(M32(M32(list + last * 4) + 0x14) + 0x28),
                1}); // after a question Sierra leaves nothing chosen, and after another page always the first
    for (int i : v)
        if (i == cur) {
            float to = y + 84 * (std::find(v.begin(), v.end(), i) - v.begin());
            if (jump) at = to;
            ease(at, to, 24);
            glow({160, at - 10, 620, 68}, 1);
            image(fly[(int)(now_ * 9) % fly.size()], {84, at - 8, 64, 64});
        }
    for (int i : v) {
        u32 w = M32(list + i * 4);
        text(mid, i < 3 ? better[i] : words(w), 186, y, 1.5f, i == cur ? 1 : hot == w ? .95f : .72f);
        spots.push_back({{84, y - 12, 700, 82}, w, i});
        y += 84;
    }
    image(emblem, {116, 972, 116 * 1.7f, 39 * 1.7f});
    popup({M32(list + 28), M32(list + 32), M32(list + 36)}, {b[0], b[1], b[2], b[3], b[4]}, shown(b[1]) ? b[1] : b[3]);
}
struct Saved {
    std::string world;
    time_t when;
};
static std::map<std::string, Saved> saved; // by name
static void read_saves() {                 // the name and the world stand at the beginning of each file
    static u64 last;
    static u32 page_;
    if (page_ == screen && SDL_GetTicks() - last < 1000) return;
    page_ = screen;
    last = SDL_GetTicks();
    saved.clear();
    static const std::pair<const char *, u32> worlds[] = {
        {"daventry", 38}, {"deadcity", 39}, {"swamp", 40},   {"gnome", 41},   {"barren", 42},  {"iceworld", 44},
        {"temple1", 45},  {"temple2", 46},  {"temple3", 47}, {"temple4", 48}, {"castled", 52}, {"snowexit", 53}};
    std::string dir = game_dir + "/save/";
    if (DIR *d = opendir(dir.c_str())) {
        while (dirent *e = readdir(d))
            if (FILE *f = fopen((dir + e->d_name).c_str(), "rb")) {
                std::vector<u8> b(600);
                b.resize(fread(b.data(), 1, b.size(), f));
                struct stat t{};
                fstat(fileno(f), &t);
                fclose(f);
                if (b.size() < 64 || memcmp(b.data(), "PVOL", 4)) continue;
                std::string part[2];
                size_t o = 8;
                for (auto &x : part) {
                    u32 n = at32(b, o + 4) & 0xffffff;
                    if (o + 8 + n > b.size() || memcmp(&b[o], "VBLK", 4)) break;
                    x.assign((char *)&b[o + 8], strnlen((char *)&b[o + 8], n));
                    o += 8 + n;
                    while (o + 4 < b.size() && memcmp(&b[o], "VBLK", 4)) o++;
                }
                std::string w = part[1].substr(0, part[1].find('.'));
                for (char &c : w) c = tolower(c);
                u32 id = 0;
                for (auto &[n, i] : worlds)
                    if (w == n) id = i;
                w = id ? S(method(id, 0x54eb70, {})) : "";
                for (char &c : w)
                    if (c == '\n' || c == '\r') c = ' ';
                saved[part[0]] = {w, t.st_mtime};
            }
        closedir(d);
    }
}
static std::string when(time_t t, bool full) {
    char s[64];
    time_t n = time(nullptr);
    tm a = *localtime(&t), b = *localtime(&n);
    const char *f = a.tm_year == b.tm_year && a.tm_yday == b.tm_yday ? "Today, %H:%M"
                    : a.tm_year == b.tm_year && !full                ? "%e %B, %H:%M"
                                                                     : "%e %B %Y, %H:%M";
    strftime(s, 64, f, &a);
    return s + (*s == ' ');
}
static void draw_files(bool save) { // loading and saving are twins, with their fields 4 bytes apart
    u32 d = save ? 4 : 0;
    read_saves();
    if (up_there) {
        Rect p{home_at.x + 8, 60, home_at.w - 8, 60};
        tiles(p, {stone.x + 24, stone.y + 24, stone.w - 48, stone.h - 48}, 1.5f, .72f);
        box(p, 0, gold, 2);
        image(fly[(int)(now_ * 9) % fly.size()], {34, 61, 58, 58});
    }
    text(mid, save ? "Save Game" : "Load Game", header("Main Menu", up_there), 62, 1.65f);
    spots.push_back({home_at, WAY_BACK, -1});
    bool aside = ::aside || up_there;
    fill({120, 149, 1680, 2}, bronze);
    float y = 190;
    std::string typed = words(field(0x84));
    if (static u64 named; save && touch && typed.size() < 2 && !SDL_TextInputActive(win) &&
                          SDL_GetTicks() - opened > 400 && named != opened) {
        named = opened;
        for (int i = 1; i < 99; i++)
            if (std::string n = "connor " + std::to_string(i); !saved.count(n)) {
                for (char c : n) type_letter(c);
                break;
            }
    } // fingers need no keyboard for the first one; Sierra writes all names small
    if (save) {
        text(small_, "Name", 120, y + 9, 1.6f, .7f);
        box({230, y - 2, 950, 60}, 4, {.07f, .064f, .076f, 1});
        box({230, y - 2, 950, 60}, 4, gold, 2);
        bool bar = typed.size() && typed.back() == '|';
        if (bar) typed.pop_back();
        float w = text(small_, typed, 250, y + 11, 1.6f);
        if (fmod(now_, 1.) < .55) fill({254 + w, y + 10, 3, 36}, gold);
        y += 88;
    }
    int top = field(0xfc + d), count = field(0x100 + d), row = field(0x104 + d), rows = save ? 10 : 10;
    float step = save ? 68 : 74;
    static float at;
    static u64 seen;
    bool jump = SDL_GetTicks() - seen > 200;
    seen = SDL_GetTicks();
    int used = 0;
    for (int i = 0; i < rows; i++) used += *words(field(0x88 + i * 4)) != 0;
    if (used) {
        float to = y + row * step;
        if (jump) at = to;
        ease(at, to, 26);
        Rect p{100, at, 1080, step - 6};
        tiles(p, {stone.x + 24, stone.y + 24, stone.w - 48, stone.h - 48}, 1.5f, aside ? .5f : .72f);
        box(p, 0, aside ? bronze : gold, 2);
        if (!aside) image(fly[(int)(now_ * 9) % fly.size()], {34, at + step / 2 - 32, 58, 58});
    } else
        text(mid, "No saved games yet", 640, 460, 1.2f, .6f, .5f);
    for (int i = 0; i < rows; i++) {
        u32 w = field(0x88 + i * 4);
        std::string n = words(w);
        if (n.empty()) continue;
        Rect p{100, y + i * step, 1080, step - 6};
        spots.push_back({p, w, i});
        float b = i == row ? 1 : hot == w ? .95f : .78f;
        float ty = p.y + p.h / 2 - 17;
        while (width(small_, n, 1.6f) > 640) n.pop_back();
        text(small_, n, 134, ty, 1.6f, b);
        if (auto f = saved.find(words(w)); f != saved.end())
            text(small_, when(f->second.when, false), 1156, ty + 3, 1.25f, b * .75f, 1);
    }
    if (count > rows) {
        float h = step * rows - 6, k = h * rows / count;
        box({1194, y, 6, h}, 3, {.227f, .22f, .26f, 1});
        box({1194, y + (h - k) * SDL_clamp(top / (float)(count - rows), 0.f, 1.f), 6, k}, 3, gold);
    }
    u32 thumb = field(save ? 0xd4 : 0xcc);
    slab({1260, 186, 560, 540}, 1.6f, .62f);
    Rect pic{1284, 210, 512, 384};
    float sd;
    unsigned g = game_picture(&sd);
    auto u = [&](float v) { return (v + sd) / (640 + 2 * sd); };
    Rect t = place(thumb);
    if (save && snapshot && !saved.count(typed))
        outside(snapshot, pic, 0, 0, 1, 1); // their own box sometimes stays empty
    else if (used || save)
        outside(g, pic, u(t.x + 2), (t.y + 1) / 480, u(t.x + t.w - 1), (t.y + t.h - 1) / 480);
    box(pic, 0, {.43f, .345f, .19f, 1}, 2);
    if (std::string n = save ? typed : typed; saved.count(n)) {
        auto &f = saved[n];
        text(small_, f.world, 1540, 612, 1.45f, 1, .5f);
        text(small_, when(f.when, true), 1540, 660, 1.25f, .7f, .5f);
    } else if (save)
        text(small_, "A new saved game", 1540, 630, 1.45f, .8f, .5f);
    int c = field(0x110 + d), n_ = 0;
    for (u32 b : in_order({field(0xb0), field(0xb4), field(0xb8)})) {
        if (::aside && !up_there && b == field(0xb0))
            image(fly[(int)(now_ * 9) % fly.size()], {1204, 755.f + n_ * 74, 52, 52});
        button({1260, 750.f + n_++ * 74, 560, 62}, b, b == field(0xb0), 1.6f);
    }
    float done = save ? F32(field(0xd0) + 0x24) / 100 : 0;
    if (done > 0) {
        box({1260, 978, 560, 8}, 4, {.227f, .22f, .26f, 1});
        box({1260, 978, 560 * SDL_min(done, 1.f), 8}, 4, gold);
    }
    fill({120, 1000, 1680, 2}, bronze);
    float x = 120;
    auto hint = [&](const char *k, const char *what) {
        if (touch) return;
        float w = width(small_, k, 1.2f) + 22;
        box({x, 1018, w, 38}, 6, {.59f, .455f, .227f, 1}, 2);
        text(small_, k, x + 12, 1024, 1.2f);
        x += w + 12 + text(small_, what, x + w + 12, 1024, 1.2f, .7f) + 44;
    };
    hint("Enter", up_there ? "Main Menu" : c == 2 ? "Delete" : c == 3 ? "Cancel" : save ? "Save" : "Load");
    hint("Esc", "Back");
    if (field(0x108 + d))
        save ? popup({field(0xe0), field(0xe4)}, {field(0xe8), field(0xec)}, field(0xec))
             : popup({field(0xe0), field(0xd8), field(0xdc)}, {field(0xe4), field(0xe8)}, field(0xe8));
}
static void draw_credits() {
    float sd;
    unsigned g = game_picture(&sd);
    outside(g, {240, 0, 1440, 1080}, sd / (640 + 2 * sd), 0, (640 + sd) / (640 + 2 * sd), 1, 1, true);
    header(credits ? "Options" : "Main Menu", false);
}
static void find_hot();
static bool known(u32 vt) { return vt == MAIN || vt == LOADING_ || vt == SAVING || vt == CREDITS; }
void menu_look() { // once per picture: which page is open
    played |= playing;
    if (page) {
        screen = 0;
        return;
    }
    u32 g = M32(0x61e670), p = g ? M32(g + 0xac) : 0;
    bool on = p && known(M32(p)) && M32(p + 0x34) && !playing && load(); // 34: it is awake
    if (!on) {
        if (menu_open) game_point(dot_x, dot_y);
        menu_open = false;
        screen = 0;
        return;
    } // at the top it would call the upper bar
    if (SDL_TextInputActive(win) && (p != screen || !touch)) SDL_StopTextInput(win);
    if (p != screen) screen = p, opened = SDL_GetTicks(), hot = 0, aside = up_there = settled = false;
    menu_open = true;
}

// Every world has a drawing on the same sheet of parchment, 640 wide. The one with the feather is empty at both sides:
// its edges are moved outwards on both sides of the drawing, which fades into them. Only the bar at the bottom is
// stretched.
static GLuint sheet;
static bool loading_page;
bool loading_look() {
    u32 g = M32(0x61e670), p = g ? M32(g + 0xac) : 0;
    if (!p || M32(p) != 0x588cec || !M32(p + 0x34) || playing || wide_ratio < 1.01 || !load())
        return loading_page = false;
    if (!sheet) {
        auto l = file("loading.ppl"), b = file("temple1.pbm");
        if (l.size() < 28 + 1024 || b.size() < 48 + 640 * 480) return false;
        std::vector<u32> px(640 * 480);
        for (int i = 0; i < 640 * 480; i++) px[i] = at32(l, 28 + b[48 + i] * 4) | 0xff000000;
        glGenTextures(1, &sheet);
        glBindTexture(GL_TEXTURE_2D, sheet);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 640, 480, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        for (auto f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
        for (auto f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, f, GL_CLAMP_TO_EDGE);
    }
    return loading_page = true;
}
static void draw_loading() {
    const float k = 2.25f, bar = 463, in = 26, out = 86;
    float sd;
    unsigned g = game_picture(&sd);
    float all = 640 + 2 * sd, e = SDL_min(sd, 180.f);
    auto X = [&](float x) { return 960 + (x - 320) * k; };
    outside(g, {X(0), 0, 640 * k, 1080}, sd / all, 0, (640 + sd) / all, 1);
    auto side = [&](float a, float b, float from, float a1, float a2) {
        outside(sheet, {X(a), 0, (b - a) * k, bar * k}, (a + from) / 640, 0, (b + from) / 640, bar / 480, 1, false, a1,
                a2);
    };
    side(-e, in, e, 1, 1);
    side(in, out, e, 1, 0);
    side(640 - out, 640 - in, -e, 0, 1);
    side(640 - in, 640 + e, -e, 1, 1);
    outside(g, {X(-e), bar * k, (640 + 2 * e) * k, 1080 - bar * k}, sd / all, bar / 480, (640 + sd) / all, 1);
}

// What the setting under the hand does, in a picture: it changes along with the setting.
static bool draw_preview(const Item &i, Rect a) {
    static View now, was;
    static int subject = -2, value;
    static u64 since;
    static float lens;
    int v = i.look < 0 ? 0 : i.get();
    if (i.look == P_HEIGHT) v = set.original ? 480 : heights[v] ? heights[v] : 2160;
    if (i.look < 0) {
        subject = -1;
        return false;
    }
    if (i.look == P_LENS) {
        if (subject != P_LENS)
            lens = v;
        else
            ease(lens, v, 14);
    }
    if (i.look != subject || (v != value && i.look != P_LENS && i.look != P_BRIGHT)) {
        was = i.look == subject || subject >= 0 ? now : View{};
        subject = i.look;
        value = v;
        since = SDL_GetTicks();
    }
    now = preview((Subject)i.look, i.look == P_LENS ? lroundf(lens * 100) : v);
    if (!now.tex) return false;
    auto show = [&](const View &p, float alpha) {
        Rect f = a;
        if (p.ratio < a.w / a.h - .02f) f.w = a.h * p.ratio, f.x += (a.w - f.w) / 2;
        outside(p.tex, f, p.u0, p.v0, p.u1, p.v1, 1, false, alpha);
    };
    float k = SDL_clamp((SDL_GetTicks() - since) / 220.f, 0.f, 1.f);
    fill(a, {0, 0, 0, 1});
    if (k < 1 && was.tex) show(was, 1);
    show(now, was.tex ? k : 1);
    fill({a.x, a.y + a.h - 44, a.w, 44}, {0, 0, 0, .55f}, {0, 0, 0, 0});
    text(small_, now.where, a.x + 14, a.y + a.h - 33, 1.1f, .85f);
    box(a, 0, {.43f, .345f, .19f, 1}, 2);
    return true;
}
static Item &current() { // what the arrows are on
    static Item other{Item::HEAD};
    if (focus == ROWS) return pages[tab].items[sel[tab]];
    if (focus == TABS)
        other.name = pages[tab].name, other.help = pages[tab].about;
    else
        other.name = "Main Menu", other.help = "Leaves this page. Everything you changed is kept.";
    return other;
}
static void draw_page() {
    Page &p = pages[tab];
    int s = focus == ROWS ? sel[tab] : -1;
    static float line_x, line_w, plate_x, plate_y, plate_w, panel_h;
    bool jump = now_ - opened < .02f; // no gliding in from wherever it was last time
    Rect to;
    if (focus == ROWS)
        to = p.at[s];
    else if (focus == TABS)
        to = {tab_at[tab].x + 8, 60, tab_at[tab].w - 16, 60};
    else
        to = {home_at.x + 8, 60, home_at.w - 8, 60};
    if (jump) plate_x = to.x, plate_y = to.y, plate_w = to.w;
    ease(plate_x, to.x, 26);
    ease(plate_y, to.y, 26);
    ease(plate_w, to.w, 26);
    Rect plate{plate_x, plate_y, plate_w, 60};
    tiles(plate, {stone.x + 24, stone.y + 24, stone.w - 48, stone.h - 48}, 1.5f, .72f);
    box(plate, 0, gold, 2);
    image(fly[(int)(now_ * 9) % fly.size()], {34, plate.y + 1, 58, 58});
    float x = header("Main Menu", focus == HOME);
    for (int i = 0; i < (int)pages.size(); i++) {
        bool over = pointing && tab_at[i].has(mx, my);
        float w = text(mid, pages[i].name, x, 70, 1.25f, i == tab ? 1 : over ? .8f : .5f);
        tab_at[i] = {x - 30, 56, w + 60, 80};
        if (i == tab) {
            if (jump) line_x = x - 4, line_w = w + 8;
            ease(line_x, x - 4), ease(line_w, w + 8);
        }
        x += w + 70;
    }
    fill({120, 149, 1680, 2}, bronze);
    fill({line_x, 126, line_w, 4}, gold);

    for (int n = 0; n < (int)p.items.size(); n++) {
        Item &i = p.items[n];
        Rect r = p.at[n];
        bool on = n == s;
        float b = on ? 1 : hover == n ? .95f : .85f, y = r.y + 12;
        if (i.kind == Item::HEAD) {
            std::string t = i.name;
            for (char &c : t) c = toupper(c);
            float w = text(small_, t, r.x, r.y, 1.15f, .7f);
            fill({r.x + w + 16, r.y + 13, r.w - w - 16, 1}, {.26f, .21f, .13f, 1});
            continue;
        }
        if (i.kind == Item::INFO) {
            text(small_, i.name, r.x + 34, y, 1.5f, .85f);
            text(small_, i.options[0], r.x + r.w - 34, y + 1, 1.35f, .6f, 1);
            continue;
        }
        text(small_, i.name, r.x + 34, y, r.w < 600 ? 1.5f : 1.6f, b);
        if (i.kind == Item::KEY) {
            bool wait = asking == n;
            std::string t = wait ? "..." : key_name(i.get());
            float w = SDL_max(52.f, width(small_, t, 1.4f) + 26);
            Rect k{r.x + r.w - 16 - w, r.y + 9, w, 42};
            float glow = wait ? .65f + .35f * sinf(now_ * 6) : 1;
            box(k, 6, {.094f, .086f, .1f, 1});
            box(k, 6, on ? Col{gold.r * glow, gold.g * glow, gold.b * glow, 1} : Col{.43f, .345f, .19f, 1}, 2);
            text(small_, t, k.x + w / 2, k.y + 6, 1.4f, b, .5f);
        } else if (i.kind == Item::SLIDER) {
            int v = i.get();
            Rect t = track(r);
            float f = SDL_clamp((v - i.lo) / (float)(i.hi - i.lo), 0.f, 1.f);
            box(t, 4, {.227f, .22f, .26f, 1});
            if (f > .02f) box({t.x, t.y, t.w * f, t.h}, 4, {.745f, .55f, .227f, 1});
            float k = dragging == n ? 34 : on ? 30 : 26;
            image(knob, {t.x + t.w * f - k / 2, t.y + 4 - k / 2, k, k});
            text(small_, std::to_string(v), r.x + r.w - 34, y, 1.6f, b, 1);
        } else {
            int v = i.kind == Item::BUTTON ? 0 : SDL_clamp(i.get(), 0, (int)i.options.size() - 1);
            bool fixed = set.original && !strcmp(i.name, "Resolution"); // the picture of 1998 has only one size
            text(small_, fixed ? "640 x 480" : i.options[v], value_x(r), y, 1.6f, fixed ? .5f : b, .5f);
            if (on && i.kind == Item::CHOICE && !fixed)
                for (int d : {-1, 1}) {
                    float ax_ = value_x(r) + d * 146;
                    bool over = pointing && Rect{ax_ - 26, r.y, 52, 60}.has(mx, my);
                    text(small_, d < 0 ? "<" : ">", ax_, y, over ? 1.9f : 1.6f, 1, .5f);
                }
        }
    }

    Item &i = current();
    auto lines = wrap(asking >= 0 ? "Press the new key for " + std::string(i.name) +
                                        ". If another action already uses it, the two will swap."
                                  : i.help,
                      1.45f, 470);
    std::string more = SDL_GetTicks() - noted < 2500 ? note : asking >= 0 ? "Now: " + key_name(i.get()) : "";
    float pic = i.look >= 0 ? 313 : 0;
    bool list = i.kind == Item::CHOICE && !more.size() && !(pic && i.options.size() > 3) &&
                !(set.original && !strcmp(i.name, "Resolution"));
    float h = 150 + 42 * lines.size() + (list ? 20 + 46 * i.options.size() : more.size() ? 66 : 0) + pic;
    if (jump) panel_h = h;
    ease(panel_h, h, 22);
    slab({1260, 190, 560, panel_h}, 1.6f, .62f);
    if (panel_h > 330) draw_preview(i, {1282, 212, 516, 290});
    text(mid, i.name, 1540, 222 + pic, 1.2f, 1, .5f);
    float y = 290 + pic;
    for (auto &l : lines) {
        if (y + 60 < 190 + panel_h) text(small_, l, 1540, y, 1.45f, 1, .5f);
        y += 42;
    }
    y += 14;
    if (more.size()) {
        if (y + 60 < 190 + panel_h) text(small_, more, 1540, y, 1.5f, 1, .5f);
    } else if (list)
        for (int o = 0; o < (int)i.options.size(); o++, y += 46)
            if (y + 60 < 190 + panel_h)
                text(small_, o == i.get() ? "> " + std::string(i.options[o]) + " <" : i.options[o], 1540, y, 1.5f,
                     o == i.get() ? 1 : .55f, .5f);

    fill({120, 1000, 1680, 2}, bronze);
    hints.clear();
    x = 120;
    hot_hint = -1;
    auto hint = [&](const char *k, const char *what, int key) {
        float w = width(small_, k, 1.2f) + 22, t = width(small_, what, 1.2f);
        Rect all{x - 10, 1010, w + t + 32, 56};
        bool over = pointing && all.has(mx, my);
        if (over) hot_hint = key;
        box({x, 1018, w, 38}, 6, over ? gold : Col{.59f, .455f, .227f, 1}, 2);
        text(small_, k, x + 12, 1024, 1.2f);
        text(small_, what, x + w + 12, 1024, 1.2f, over ? 1 : .7f);
        hints.push_back({all, key});
        x += w + t + 56;
    };
    if (touch) return;
    if (asking >= 0) return hint("Esc", "Keep the old key", 27);
    hint("Enter",
         focus == TABS            ? "Open"
         : focus == HOME          ? "Main Menu"
         : i.kind == Item::KEY    ? "Change key"
         : i.kind == Item::BUTTON ? "Open"
                                  : "Change",
         13);
    hint("Esc", "Back", 27);
    hint("Tab", "Next page", 9);
    if (!strcmp(p.name, "Controls")) hint("Delete", "Reset this page", 46);
}

static const char *VS = GLSL
    R"(layout(location=0) in vec4 p; layout(location=1) in vec4 col; layout(location=2) in vec4 shape; uniform vec2 size; uniform float up; out vec2 uv; out vec4 c; flat out vec4 s;
void main(){ gl_Position = vec4((p.xy/size*2.0-1.0)*vec2(1,up), 0, 1); uv = p.zw; c = col; s = shape; })"; // up 1: the
                                                                                                           // first row
                                                                                                           // at the
                                                                                                           // bottom,
                                                                                                           // like the
                                                                                                           // game's
                                                                                                           // pictures
static const char *FS = GLSL R"(in vec2 uv; in vec4 c; flat in vec4 s; out vec4 o; uniform sampler2D T;
vec4 w(float t){ return vec4(((-.5*t+1.0)*t-.5)*t, (1.5*t-2.5)*t*t+1.0, ((-1.5*t+2.0)*t+.5)*t, (.5*t-.5)*t*t); }
vec4 cubic(vec2 p){ vec2 b=floor(p-.5), f=p-.5-b; vec4 x=w(f.x), y=w(f.y), r=vec4(0), lo=vec4(1), hi=vec4(0); // Catmull-Rom: old letters stay crisp when enlarged
  for(int j=0;j<4;j++) for(int i=0;i<4;i++){ vec4 t=texelFetch(T, ivec2(b)+ivec2(i-1,j-1), 0); r+=t*x[i]*y[j]; if((i==1||i==2)&&(j==1||j==2)){ lo=min(lo,t); hi=max(hi,t); } } return clamp(r,lo,hi); }
void main(){
  if(s.x>0.0){ vec2 q=abs(uv)-s.xy+s.z; float d=length(max(q,0.0))+min(max(q.x,q.y),0.0)-s.z, a=clamp(.5-d,0.0,1.0); if(s.w>0.0) a-=clamp(.5-d-s.w,0.0,1.0); o=vec4(c.rgb,1)*c.a*a; }
  else if(s.x<0.0) o=vec4(max(texture(T,uv).rgb-s.y,0.0)/(1.0-s.y)*c.rgb,1)*c.a;
  else { vec4 t=cubic(uv); o=vec4(t.rgb*c.rgb,t.a)*c.a; } })";
static GLuint prog, vao, buf, tex, fbo, out;
static void begin() {
    static u64 last;
    u64 t = SDL_GetTicksNS();
    dt_ = SDL_min((t - last) / 1e9f, .1f);
    last = t;
    now_ = t / 1e9;
    if (!prog) {
        prog = glCreateProgram();
        for (int i = 0; i < 2; i++) {
            GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
            glShaderSource(s, 1, i ? &FS : &VS, 0);
            glCompileShader(s);
            GLint ok;
            glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
            if (!ok) {
                char l[2000];
                glGetShaderInfoLog(s, 2000, 0, l);
                fatal("options shader: %s", l);
            }
            glAttachShader(prog, s);
        }
        glLinkProgram(prog);
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenBuffers(1, &buf);
        glBindBuffer(GL_ARRAY_BUFFER, buf);
        for (int i = 0; i < 3; i++) {
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i, 4, GL_FLOAT, 0, sizeof(Corner), (void *)(size_t)(i * 16));
        }
        glActiveTexture(GL_TEXTURE0);
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, AW, AH, 0, GL_RGBA, GL_UNSIGNED_BYTE, atlas.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glGenFramebuffers(1, &fbo);
        glGenTextures(1, &out);
        atlas = {};
    }
    glActiveTexture(GL_TEXTURE0);
    vb.clear();
    extras = 0;
    spots.clear();
    question = false;
    fade = 1;
}
static void finish(int w, int h, float up) {
    glViewport(0, 0, w, h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(1, 1, 1, 1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(prog);
    glUniform2f(glGetUniformLocation(prog, "size"), w, h);
    glUniform1f(glGetUniformLocation(prog, "up"), up);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, buf);
    glBufferData(GL_ARRAY_BUFFER, vb.size() * sizeof(Corner), vb.data(), GL_STREAM_DRAW);
    size_t at = 0;
    for (int i = 0; i <= extras; i++) {
        size_t to = i < extras ? extra[i].from : vb.size();
        if (to > at) glDrawArrays(GL_TRIANGLES, (GLint)at, (GLsizei)(to - at));
        if (i == extras) break;
        glBindTexture(GL_TEXTURE_2D, extra[i].tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        if (extra[i].lighter) glBlendEquation(GL_MAX);
        glDrawArrays(GL_TRIANGLES, (GLint)to, 6);
        glBlendEquation(GL_FUNC_ADD);
        glBindTexture(GL_TEXTURE_2D, tex);
        at = to + 6;
    }
}
unsigned menu_draw(int w, int h) {
    static int fw, fh;
    begin();
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    if (w != fw || h != fh) {
        fw = w;
        fh = h;
        glBindTexture(GL_TEXTURE_2D, out);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out, 0);
    }
    S_ = SDL_min(w / 1920.f, h / 1080.f);
    ox = (w - 1920 * S_) / 2;
    oy = (h - 1080 * S_) / 2;
    if (loading_page)
        S_ = h / 1080.f, ox = (w - 1920 * S_) / 2, oy = 0, draw_loading();
    else {
        bool front = !page && M32(screen) == MAIN;
        float L = -ox / S_, T = -oy / S_, W = w / S_, H = h / S_, art = H * 4 / 3, lit = front ? 1 : .6f;
        image(mask, {L + W - art, T, art, H},
              {lit, lit, lit, 1}); // the mask on the right, fading into the dark under the words
        auto dark = [&](float a, float b, float k, float l) { fill({a, T, b - a, H}, {0, 0, 0, k}, {0, 0, 0, l}); };
        if (front && art > W * .95f)
            dark(L, L + W, .85f, .35f); /* held upright the mask is everywhere */
        else if (front)
            dark(L, L + W - art, 1, 1), dark(L + W - art, 860, .9f, 0);
        else
            dark(L, 0, .92f, .92f), dark(0, 900, .92f, .78f), dark(900, 1300, .78f, .43f), dark(1300, 1920, .43f, .35f),
                dark(1920, L + W + 1, .35f, .35f);
        fade = SDL_clamp((SDL_GetTicks() - opened) / 160.f, 0.f, 1.f);
        if (page)
            draw_page();
        else if (u32 vt = M32(screen); vt == MAIN)
            draw_main();
        else if (vt == CREDITS)
            draw_credits();
        else
            draw_files(vt == SAVING);
        if (!page) find_hot();
        if (pointing && !touch) image(pointer, {mx, my, pointer.w * 1.6f, pointer.h * 1.6f});
    }
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    finish(w, h, 1);
    return out;
}

// --- over the picture of the world. A page of 1920 x 1080 lies on it so that one of the game's pixels is 2.25 of ours.
// ---
static GLuint in_hand;
static int hand_w, hand_h;
static float hand_x, hand_y;
static bool hand_seen;
bool holding;
void pointer_picture(const void *rgba, int w, int h, float x,
                     float y) { // the game's own pointer, which can be a thing from the bag
    if (!in_hand) glGenTextures(1, &in_hand);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, in_hand);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    hand_w = w;
    hand_h = h;
    hand_x = x;
    hand_y = y;
    hand_seen = true;
}
extern float cursor_x, cursor_y;
extern int bar_bottom;
static float gx(float x) { return 960 + (x - 320) * 2.25f; }
static float gy(float y) { return 540 + (y - 240) * 2.25f; }
void bars_at(int &high, int &low) {
    u32 g = M32(0x61e670), p = g ? M32(g + 0xac) : 0;
    if (!p || M32(p) != 0x58827c) return;
    Rect v = place(M32(p + 0x98));
    high = SDL_clamp((int)v.y, 0, 480);
    low = SDL_clamp((int)(v.y + v.h), high, 480);
    if (high < 3) high = 0;
    if (low > 477) low = 480; /* they stop a hair before the edge */
} // 98: the view of the world
static void game_box() { // Sierra's message box, in the same place, with the stone and the lettering of the menus
    u32 g = M32(0x61e670), p = g ? M32(g + 0xac) : 0;
    if (!box_open || !p || M32(p) != 0x58827c || !M32(p + 0x34)) return;
    Rect r = place(M32(p + 0x88));
    if (r.y >= 480) return; // while the bars are away it only lies in wait, with nothing written in it
    slab({gx(r.x) - 8, gy(r.y) - 8, r.w * 2.25f + 16, r.h * 2.25f + 16}, 1.8f, .72f);
    auto in = [&](u32 w) {
        Rect a = place(w);
        return Rect{gx(r.x + a.x), gy(r.y + a.y), a.w * 2.25f, a.h * 2.25f};
    };
    auto here = [&](u32 w) {
        Rect a = place(w);
        return a.y >= 0 && a.y < r.h;
    };
    std::string all;
    for (u32 o = 0x114; o <= 0x12c; o += 4)
        if (std::string l = words(M32(p + o)); l.size()) all += (all.empty() ? "" : " ") + l;
    float mid_x = gx(r.x + r.w / 2), low = gy(r.y + r.h) - 60;
    hot = 0;
    for (u32 o : {0x134, 0x138, 0x13c})
        if (u32 w = M32(p + o); here(w)) {
            Rect a = in(w);
            low = SDL_min(low, a.y);
            a = {a.x + a.w / 2 - 110, a.y + a.h / 2 - 34, 220, 54};
            if (!touch && a.has(gx(cursor_x), gy(cursor_y))) hot = w;
        }
    auto lines = wrap(all, 1.65f, r.w * 2.25f - 130);
    float step = SDL_min(46.f, (low - gy(r.y) - 60) / lines.size()), y = (gy(r.y) + low - step * lines.size()) / 2 + 4;
    for (auto &l : lines) text(small_, l, mid_x, y, 1.65f, 1, .5f), y += step;
    for (u32 o : {0x134, 0x138, 0x13c})
        if (u32 w = M32(p + o); here(w)) {
            Rect a = in(w);
            button({a.x + a.w / 2 - 110, a.y + a.h / 2 - 34, 220, 54}, w, false, 1.6f);
        }
    if (u32 w = M32(p + 0x158); here(w) && *words(w)) {
        Rect a = in(w), c = in(M32(p + 0x15c));
        c = {c.x + 2, c.y + 3, 32, 32};
        box(c, 4, {.07f, .064f, .076f, 1});
        box(c, 4, gold, 2);
        if (*words(M32(p + 0x15c)) || M32(0x61e838)) text(small_, "X", c.x + 17, c.y + 1, 1.5f, 1, .5f);
        text(small_, words(w), a.x, a.y + 2, 1.4f, .85f);
    }
}
void box_snap(float &x,
              float &y) { // a finger anywhere on the box, but not on the line at the bottom, means the nearest button
    u32 g = M32(0x61e670), p = g ? M32(g + 0xac) : 0;
    if (!p || M32(p) != 0x58827c) return;
    Rect r = place(M32(p + 0x88));
    if (!r.has(x, y) || (y > r.y + 167 && y < r.y + 186)) return;
    float best = 1e9, to = x, ty = y;
    for (u32 o : {0x134, 0x138, 0x13c})
        if (Rect a = place(M32(p + o)); a.y >= 0 && a.y < r.h)
            if (float cx = r.x + a.x + a.w / 2; fabsf(cx - x) < best)
                best = fabsf(cx - x), to = cx, ty = r.y + a.y + a.h / 2;
    x = to;
    y = ty;
}
bool map_open() {
    u32 g = M32(0x61e670), p = g ? M32(g + 0xac) : 0;
    return p && M32(p) == 0x58827c && place(M32(p + 0x84)).x > -200;
} // it covers the left half
static const Col dark{.04f, .04f, .05f, 1};
static void draw_skip() { // in points of the window
    static float on;
    ease(on, hud.can_skip ? 1 : 0, 12);
    if (on <= 0) return;
    auto &s = hud.skip;
    float u = s.h / 52, was = fade;
    Rect r{s.x, s.y, s.w, s.h};
    Col c = dark;
    c.a = .75f;
    fade = on;
    box(r, r.h / 2, c);
    box(r, r.h / 2, gold, 2);
    text(small_, "Skip  >", r.x + r.w / 2, r.y + r.h / 2 - 12 * u, 1.05f * u, 1, .5f);
    fade = was;
}
void film_overlay(int w, int h) { // over a film: only the way out of it
    if (!touch || !load()) return;
    touch_frame();
    begin();
    int a, b;
    SDL_GetWindowSize(win, &a, &b);
    S_ = w / (float)a;
    ox = oy = 0;
    draw_skip();
    fade = 1;
    if (vb.size()) finish(w, h, -1);
}
static void draw_hud(float w, float h) { // in points of the window
    static float on;
    ease(on, (looking || climbing()) && !scene && !box_open ? 1 : 0, 12);
    draw_skip();
    float u = hud.b[B_ACT].r / 52;
    auto disc = [&](float x, float y, float r, Col c, float line = 0) {
        box({x - r, y - r, 2 * r, 2 * r}, r, c, line);
    };
    auto with = [](Col c, float a) {
        c.a = a;
        return c;
    };
    if (on <= 0) return;
    fade = on;
    float g = SDL_min(w / 640, h / 480);
    static float px, py;
    static bool was, map;
    map = map_open();
    if (mark_on && !map) {
        float x = w / 2 + (mark_x - 320) * g, y = h / 2 + (mark_y - 240) * g, r = 5.5f * u,
              p = .5f + .5f * sinf(now_ * 5);
        if (!was || hypotf(x - px, y - py) > 60) px = x, py = y;
        ease(px, x, 30);
        ease(py, y, 30);
        Col c = dot == 2 ? Col{1, .3f, .22f, 1} : Col{1, .82f, .36f, 1};
        disc(px, py, r + 2.2f, with(dark, .7f));
        disc(px, py, r, c);
        disc(px, py, r + (3 + 5 * p) * u, with(c, .7f * (1 - p)), 1.6f);
    }
    was = mark_on;
    float sx = hud.x, sy = hud.y, a = hud.held ? .8f : map ? 0 : .42f, k = hypotf(stick.x, stick.y);
    disc(sx, sy, hud.r, with(dark, a * .4f));
    disc(sx, sy, hud.r, with(gold, a), 2);
    if (hud.held) disc(sx, sy, hud.r * .58f, with(gold, k < .58f ? .55f : .2f), 1.5f);
    disc(hud.held ? hud.knob_x : sx, hud.held ? hud.knob_y : sy, 25 * u, with({.62f, .47f, .21f, 1}, a));
    disc(hud.held ? hud.knob_x : sx, hud.held ? hud.knob_y : sy, 25 * u, with({.95f, .77f, .4f, 1}, a), 2);
    if (round_.size() < 7) return;
    enum { SWORD, HAND_, JUMP_, BOW, EYE, FLY, BAG };
    int out = weapon_out(), weapon = out == 1 ? BOW : SWORD,
        act = dot == 1               ? HAND_
              : dot == 2 || out != 4 ? weapon
                                     : HAND_,
        next = weapon_next == 1   ? BOW
               : weapon_next == 4 ? HAND_
                                  : SWORD;
    static float push[BUTTONS];
    int icon[] = {act, JUMP_, next, EYE, FLY, BAG};
    float lit[] = {dot > 0 || out != 4 ? .95f : .5f, .72f, .62f, .55f, .62f, bar_bottom > 0 ? .95f : .62f};
    for (int i = 0; i < BUTTONS; i++) {
        auto &b = hud.b[i];
        ease(push[i], b.down ? 1 : 0, 30);
        float r = b.r * 1.06f * (1 - .07f * push[i]), v = 1 + .35f * push[i];
        image(round_[icon[i]], {b.x - r, b.y - r, 2 * r, 2 * r}, {v, v, v, lit[i] + (1 - lit[i]) * push[i]});
    }
}
static std::string title_;
static u64 label_since;
void film_label(std::string s) {
    for (char &c : s)
        if (c == '_') c = ' ';
    title_ = s == "off" ? "" : s;
    label_since = SDL_GetTicks();
}
void overlay(int w, int h) {
    if (!load()) return;
    begin();
    float g = SDL_min(w / 640.f, h / 480.f);
    auto game = [&] {
        S_ = g / 2.25f;
        ox = w / 2.f - 960 * S_;
        oy = h / 2.f - 540 * S_;
    };
    game();
    if (!set.original) game_box();
    if (touch) {
        int a, b;
        SDL_GetWindowSize(win, &a, &b);
        S_ = w / (float)a;
        ox = oy = 0;
        draw_hud(a, b);
        game();
        fade = 1;
    }
    extern bool filming;
    bool arrow = !holding;
    if (hand_seen && !filming &&
        (arrow ? !looking && !touch : true)) { // held things also show while the view turns, beside the dot
        float k = arrow ? 1.6f : touch ? 4.2f : 2.4f, x = gx(cursor_x), y = gy(cursor_y);
        if (!arrow && looking && !touch) x += 40, y += 40;
        if (!arrow && touch) x -= hand_w * k / 2, y -= hand_h * k * .7f;
        extra[extras++] = {vb.size(), in_hand, false};
        image({0, 0, hand_w, hand_h}, {x + hand_x * k, y + hand_y * k, hand_w * k, hand_h * k});
    }
    if (title_.size()) { // "label WORDS": film titles, in the lettering of the menus, with the butterfly
        float in = SDL_min((SDL_GetTicks() - label_since) / 400.f, 1.f), full = set.original ? h * 4 / 3.f : w;
        S_ = h / 1080.f;
        ox = (w - full) / 2;
        oy = 0;
        float r = full / S_ - 70, wide = width(small_, title_, 2.4f);
        text(small_, title_, r - 84 - wide, 70, 2.4f, in);
        image(fly[(int)(SDL_GetTicks() / 111) % fly.size()], {r - 68, 60, 68, 68}, {1, 1, 1, in});
        S_ = g / 2.25f;
    }
    hand_seen = false;
    if (vb.size()) finish(w, h, -1);
}

// --- input ---
static bool real(int n) {
    auto &v = pages[tab].items;
    return n >= 0 && n < (int)v.size() && v[n].kind > Item::INFO;
}
static void select(int n) {
    if (real(n) && (focus != ROWS || n != sel[tab])) focus = ROWS, sel[tab] = n, click_sound(false);
}
static void turn_page(int n) {
    n = (n + (int)pages.size()) % (int)pages.size();
    if (n != tab) tab = n, hover = dragging = -1, click_sound(false);
}
static void change(Item &i, int v) { // to a new value
    if (set.original && !strcmp(i.name, "Resolution")) return;
    int old = i.get();
    if (i.kind == Item::CHOICE)
        v = (v + (int)i.options.size()) % (int)i.options.size();
    else
        v = SDL_clamp(v, i.lo, i.hi);
    if (v != old) i.put(v), logf_("options: %s %d\n", i.name, i.get());
}
static void step(int d) {
    Item &i = pages[tab].items[sel[tab]];
    if (i.kind != Item::CHOICE && i.kind != Item::SLIDER) return;
    change(i, i.get() + d * (i.kind == Item::SLIDER ? i.step : 1));
    click_sound(true);
    save_settings();
}
static void move(int dx, int dy);
static void leave() {
    press(27, true);
    press(27, false);
} // Sierra's page saves its settings and goes back
static void enter() {
    if (focus == TABS) return move(0, 1);
    if (focus == HOME) return leave();
    Item &i = pages[tab].items[sel[tab]];
    if (i.kind == Item::CHOICE) return step(1);
    if (i.kind == Item::SLIDER) return;
    click_sound(true);
    if (i.kind == Item::KEY)
        asking = sel[tab];
    else
        i.put(0);
}
static void move(int dx, int dy) { // round and round: the way back, page names, rows
    auto go = [](int f) {
        focus = f;
        click_sound(false);
    };
    int all = pages.size();
    if (focus == TABS && dx) return tab + dx < 0 || tab + dx == all ? go(HOME) : turn_page(tab + dx);
    if (focus == HOME && dx) {
        tab = dx > 0 ? 0 : all - 1;
        hover = -1;
        return go(TABS);
    }
    Page &p = pages[tab];
    int s = sel[tab], best = -1;
    float score = 1e9;
    Rect a = p.at[s];
    if (focus != ROWS) {
        for (int n = 0; n < (int)p.at.size(); n++)
            if (real(n) && (best < 0 || (dy > 0 ? p.at[n].y < p.at[best].y : p.at[n].y > p.at[best].y))) best = n;
        return select(best);
    } // from outside to the nearest end
    for (int n = 0; n < (int)p.at.size(); n++)
        if (real(n) && n != s) {
            Rect b = p.at[n];
            float x = b.x - a.x, y = b.y - a.y;
            if (dy ? y * dy > 1 : x * dx > 1 && a.w < 600 && b.w < 600)
                if (float d = dy ? fabsf(y) + (fabsf(x) > 30 ? 1 : 0) : fabsf(y); d < score) score = d, best = n;
        }
    if (best < 0 && dy)
        go(dy < 0 ? TABS : HOME);
    else
        select(best);
}
static void on_key(int k, bool shift) {
    if (asking >= 0) {
        if (k == 27) {
            asking = -1;
            click_sound(false);
            return;
        }
        if (!k || k == 13) {
            note = k ? "Enter is already taken" : "That key cannot be used";
            noted = SDL_GetTicks();
            return;
        }
        pages[tab].items[asking].put(k);
        logf_("options: %s is now key %d\n", pages[tab].items[asking].name, k);
        asking = -1;
        click_sound(true);
        save_settings();
        return;
    }
    bool key =
        focus != ROWS || pages[tab].at[sel[tab]].w < 600; // where Left and Right walk; elsewhere they change the value
    switch (k) {
    case 27:
    case 8:
        if (k == 8 && !strcmp(pages[tab].name, "Controls")) return reset_controls();
        return leave();
    case 13:
    case 32: return enter();
    case 9: return turn_page(tab + (shift ? -1 : 1));
    case 33: return turn_page(tab - 1);
    case 34: return turn_page(tab + 1);
    case 38:
    case 'W': return move(0, -1);
    case 40:
    case 'S': return move(0, 1);
    case 37:
    case 'A': return key ? move(-1, 0) : step(-1);
    case 39:
    case 'D': return key ? move(1, 0) : step(1);
    case 46:
        if (!strcmp(pages[tab].name, "Controls")) reset_controls();
        return;
    }
}
static void drag() {
    Item &i = pages[tab].items[dragging];
    Rect t = track(pages[tab].at[dragging]);
    change(i, i.lo + lroundf(SDL_clamp((mx - t.x) / t.w, 0.f, 1.f) * (i.hi - i.lo)));
}
static void find_hot() { // what the pointer is on; Sierra's pointer goes to the same thing, since a click only counts
                         // where it has arrived
    if (let_go && SDL_GetTicks() > let_go)
        pointing = false, let_go = 0; // a lifted finger points until its click has arrived
    u32 was = hot;
    Spot f{};
    f.row = -1;
    if (pointing)
        for (auto &s : spots)
            if (s.at.has(mx, my)) {
                f = s;
                break;
            }
    hot = f.control;
    hot_row = f.row;
    if (hot == was) return;
    if (hot <= WAY_BACK) return game_point(630, 5);
    Rect r = place(hot);
    game_point(r.x + SDL_min(r.w / 2, 40.f), r.y + r.h / 2);
    if (M32(screen) == MAIN && f.row >= 0)
        method(screen, 0x55e920, {M32(M32(hot + 0x14) + 0x28), 1}); // choose it as well
}
static bool face_key(int k) { // Sierra's own pages: keys are theirs, but the arrows go where things are in this picture
    auto send = [](int k) {
        press(k, true);
        press(k, false);
        return true;
    };
    u32 vt = M32(screen);
    bool up = k == 38, down = k == 40, left = k == 37, right = k == 39;
    pointing = false;
    if (vt == CREDITS) return k == 13 ? send(27) : false;
    if (up_there) {
        if (k == 13) return send(27);
        if (k != 27) up_there = false, click_sound(false);
        return k != 27;
    }
    if (!up && !down && !left && !right) return false;
    if (question) return send(up || left ? 37 : 39);
    if (vt == MAIN) return false;
    // The buttons (110: which) stand beside the list, one above the other; Sierra had them in a row under it.
    u32 d = vt == SAVING ? 4 : 0;
    int row = field(0x104 + d);
    bool last = row >= 9 ? (int)(field(0xfc + d) + 10) >= (int)field(0x100 + d) : !*words(field(0x88 + (row + 1) * 4));
    if (!aside && up && !row && !field(0xfc + d)) {
        up_there = true;
        click_sound(false);
        return true;
    }
    if (!aside) {
        if (right || (down && last)) {
            aside = true;
            click_sound(false);
            return true;
        }
        return left;
    }
    if (left || (up && (int)field(0x110 + d) <= 1)) {
        aside = false;
        click_sound(false);
        send(37);
        return send(37);
    } // back to the list, and to what Enter usually does
    return right || send(up ? 37 : 39);
}
static bool face_event(const SDL_Event &e) {
    static float from, down_x, down_y;
    static bool held, pulled; // a finger: lists are pulled, and a click counts when it is let go
    if (touch && e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        pointing = true;
        let_go = 0;
        pulled = false;
        held = true;
        from = down_y = my;
        down_x = mx;
        find_hot();
        return true;
    }
    if (touch && held && e.type == SDL_EVENT_MOUSE_MOTION && M32(screen) != MAIN && M32(screen) != CREDITS &&
        hypotf(mx - down_x, my - down_y) > 40) {
        pulled = true;
        while (fabsf(my - from) > 74) {
            int k = my < from ? 40 : 38;
            from += my < from ? -74 : 74;
            press(k, true);
            press(k, false);
        }
        return true;
    }
    if (touch && e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        held = false;
        if (pulled) {
        } else if (M32(screen) == CREDITS || hot == WAY_BACK)
            press(27, true), press(27, false);
        else if (M32(screen) == SAVING && !question && mx > 230 && mx < 1180 && my > 180 && my < 256) {
            for (int n = field(0x100 + 4) - field(0xfc + 4) - field(0x104 + 4); n-- > 0;)
                press(40, true), press(40, false);
            SDL_StartTextInput(win);
        } // a new name: down to the empty line under the last one
        else if (hot)
            up_there = false, tap_soon();
        let_go = SDL_GetTicks() + 160;
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_MOTION) {
        pointing = true;
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_WHEEL) {
        if (M32(screen) != MAIN && e.wheel.y) {
            int k = e.wheel.y > 0 ? 38 : 40;
            press(k, true);
            press(k, false);
        }
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        if (e.button.button != 1) return true;
        pointing = true;
        if (M32(screen) == CREDITS)
            press(27, true), press(27, false);
        else if (hot == WAY_BACK)
            press(27, true), press(27, false);
        else if (hot)
            up_there = false, game_click(e.button.clicks == 2 && hot_row >= 0 && M32(screen) != MAIN);
        return true;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (e.button.button == 1) game_release();
        return true;
    }
    return false;
}
bool menu_event(const SDL_Event &e) {
    static bool held[SDL_SCANCODE_COUNT];
    static int down_on; // a key pressed here says nothing more once this page is closed, until it is let go
    if (SDL_TextInputActive(win) && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP))
        if (int k = vk(e.key.scancode); k == 32 || (k >= '0' && (k < 0x70 || k > 0x7b)))
            return true; // a letter from a real keyboard comes as text as well
    if (e.type == SDL_EVENT_KEY_DOWN && !(menu_open && page)) {
        if (!e.key.repeat) held[e.key.scancode] = false;
        return held[e.key.scancode] || (menu_open && face_key(vk(e.key.scancode)));
    }
    if (e.type == SDL_EVENT_KEY_UP) {
        bool h = held[e.key.scancode];
        held[e.key.scancode] = false;
        return h;
    }
    if (e.type == SDL_EVENT_TEXT_INPUT) {
        if (menu_open && !page && M32(screen) == SAVING && !question)
            for (const char *p = e.text.text; *p; p++)
                if (*p >= 32 && *p < 127) type_letter(*p);
        return true;
    }
    if (!menu_open) return false;
    auto where = [](float x, float y) {
        int w, h;
        SDL_GetWindowSize(win, &w, &h);
        float s = SDL_min(w / 1920.f, h / 1080.f);
        mx = (x - (w - 1920 * s) / 2) / s;
        my = (y - (h - 1080 * s) / 2) / s;
    };
    if (e.type == SDL_EVENT_MOUSE_MOTION) where(e.motion.x, e.motion.y);
    if (!page) return face_event(e);
    auto under = [] {
        for (int n = 0; n < (int)pages[tab].at.size(); n++)
            if (real(n) && pages[tab].at[n].has(mx, my)) return n;
        return -1;
    };
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
        if (held[e.key.scancode] = true; e.key.repeat && (asking >= 0 || !strchr("%&'(", vk(e.key.scancode))))
            return true;
        pointing = false;
        on_key(vk(e.key.scancode), e.key.mod & SDL_KMOD_SHIFT);
        return true; // only the arrows repeat
    case SDL_EVENT_MOUSE_MOTION:
        pointing = true;
        if (dragging >= 0)
            drag();
        else if (asking < 0) {
            int n = under();
            if (n != hover && (hover = n) >= 0) select(n);
        }
        return false; // the game keeps its cursor in the same place
    case SDL_EVENT_MOUSE_WHEEL:
        if (asking < 0 && e.wheel.y) move(0, e.wheel.y > 0 ? -1 : 1);
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        if (e.button.button != 1) return true;
        pointing = true;
        down_on = under();
        if (asking >= 0) return true;
        if (down_on >= 0) {
            select(down_on);
            Item &i = pages[tab].items[down_on];
            Rect t = track(pages[tab].at[down_on]);
            if (i.kind == Item::SLIDER && mx > t.x - 24 && mx < t.x + t.w + 24) dragging = down_on, drag();
        }
        return true;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (e.button.button != 1) return true;
        int was = dragging;
        dragging = -1;
        if (was >= 0) {
            if (pages[tab].items[was].name[0] == 'S') click_sound(true);
            save_settings();
            return true;
        }
        for (auto [r, k] : std::vector(hints))
            if (r.has(mx, my)) {
                on_key(k, false);
                return true;
            }
        if (asking >= 0) {
            asking = -1;
            return true;
        }
        if (home_at.has(mx, my)) {
            leave();
            return true;
        }
        for (int i = 0; i < (int)pages.size(); i++)
            if (tab_at[i].has(mx, my)) {
                focus = TABS;
                turn_page(i);
                return true;
            }
        if (int n = under(); n >= 0 && n == down_on) {
            Item &i = pages[tab].items[n];
            if (i.kind == Item::CHOICE)
                step(mx < value_x(pages[tab].at[n]) - 100 && mx > value_x(pages[tab].at[n]) - 190 ? -1 : 1);
            else
                enter();
        }
        down_on = -1;
        return true;
    }
    case SDL_EVENT_QUIT:
        guest_call(0x556460, {});
        save_settings();
        return false; // the game saves only on the way back
    }
    return false;
}

// --- the game's tips: they explain the controls of 1998, so say what is true now, with the player's own keys ---
void f_54eb70_game(Ctx *c);
void message(Ctx *c) { // ecx the number of a text
    static const struct {
        u32 id;
        const char *text;
    } finger[] = {
        {127, "Slide a finger over the right half of the screen to look around. Pinch to come closer or to step back. "
              "The eye button lets you see through Connor's own eyes."},
        {139, "Slide up and down on the right to look at the sky or at your feet."},
        {131, "Feeling weak? Tap a mushroom, a potion or a crystal in the bar and Connor makes use of it. Hold your "
              "finger on it to find out what it does."},
        {132, "Hold your finger on something you carry to hear about it. Tap it to pick it up, then tap whoever or "
              "whatever should have it, or simply drag it there."},
        {133, "The arrow button makes Connor jump."},
        {134, "To leap as far as he can, push the stick all the way and jump while he runs."},
        {135, "Pull the stick back and jump at the same moment: Connor flips over backwards."},
        {140, "Tap an enemy and Connor draws his weapon and goes for it. Keep the big button down to go on striking. "
              "The small one above it changes weapons and puts them away."},
        {141, "The stick on the left takes Connor wherever you push it: gently to walk, all the way to run."},
        {144,
         "Tap anything to look at it, use it or pick it up. When something glows gold, the big button does the same."},
        {149, "Everything in the bars above and below answers to a tap."},
        {153, "Once the magic map is yours, its picture in the bar opens and closes it. Tap the open map to move it "
              "about, and hold your finger on it to look closer."}};
    static const struct {
        u32 id;
        const char *text;
    } tips[] = {
        // {n}: the key for that action
        {127, "The mouse looks around, and its wheel comes closer or steps back. [{10}] lets you see through Connor's "
              "own eyes."},
        {139,
         "Move the mouse up and down to look at the sky or at your feet. [{11}] puts the camera back behind Connor."},
        {131, "Feeling weak? Hold [{12}] for the pointer and click a mushroom, a potion or a crystal in the bar: "
              "Connor makes use of it. A right-click tells you what it does."},
        {132, "Hold [{12}] for the pointer. A right-click on something you carry tells you about it. Click it to pick "
              "it up, then click whoever or whatever should have it."},
        {133, "[{4}] makes Connor jump."},
        {134, "To leap as far as he can, run first and press [{4}] on the way."},
        {135, "Press [{1}] and [{4}] together: Connor flips over backwards."},
        {140, "Click an enemy and Connor draws his weapon and goes for it. Keep the button down to go on striking. "
              "[{8}] changes weapons, and [{9}] draws them or puts them away."},
        {141, "[{0}], [{2}], [{1}] and [{3}] take Connor where you want, as seen from where you look. [{5}] changes "
              "between walking and running."},
        {144, "Put the dot in the middle of the screen on anything and click to look at it, use it or pick it up. "
              "[{6}] does the same, even with a weapon drawn."},
        {149, "Hold [{12}] and a pointer appears, for everything in the bars above and below."},
        {153, "Once the magic map is yours, [{13}] opens and closes it. Hold [{12}] for the pointer: a click moves the "
              "open map about, a right-click looks closer."}};
    for (auto &t : tips)
        if (t.id == c->r[ECX]) {
            std::string s;
            for (const char *p = touch ? finger[&t - tips].text : t.text; *p; p++)
                if (*p == '{')
                    s += key_name(set.key[atoi(p + 1)]), p = strchr(p, '}');
                else
                    s += *p;
            static u32 room[16];
            u32 &r = room[&t - tips];
            if (r) gfree(r);
            r = gstrdup(s.c_str());
            c->r[EAX] = r;
            c->r[ESP] += 4;
            return;
        }
    f_54eb70_game(c);
}

// --- Sierra's page opening and closing; ecx points 12 bytes into it ---
void f_5555e0_game(Ctx *c);
void f_555620_game(Ctx *c);
void options_open(Ctx *c) {
    u32 p = c->r[ECX] - 12;
    bool was = M32(p + 12 + 0x28);
    f_5555e0_game(c);
    if (was || !M32(p + 12 + 0x28) || !load()) return;
    page = p;
    menu_open = true;
    pages[2] = touch ? by_finger : by_key;
    sel[2] = 1;
    opened = SDL_GetTicks();
    asking = hover = dragging = -1;
    focus = ROWS;
    logf_("options open\n");
}
void options_close(Ctx *c) {
    if (menu_open && c->r[ECX] - 12 == page) {
        menu_open = false;
        page = 0;
        save_settings();
        logf_("options closed\n");
    }
    f_555620_game(c);
}

void list_controls() { // test aid: what is on the game's current page
    u32 p = M32(M32(0x61e670) + 0xac);
    if (!p) return;
    logf_("PAGE %x vt %x", p, M32(p));
    for (u32 o = 0x90; o < 0x120; o += 4) logf_(" %x:%x", o, M32(p + o));
    logf_("\n");
    auto one = [&](u32 off, u32 w) {
        if (w < 0x20000000 || w > 0x40000000) return;
        u32 vt = M32(w), c = M32(w + 0x14);
        if (vt < 0x580000 || vt > 0x5a0000 || c < 0x20000000 || c > 0x40000000) return;
        u32 t = M32(w + 0x2c);
        logf_("CTL %x vt %x id %d rect %d %d %d %d on %x text '%s' c+2c.. %x %x %x %x\n", off, vt, M32(c + 0x28),
              M32(c + 0x38), M32(c + 0x3c), M32(c + 0x40), M32(c + 0x44), M32(w + 0x24),
              t > 0x20000000 && t < 0x40000000 ? S(t) : "", M32(c + 0x48), M32(c + 0x4c), M32(c + 0x50), M32(c + 0x54));
    };
    for (u32 o = 0x78; o < 0x200; o += 4) {
        u32 w = M32(p + o);
        if (o == 0x84 && w > 0x20000000 && w < 0x40000000 && M32(w) > 0x20000000)
            for (u32 i = 0; i < 10; i++) one(o * 0x100 + i, M32(w + i * 4));
        else
            one(o, w);
    }
}
