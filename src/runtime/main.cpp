// Loads Mask.exe's image into guest memory and starts the translated code.
#include "rt.h"
#include "pack.h"
#include "video.h"
#include <SDL3/SDL.h>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
#include <stdarg.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <vector>
#include <time.h>
#include <SDL3/SDL_main.h>

thread_local Ctx *cur;
bool trace;
std::string game_dir, data_dir;

static Fn *code_map;
#define THUNKS 0xFE000000u
static std::vector<Fn> thunks;
static std::map<Fn, u32> thunk_of;

static std::string log_file; // in the app: what the game reports, kept next to the saves
void logf_(const char *fmt, ...) {
    static bool fresh = true;
    if (fresh && !log_file.empty()) {
        time_t t = time(nullptr);
        char s[16];
        strftime(s, 16, "%H:%M:%S ", localtime(&t));
        fputs(s, stderr);
    }
    va_list a;
    va_start(a, fmt);
    vfprintf(stderr, fmt, a);
    va_end(a);
    fresh = *fmt && fmt[strlen(fmt) - 1] == '\n';
}
[[noreturn]] static void died(int code) { // a crash keeps its log under a name of its own
    fflush(nullptr);
    if (!log_file.empty()) {
        time_t t = time(nullptr);
        char s[40];
        strftime(s, 40, "crash %Y-%m-%d %H.%M.%S.txt", localtime(&t));
        rename(log_file.c_str(), (log_file.substr(0, log_file.rfind('/') + 1) + s).c_str());
    }
    _exit(code);
}
static void backtrace_guest() {
    print_backtrace(stderr);
    if (!cur) return;
    static const char *n[] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
    for (int i = 0; i < 8; i++) fprintf(stderr, "%s=%08x ", n[i], cur->r[i]);
    fprintf(stderr, "\nguest stack:");
    u32 sp = cur->r[ESP];
    for (int i = 0, k = 0; i < 2000 && k < 40; i++) {
        u32 v = M32(sp + i * 4);
        // return addresses follow a call instruction
        if (v > TEXT_LO + 7 && v < TEXT_HI &&
            (M8(v - 5) == 0xe8 || M8(v - 6) == 0xff || M8(v - 3) == 0xff || M8(v - 2) == 0xff)) {
            fprintf(stderr, " %x", v);
            k++;
        }
    }
    fprintf(stderr, "\n");
}
void fatal(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    fprintf(stderr, "FATAL: ");
    vfprintf(stderr, fmt, a);
    fprintf(stderr, "\n");
    va_end(a);
    backtrace_guest();
    died(3);
}
void bad_insn(Ctx *c, u32 addr) { fatal("untranslated or invalid instruction at %#x", addr); }

void clobbered(Ctx *c, u32 ret, u32 b, u32 p, u32 s, u32 d) {
    static std::map<u32, int> seen;
    if (seen[ret]++) return;
    logf_("call before %x changed registers: ebx %x>%x ebp %x>%x esi %x>%x edi %x>%x\n", ret, b, c->r[3], p, c->r[5], s,
          c->r[6], d, c->r[7]);
}
void call_addr(Ctx *c, u32 a) {
    if (a - TEXT_LO < TEXT_HI - TEXT_LO) {
        if (Fn f = code_map[a - TEXT_LO]) return f(c);
    } else if (a >= THUNKS && (a - THUNKS) / 16 < thunks.size())
        return thunks[(a - THUNKS) / 16](c);
    fatal("call to unknown address %#x", a);
}
u32 thunk_addr(Fn f) {
    auto it = thunk_of.find(f);
    if (it != thunk_of.end()) return it->second;
    thunks.push_back(f);
    return thunk_of[f] = THUNKS + (u32)(thunks.size() - 1) * 16;
}
u32 guest_call(u32 fn, std::initializer_list<u32> args) {
    Ctx *c = cur;
    u32 save[8];
    memcpy(save, c->r, sizeof save);
    c->r[ESP] -= 4 * (u32)args.size();
    u32 p = c->r[ESP];
    for (u32 v : args) {
        M32(p) = v;
        p += 4;
    }
    c->r[ESP] -= 4;
    M32(c->r[ESP]) = 0xDEAD;
    call_addr(c, fn);
    u32 r = c->r[EAX];
    memcpy(c->r, save, sizeof save);
    return r;
}

// --- registry ---
static std::map<std::string, Fn> &registry() {
    static std::map<std::string, Fn> m;
    return m;
}
void reg(const char *name, Fn f) { registry()[name] = f; }
Fn find_fn(const std::string &n) {
    auto i = registry().find(n);
    return i == registry().end() ? nullptr : i->second;
}
static Fn real_fn[320];
template <int I> static void traced(Ctx *c) {
    u32 sp = c->r[ESP];
    if (!real_fn[I]) fatal("Windows function not implemented: %s (from %#x)", import_table[I].name, M32(sp));
    if (trace)
        logf_("%s(%x,%x,%x,%x) from %x", import_table[I].name, M32(sp + 4), M32(sp + 8), M32(sp + 12), M32(sp + 16),
              M32(sp));
    real_fn[I](c);
    if (trace) logf_(" %s = %x\n", import_table[I].name, c->r[EAX]);
}
template <int... I> static void fill_traced(Fn *t, std::integer_sequence<int, I...>) { ((t[I] = traced<I>), ...); }

// --- heap: size classes, four per doubling; blocks are reused, never returned ---
static u32 heap_top = 0x20000000;
static u32 free_list[128], free_last[128];
static std::mutex heap_mx;
static int size_class(u32 &n) {
    n = (n + 15) & ~15u;
    if (n < 64) n = 64;
    int e = 31 - __builtin_clz(n);
    u32 q = 1u << (e - 2);
    u32 k = (n - (1u << e) + q - 1) / q;
    n = (1u << e) + k * q;
    return (e * 4 + k);
}
u32 gmalloc(u32 want) {
    std::lock_guard l(heap_mx);
    if (want > 0x40000000) return 0;
    u32 n = want;
    int k = size_class(n);
    u32 p = free_list[k];
    if (p) {
        if (!(free_list[k] = M32(p))) free_last[k] = 0;
    } else {
        p = heap_top + 16;
        if (p + n > SDL_min(MEMORY, 0xF0000000ull) || p + n < p) fatal("out of guest memory");
        heap_top += n + 16;
    }
    M32(p - 16) = want;
    M32(p - 12) = k;
    M32(p - 8) = 0xA110C8ED;
    memset(&M8(p), 0, n);
    return p;
}
void gfree(u32 p) {
    if (!p) return;
    std::lock_guard l(heap_mx);
    if (M32(p - 8) != 0xA110C8ED) {
        logf_("bad free %x\n", p);
        return;
    }
    int k = M32(p - 12);
    M32(p - 8) = 0;
    M32(p) = 0;
    (free_last[k] ? M32(free_last[k]) : free_list[k]) = p;
    free_last[k] = p; // last in line: the game takes the same address for the same object
}
u32 gsize(u32 p) { return M32(p - 16); }
u32 gstrdup(const char *s) {
    u32 n = (u32)strlen(s) + 1, p = gmalloc(n);
    memcpy(&M8(p), s, n);
    return p;
}

// --- fair lock ---
static std::mutex gm;
static std::condition_variable gcv;
static u64 next_ticket, serving;
static std::atomic<int> waiting;
void gil_lock() {
    std::unique_lock l(gm);
    u64 t = next_ticket++;
    waiting++;
    gcv.wait(l, [&] { return serving == t; });
    waiting--;
}
void gil_unlock() {
    {
        std::lock_guard l(gm);
        serving++;
    }
    gcv.notify_all();
}
void gil_yield() {
    if (waiting.load(std::memory_order_relaxed)) {
        gil_unlock();
        gil_lock();
    }
}

static void setup_thread(Ctx &c) {
    u32 size = 0x100000, st = gmalloc(size), tib = gmalloc(4096);
    c = {};
    c.fcw = 0x27f;
    c.fsbase = tib;
    c.r[ESP] = st + size - 256;
    M32(tib) = 0xffffffff;
    M32(tib + 4) = st + size;
    M32(tib + 8) = st;
    M32(tib + 0x18) = tib;
    cur = &c;
}
void run_guest_thread(u32 fn, u32 arg) {
    Ctx c;
    gil_lock();
    setup_thread(c);
    guest_call(fn, {arg});
    gil_unlock();
    cur = nullptr;
}
std::atomic<bool> skipping;
static std::atomic<u32> skipped;
void skip_ahead(u32 ms) { skipped += ms; }
std::atomic<u32> film_clock; // stands still while a film for the previews is taken
u32 ticks() {
    if (u32 t = film_clock) return t;
    static u64 t0 = SDL_GetTicksNS();
    return (u32)((SDL_GetTicksNS() - t0) / 1000000) + 100000 + skipped;
}
double load80(u32 a) {
    u64 m = M64(a);
    u16 se = M16(a + 8);
    int e = se & 0x7fff;
    double v = (!e && !m) ? 0 : ldexp((double)m, e - 16383 - 63);
    return se & 0x8000 ? -v : v;
}
void store80(u32 a, double v) {
    int e = 0;
    double m = frexp(fabs(v), &e);
    M64(a) = v ? (u64)ldexp(m, 64) : 0;
    M16(a + 8) = (v ? e - 1 + 16383 : 0) | (signbit(v) ? 0x8000 : 0);
}
static void on_crash(int kind, uint64_t address) {
    fprintf(stderr, "crash: %#x, guest address %#llx\n", kind, (unsigned long long)(address - MB));
    backtrace_guest();
    died(4);
}

void list_ahead(const std::string &root);
// What every start reads, one file of each block: the other cores unpack them while the window opens.
static const char *const first_files[] = {
    "Mask.exe", "Maskstrt.bmp", "GAME/Resource/console1.pft", "GAME/Resource/kqGuiTag.TTAG", "GAME/Resource/black.ppl", "GAME/English/500.MSG",
    "GAME/Kq/KqGui.kq", "GAME/8Gui/Menus.ppl", "GAME/8Gui/Main18.pbm", "GAME/8Gui/Cursgui.pba", "GAME/8Gui/45-line.pbm", "GAME/8Gui/gm_win2.pbm",
    "GAME/8Gui/27.pft", "GAME/8Gui/20.pft", "GAME/8Gui/Mskcur.pba", "GAME/Sound/THEME.AUD"};
static void load_image(const char *path) {
    FILE *f = open_packed(path);
    if (!f) fatal("cannot open %s", path);
    std::vector<u8> d;
    fseek(f, 0, SEEK_END);
    d.resize(ftell(f));
    rewind(f);
    fread(d.data(), 1, d.size(), f);
    fclose(f);
    auto r32 = [&](u32 o) {
        u32 v;
        memcpy(&v, &d[o], 4);
        return v;
    };
    u32 pe = r32(0x3c), nsec = r32(pe + 6) & 0xffff, opt = r32(pe + 20) & 0xffff;
    memcpy(&M8(0x400000), d.data(), 0x400);
    for (u32 i = 0; i < nsec; i++) {
        u32 h = pe + 24 + opt + i * 40, va = r32(h + 12), raw = r32(h + 16), off = r32(h + 20);
        memcpy(&M8(0x400000 + va), &d[off], raw);
    }
}

// The game writes next to its own files: settings, saves, and each world as it is unpacked. An app must not change, so
// on the first start it copies its files to the Library folder (sharing the disk space when it can); the big archives
// are only read, and stay inside.
static std::string app_is; // which app this is, if the folder has to learn from it
static std::string home() {
    const char *base = SDL_GetBasePath(), *user = getenv("KQ_HOME");
    std::string in = base ? base : "", h = user ? user : own_folder(), part = h + ".new";
    for (char &c : in)
        if (c == '\\') c = '/';
    if (access((in + "game/Mask.exe").c_str(), R_OK))
        fatal("the game's files are missing from the app (or run: kq8 GAMEFOLDER)");
    if (access((h + "/Mask.exe").c_str(), R_OK)) {
        remove_folder(part); // an earlier start that did not finish
        if (!copy_folder(in + "game", part)) fatal("cannot copy the game to %s: %s", h.c_str(), strerror(errno));
        if (rename(part.c_str(), h.c_str())) fatal("cannot create %s: %s", h.c_str(), strerror(errno));
    }
#if TARGET_OS_IPHONE // saved games are where the Files app shows them, so they can come from a Mac and go back
    std::string save = h + "/save", docs = std::string(getenv("HOME")) + "/Documents/Saved Games";
    mkdir(docs.c_str(), 0755);
    if (struct stat t; lstat(save.c_str(), &t) || !S_ISLNK(t.st_mode)) {
        if (DIR *d = opendir(save.c_str())) {
            while (dirent *e = readdir(d))
                if (*e->d_name != '.') rename((save + "/" + e->d_name).c_str(), (docs + "/" + e->d_name).c_str());
            closedir(d);
        }
        rmdir(save.c_str());
        if (symlink("../../../Documents/Saved Games", save.c_str()))
            logf_("saved games stay inside: %s\n", strerror(errno));
    }
#endif
    for (const char *film : {"W32opn_1", "W32mdl_1", "W32ndg_1"}) // the old films: they play from the app, and folders from before still hold them
        if (!access((in + "films/" + film + ".mp4").c_str(), R_OK)) unlink((h + "/" + film + ".dll").c_str());
    packed_store = in + "data/small.store";
    if (!link_folder(in + "data", h + "/data")) data_dir = in + "data"; // every start: the app may have moved
    struct stat st = {};
    stat(packed_store.c_str(), &st);
    app_is = in + " " + std::to_string(st.st_size) + " " + std::to_string(st.st_mtime);
    std::string was;
    std::getline(std::ifstream(h + "/renewed"), was);
    if (was == app_is) {
        app_is.clear(); // the folder has seen this app before
    } else {
        renew_folder(in + "game", h);
        if (!copy_folder(in + "art", h)) logf_("cannot copy the new pictures\n"); // so an older folder gets them too
    }
    if (std::string done = h + "/effects-on";
        access(done.c_str(),
               F_OK)) { // once: folders from before keep Sierra's light and shadow off; later it is the player's choice
        std::string o;
        if (FILE *f = fopen((h + "/Options.cs").c_str(), "rb")) {
            char b[4096];
            o.assign(b, fread(b, 1, sizeof b, f));
            fclose(f);
        }
        for (auto [name, on] : {std::pair{"setShadowMask ", "15"}, {"useDynamicLighting ", "1"}})
            if (size_t i = o.find(name); i != o.npos)
                i += strlen(name), o.replace(i, strspn(o.c_str() + i, "0123456789"), on);
        if (FILE *f = o.empty() ? nullptr : fopen((h + "/Options.cs").c_str(), "wb")) {
            fwrite(o.data(), 1, o.size(), f);
            fclose(f);
            if (FILE *d = fopen(done.c_str(), "w")) fclose(d);
        }
    }
    // opened from the Finder nobody sees what the game reports: keep it, and that of the time before, next to the saves
    log_file = h + "/log.txt";
    rename(log_file.c_str(), (h + "/log-before.txt").c_str());
    if (!freopen(log_file.c_str(), "w", stderr)) log_file.clear();
    setvbuf(stderr, nullptr, _IOLBF, 0);
    setenv("KQ_WATCH", "1", 0);
    time_t t = time(nullptr);
    logf_("started %s", ctime(&t));
    logf_("built " __DATE__ " " __TIME__ "\n");
    return h;
}

int main(int argc, char **argv) {
#if TARGET_OS_IPHONE // nobody sees stderr there: until home() opens the log, keep it aside
    freopen((std::string(getenv("HOME")) + "/tmp/start.txt").c_str(), "w", stderr);
    setvbuf(stderr, nullptr, _IONBF, 0);
#endif
    wake_up();
    std::string where = argc > 1 ? argv[1] : home();
    if (game_dir = full_path(where); game_dir.empty() || chdir(game_dir.c_str())) {
        fprintf(stderr, "no such folder: %s\n", where.c_str());
        return 1;
    }
    trace = getenv("KQ_TRACE");
    if (!map_memory((void *)MB, MEMORY)) fatal("no memory for the game at %p", (void *)MB);
    watch_crashes(on_crash);
    if (packed_store.empty()) packed_store = game_dir + "/data/small.store";
    if (!app_is.empty()) std::thread([] { // what an older version copied out of the archives of the worlds
        for (auto &e : std::filesystem::directory_iterator(packed_store.substr(0, packed_store.rfind('/')), std::filesystem::directory_options::skip_permission_denied))
            if (e.is_directory()) {
                std::string world = real_path(game_dir + "/" + e.path().filename().string());
                shrink_folder(world), renew_folder(e.path().string(), world);
            }
        std::ofstream(game_dir + "/renewed") << app_is << "\n";
    }).detach();
#ifdef __APPLE__
    list_ahead(game_dir);
#endif
    for (const char *f : first_files) fetch(game_dir + "/" + f);
    auto image = std::async(std::launch::async, [] { load_image((game_dir + "/Mask.exe").c_str()); });
    video_wake(); // takes as long as all the rest, and only this thread may do it
    image.get();
    // How near two edges of the ground must be to be one, under a shadow. Sierra asked for less than the numbers can
    // hold there, so shadows vanished now and then.
    F32(0x5aff8c) = F32(0x5aff90) = F32(0x5aff84) = .1f;
    code_map = (Fn *)calloc(TEXT_HI - TEXT_LO, sizeof(Fn));
    for (const CodeEntry *e = code_table; e->a; e++) code_map[e->a - TEXT_LO] = e->f;
    init_crt();
    init_kernel();
    init_user();
    init_glide();
    init_sound();
    init_movie();
    static Fn tr[320];
    fill_traced(tr, std::make_integer_sequence<int, 320>());
    for (int i = 0; i < import_count; i++) {
        const char *n = strchr(import_table[i].name, '!') + 1;
        if (!strncmp(import_table[i].name, "DSOUND", 6)) n = "DirectSoundCreate";
        real_fn[i] = find_fn(n);
        import_fn[i] = trace || !real_fn[i] ? tr[i] : real_fn[i];
        M32(import_table[i].iat) = thunk_addr(import_fn[i]);
        if (!strcmp(n, "_adjust_fdiv")) M32(import_table[i].iat) = gmalloc(4);
    }
    static Ctx c;
    gil_lock();
    setup_thread(c);
    guest_call(0x576490, {});
    return 0;
}
// A WinMM timer: calls back on its own thread, like Windows does.
void timer_thread(std::atomic<bool> &stop, u32 ms, u32 fn, u32 user, u32 id, bool periodic) {
    Ctx c;
    gil_lock();
    setup_thread(c);
    gil_unlock();
    u32 next = ticks();
    do {
        next += ms;
        if ((s32)(ticks() - next) > (s32)ms) next = ticks(); // far behind: do not catch up
        for (s32 left; !stop && (left = next - ticks()) > 0;) usleep(skipping ? 200 : left > 5 ? 5000 : left * 1000);
        gil_lock();
        if (!stop) guest_call(fn, {id, 0, user, 0, 0});
        gil_unlock();
    } while (periodic && !stop);
    cur = nullptr;
}
