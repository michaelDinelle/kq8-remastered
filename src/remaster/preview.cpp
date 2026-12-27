#include "tool.h"
#include "film.h"
#include "preview.h"
#include "menu.h"
#include "modern.h"
#include <SDL3/SDL.h>
#include "gl.h"
#include <math.h>
#include <string.h>
#include <atomic>
#include <map>
#include <memory>
#include <thread>
#include <vector>

// What can be different in a picture. The first ones are taken where the player stands; the others only for the short
// films in the app.
enum Kind {
    ALL,
    EYES,
    H480,
    H720,
    H1080,
    H1440,
    H2160,
    LIVE,
    DARK = LIVE,
    NO_CONNOR,
    NO_MONSTER,
    NO_CHARACTER,
    NO_OBJECT,
    OLD,
    KINDS
};
static const char *names[KINDS] = {"all",  "eyes",      "h480",       "h720",         "h1080",     "h1440", "h2160",
                                   "dark", "no_connor", "no_monster", "no_character", "no_object", "old"};
static const int heights[] = {480, 720, 1080, 1440, 2160};
struct Pic {
    GLuint tex = 0;
    int w = 0, h = 0;
};
static Pic live[KINDS];
static bool have_live;
bool snapping, relight, peeking;

// --- the game's switches ---
static void lights(bool on) {
    u32 save = cur->r[ECX];
    cur->r[ECX] = on;
    guest_call(0x40d910, {});
    cur->r[ECX] = save;
}
static Settings mine;
static u32 my_mask, my_light;
static void arrange(int s) { // for the next picture
    u32 mask = s == NO_CONNOR ? 14 : s == NO_MONSTER ? 13 : s == NO_CHARACTER ? 11 : s == NO_OBJECT ? 7 : 15;
    M32(0x5b8c0c) = mask;
    if (!!M32(0x5ae0d0) != (s != DARK)) lights(s != DARK), relight = true;
    set.original = s == OLD;
    set.height = s >= H480 && s <= H2160 ? heights[s - H480] : 0;
    peeking = s == EYES;
    if (peeking)
        set.lens = 120;
    else
        set.lens = mine.lens;
}
static void put_back() {
    set.original = mine.original;
    set.height = mine.height;
    set.lens = mine.lens;
    M32(0x5b8c0c) = my_mask;
    if (!!M32(0x5ae0d0) != !!my_light) lights(my_light);
    peeking = false;
}

// --- taking them ---
static GLuint copy_from, copy_to;
static void copy(GLuint from, int x0, int y0, int x1, int y1, Pic &to, int w, int h, bool soft) {
    if (!copy_from) glGenFramebuffers(1, &copy_from), glGenFramebuffers(1, &copy_to);
    if (!to.tex) glGenTextures(1, &to.tex);
    if (to.w != w || to.h != h) {
        to.w = w;
        to.h = h;
        glBindTexture(GL_TEXTURE_2D, to.tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
        for (auto p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, p, GL_LINEAR);
        for (auto p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, copy_from);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, from, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, copy_to);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, to.tex, 0);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glBlitFramebuffer(x0, y0, x1, y1, 0, 0, w, h, GL_COLOR_BUFFER_BIT, soft ? GL_LINEAR : GL_NEAREST);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0,
                           0); // the game's picture may be made anew under the same number
}
static void shrink(GLuint from, int w, int h, Pic &to, int tw,
                   int th) { // by halves, so nothing between the pixels is lost
    static Pic half[2];
    int i = 0;
    while (w > tw * 2) {
        copy(from, 0, 0, w, h, half[i], w / 2, h / 2, true);
        from = half[i].tex;
        w /= 2;
        h /= 2;
        i ^= 1;
    }
    copy(from, 0, 0, w, h, to, tw, th, true);
}
// The part of the picture that shows how fine it is: Connor, or whatever is there, close up.
static const float CX = .43f, CY = .5f, CW = .15f;
static bool filming;
static void take(int s) {
    int w, h;
    float side;
    GLuint g = game_picture(&side, &w, &h);
    if (s >= H480 && s <= H2160) {
        int cw = (int)(w * CW), ch = (int)(h * CW), x = (int)(w * CX - cw / 2), y = (int)(h * CY - ch / 2);
        copy(g, x, y, x + cw, y + ch, live[s], cw, ch, false);
    } else {
        int th = s == EYES ? 1080 : filming ? 540 : 720;
        shrink(g, w, h, live[s], th * w / h, th);
    }
}
static int step = -1, wait_;
static u64 began;
// The world is drawn over the inventory bars meanwhile, and the game only draws those again when they change: keep the
// picture, and put it back.
static Pic whole;
static bool put;
static void keep() {
    int w, h;
    float side;
    GLuint g = game_picture(&side, &w, &h);
    copy(g, 0, 0, w, h, whole, w, h, false);
}
bool preview_restore() {
    if (!put) return false;
    put = false;
    int w, h;
    float side;
    Pic to{game_picture(&side, &w, &h)};
    to.w = w;
    to.h = h;
    if (w != whole.w || h != whole.h) return false;
    copy(whole.tex, 0, 0, w, h, to, w, h, false);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    return true;
}
// For previews.py: "film FOLDER,KIND+KIND...,SECONDS,TURN" films all the kinds at once, 30 pictures a second, while the
// view turns TURN radians a second. The game's clock only moves when all of them are taken, so they show the same
// moment, however long each takes.
extern std::atomic<u32> film_clock;
extern float film_turn; // main.cpp, modern.cpp
static std::vector<int> cast_;
static std::vector<std::unique_ptr<Tool>> reels;
static int now_kind, frame_, frames_;
static double clock_;
static std::string reel_dir;
static bool film_step() {
    glFinish(); // pictures of another size need new canvases; let the old ones go first
    if (--wait_ > 0) {
        film_clock++;
        return true;
    }
    int s = cast_[now_kind];
    take(s);
    Pic &p = live[s];
    std::vector<u32> px(p.w * p.h);
    read_picture(p.tex, p.w, p.h, px.data());
    if (!reels[now_kind])
        reels[now_kind] = std::make_unique<Tool>(
            std::vector<std::string>{"ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb0", "-s",
                                     std::to_string(p.w) + "x" + std::to_string(p.h), "-r", "30", "-i", "-", "-c:v",
                                     "ffv1", reel_dir + "/" + names[s] + ".mkv"});
    reels[now_kind]->write(px.data(), 4 * px.size());
    if (++now_kind == (int)cast_.size()) {
        now_kind = 0;
        clock_ += 1000 / 30.;
        film_clock = SDL_max((u32)clock_, film_clock + 1);
        if (++frame_ == frames_) {
            reels.clear();
            filming = snapping = false;
            film_clock = 0;
            film_turn = 0;
            put_back();
            logf_("filmed %s\n", reel_dir.c_str());
            return true;
        }
    }
    arrange(cast_[now_kind]);
    relight = true;
    wait_ = cast_.size() > 1 ? 2 : 1;
    return true;
}
void preview_film(const std::string &what) {
    char dir[300], kinds[200];
    float seconds = 4, turn = 0;
    if (sscanf(what.c_str(), "%299[^,],%199[^,],%f,%f", dir, kinds, &seconds, &turn) < 2) return;
    cast_.clear();
    for (char *k = strtok(kinds, "+"); k; k = strtok(nullptr, "+"))
        for (int i = 0; i < KINDS; i++)
            if (!strcmp(k, names[i])) cast_.push_back(i);
    if (cast_.empty()) return;
    mine = set;
    my_mask = M32(0x5b8c0c);
    my_light = M32(0x5ae0d0);
    reel_dir = dir;
    reels.clear();
    reels.resize(cast_.size());
    now_kind = frame_ = 0;
    frames_ = (int)(seconds * 30);
    film_clock = ticks();
    clock_ = film_clock;
    film_turn = turn;
    filming = snapping = true;
    arrange(cast_[0]);
    wait_ = 3;
}
// For testing: "flicker FILE,SECONDS" watches every picture and writes, for 640 x 360 spots, how often each jumped and
// came back within .15 seconds, followed by the picture before the worst moment and the one in it.
static FILE *watch_to;
static double watch_end;
void preview_flicker(const std::string &what) {
    char f[300];
    float s = 3;
    if (sscanf(what.c_str(), "%299[^,],%f", f, &s) >= 1 && (watch_to = fopen(f, "wb")))
        watch_end = SDL_GetTicks() / 1000. + s;
}
static void watch() {
    if (!watch_to) return;
    const int W = 640, H = 360, N = W * H;
    static std::vector<u8> was, base, before, worst;
    static std::vector<u8> count;
    static std::vector<u16> since;
    static int most, frames, busy;
    static Pic p;
    double now = SDL_GetTicks() / 1000.;
    if (was.empty()) count.assign(N, 0), since.assign(N, 0), base.assign(N, 0), most = -1, frames = busy = 0;
    int w, h;
    float side;
    GLuint g = game_picture(&side, &w, &h);
    shrink(g, w, h, p, W, H);
    static std::vector<u32> px(N);
    read_picture(p.tex, p.w, p.h, px.data());
    std::vector<u8> is(N);
    for (int i = 0; i < N; i++) {
        u8 *c = (u8 *)&px[i];
        is[i] = (c[0] * 2 + c[1] * 5 + c[2]) / 8;
    }
    u16 t = (u16)(SDL_GetTicks() & 0xffff) | 1;
    int n = 0;
    if (was.size())
        for (int i = 0; i < N; i++)
            if (abs(is[i] - was[i]) > 10) {
                n++;
                if (since[i] && (u16)(t - since[i]) < 150 && abs(is[i] - base[i]) < 6)
                    count[i] += count[i] < 255, since[i] = 0;
                else
                    base[i] = was[i], since[i] = t;
            } // away, and back
    frames++;
    busy += n > 20;
    if (n > most && was.size()) most = n, before = was, worst = is;
    was = is;
    if (now > watch_end) {
        fwrite(count.data(), 1, N, watch_to);
        fwrite(before.data(), 1, N, watch_to);
        fwrite(worst.data(), 1, N, watch_to);
        fclose(watch_to);
        watch_to = nullptr;
        was.clear();
        int spots = 0;
        long all = 0;
        for (u8 c : count) spots += c > 2, all += c;
        logf_("flicker: %d pictures, %d with a jump, %d spots that flicker, %ld times\n", frames, busy, spots, all);
    }
}
bool preview_ask() {
    static bool coarse = getenv("KQ_COARSE"); /* a simulator would need minutes */
    if (step >= 0) return true;
    if (coarse || !playing || skipping || !M32(0x8a4568)) return false;
    step = 0;
    return true;
}
bool preview_step() {
    watch();
    if (filming) return film_step();
    if (step < 0) return false;
    if (!snapping) {
        mine = set;
        my_mask = M32(0x5b8c0c);
        my_light = M32(0x5ae0d0);
        snapping = true;
        have_live = false;
        began = SDL_GetTicks();
        keep();
        arrange(0);
        wait_ = 2;
        return true;
    }
    if (playing && SDL_GetTicks() - began < 1500) {
        if (--wait_ > 0) return true;
        take(step);
        if (++step < LIVE) {
            arrange(step);
            wait_ = step <= H480 ? 2 : 1;
            return true;
        }
        have_live = true;
    }
    logf_("previews: %d taken in %d ms\n", step, (int)(SDL_GetTicks() - began));
    put_back();
    put = true;
    snapping = false;
    step = -1;
    press(27, true);
    press(27, false);
    return true;
}
// --- showing them ---
// Opening a film takes a moment that would be seen, so it happens on a thread of its own, and ahead of time.
struct Take {
    std::unique_ptr<Film> film;
    std::atomic<bool> ready{false};
};
static std::shared_ptr<Take> prepare(const std::string &file) {
    auto t = std::make_shared<Take>();
    std::thread([t, file] {
        t->film = open_film(file);
        t->ready = true;
    }).detach();
    return t;
}
// The picture at this time in a short film that goes round; null if it is still the one before.
static const void *loop_picture(const std::string &file, double t, int &w, int &h) {
    static std::string open;
    static std::shared_ptr<Take> now, next;
    static bool on;
    static double start, due;
    if (open != file) open = file, now = prepare(file), next = nullptr, on = false;
    if (!on) {
        if (!now->ready || !now->film) return nullptr;
        on = true, start = t, due = 0, next = prepare(file);
    }
    if (t - start > due + 1) start = t - due; // nobody was looking for a while
    bool fresh = false;
    while (t - start >= due) {
        if (now->film->next()) {
            due = now->film->due + now->film->lasts, fresh = true;
            continue;
        }
        if (!next->ready || !next->film) break;
        now = next, next = prepare(file), start = t, due = 0;
    }
    w = now->film->w, h = now->film->h;
    return fresh ? now->film->px.data() : nullptr;
}
static std::string kept(const std::string &name) {
    const char *b = SDL_GetBasePath();
    return std::string(b ? b : "") + "previews/" + name;
}
static View part(const Pic &p, float x, float y, float w, const char *where) { // a part of 16:9
    float h = w * p.w / (float)p.h * 9 / 16;
    if (h > 1) w /= h, h = 1;
    x = SDL_clamp(x, w / 2, 1 - w / 2);
    y = SDL_clamp(y, h / 2, 1 - h / 2);
    return {p.tex, x - w / 2, y - h / 2, x + w / 2, y + h / 2, 16 / 9.f, where};
}
// The films stand on top of each other in one, so that all show the same moment: which one is seen changes without a
// break.
static View film(const char *name, int which, int of, const char *where) {
    static std::map<std::string, Pic> all;
    Pic &p = all[name];
    int w = 0, h = 0;
    if (const void *px = loop_picture(kept(std::string(name) + ".mp4"), SDL_GetTicks() / 1000., w, h)) {
        if (!p.tex) glGenTextures(1, &p.tex);
        glBindTexture(GL_TEXTURE_2D, p.tex);
        if (p.w != w || p.h != h) {
            p.w = w;
            p.h = h;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            swap_red_blue();
            for (auto f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
            for (auto f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, f, GL_CLAMP_TO_EDGE);
        } else
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    if (!p.tex) return {};
    float e = .75f / p.h;
    return {p.tex, 0, which / (float)of + e, 1, (which + 1) / (float)of - e, 16 / 9.f, where};
}
View preview(Subject s, int v) {
    static const char *here = "From where you stand";
    auto lens = [&](View f) {
        float k = tanf(v / 100.f * (float)M_PI / 360) / tanf((float)M_PI / 3), x = (f.u0 + f.u1) / 2,
              y = (f.v0 + f.v1) / 2;
        f.u0 = x + (f.u0 - x) * k;
        f.u1 = x + (f.u1 - x) * k;
        f.v0 = y + (f.v0 - y) * k;
        f.v1 = y + (f.v1 - y) * k;
        return f;
    }; // v: hundredths of a degree; a narrower lens shows the middle of what a wide one does
    int size = 0;
    for (int k = 0; k < 5; k++)
        if (heights[k] == v) size = k;
    switch (s) {
    case P_LIGHT: return film("light", !!v, 2, "Kingdom of Daventry");
    case P_CONNOR: return film("connor", !!v, 2, "The Frozen Reaches");
    case P_MONSTER: return film("monster", !!v, 2, "The Barren Region");
    case P_CHARACTER: return film("character", !!v, 2, "Dimension of Death");
    case P_OBJECT: return film("object", !!v, 2, "Dimension of Death");
    case P_MODE: return film("mode", !!v, 2, "The Frozen Reaches");
    case P_LENS:
        return have_live ? lens(part(live[EYES], .5f, .5f, 1, here)) : lens(film("eyes", 0, 1, "The Barren Region"));
    case P_BRIGHT: return have_live ? part(live[ALL], .5f, .5f, 1, here) : film("bright", 0, 1, "Realm of the Gnomes");
    case P_HEIGHT:
        return !v          ? View{}
               : have_live ? part(live[H480 + size], .5f, .5f, 1, "Close up")
                           : film("height", size, 5, "Close up");
    default: return {};
    }
}
