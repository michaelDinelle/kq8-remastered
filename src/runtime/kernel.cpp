// KERNEL32.dll: files, threads, synchronization.
#include "rt.h"
#include "pack.h"
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <vector>

void quit_game(int code);
std::vector<std::pair<std::string, struct stat>> glob_dir(const char *pat);
#define ROOT "C:\\KQ8"
static std::string cwd = ROOT;
static u32 last_error;

std::string real_path(const std::string &p) {
    static bool strict = access((game_dir + "/mask.exe").c_str(),
                                F_OK); /* it is Mask.exe; pathconf() does not know better in the simulator */
    if (!strict || !access(p.c_str(), F_OK) || p.size() <= game_dir.size()) return p;
    std::string o = p.substr(0, game_dir.size());
    size_t at = o.size();
    while (at < p.size()) {
        size_t e = p.find('/', at + 1);
        if (e == p.npos) e = p.size();
        std::string part = p.substr(at + 1, e - at - 1), full = o + "/" + part;
        if (access(full.c_str(), F_OK)) {
            bool found = false;
            if (DIR *d = opendir(o.c_str())) {
                while (dirent *i = readdir(d))
                    if (!strcasecmp(i->d_name, part.c_str())) {
                        full = o + "/" + i->d_name;
                        found = true;
                        break;
                    }
                closedir(d);
            }
            if (!found) return o + p.substr(at);
        }
        o = full;
        at = e;
    }
    return o;
}
// The guest sees the game folder as C:\KQ8.
std::string host_path(const char *g) {
    std::string s = g;
    for (char &c : s)
        if (c == '/') c = '\\';
    if (s.size() < 2 || s[1] != ':') s = (s[0] == '\\' ? std::string("C:") : cwd + "\\") + s;
    if (!strncasecmp(s.c_str(), ROOT, 6))
        s = s.substr(6);
    else
        s = s.substr(2);
    std::string o = game_dir;
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find('\\', p);
        if (e == std::string::npos) e = s.size();
        std::string part = s.substr(p, e - p);
        p = e + 1;
        while (part.size() > 1 && part.back() == ' ') part.pop_back();
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            if (o.size() > game_dir.size()) o.resize(o.rfind('/'));
            continue;
        } // never leave the game folder
        o += "/" + part;
    }
    if (size_t n = game_dir.size() + 5; !data_dir.empty() && o.size() >= n && !strcasecmp(o.substr(n - 5, 5).c_str(), "/data") &&
        (o.size() == n || o[n] == '/'))
        return data_dir + o.substr(n);
    return real_path(o);
}

struct Handle {
    enum K { None, File, Mapping, Event, Thread, Find } k;
    int fd;
    bool sig, manual;
    int suspend;
    std::vector<std::pair<std::string, struct stat>> v;
    size_t i;
    u32 fn, arg;
    Packed_ small; // a file of ours that is packed, and where its reader is
    int64_t at;
};
static std::vector<Handle *> hs{nullptr};
static u32 add(Handle *h) {
    for (u32 i = 1; i < hs.size(); i++)
        if (!hs[i]) {
            hs[i] = h;
            return i * 4 + 0x1000;
        }
    hs.push_back(h);
    return (u32)(hs.size() - 1) * 4 + 0x1000;
}
static Handle *get(u32 h) {
    u32 i = (h - 0x1000) / 4;
    return h >= 0x1000 && i < hs.size() ? hs[i] : nullptr;
}
struct View {
    u32 p;
    int fd;
    u32 n, off;
    bool wr;
    Arriving *rest; // what is still being unpacked
};
static std::vector<View> views;
void f_546a90_game(Ctx *c);
static void wait_for_view(u32 p, u32 n) {
    for (View &v : views)
        if (v.rest && p >= v.p && p - v.p < v.n) return wait_for(v.rest, p - v.p, n);
}
void decode_sound(Ctx *c) { // thiscall (where to, first sample, how many); ecx the sound. Sierra's only way from packed to real sound, a piece at a time
    u32 s = c->r[ECX], first = M32(c->r[ESP] + 8), n = std::min(M32(c->r[ESP] + 12), M32(s + 0x18) - first);
    u32 each = M32(s + 0x24) ? M16(s + 6) : M16(s + 0x10);
    if (first < M32(s + 0x18)) wait_for_view(M32(s + 0x28) + first * each, n * each);
    f_546a90_game(c);
}
static thread_local Handle *self_thread;

static void nap(u32 us) {
    Unlocked u;
    usleep(us);
}
static u32 wait_any(u32 n, u32 p, bool all, u32 ms) {
    u32 t0 = ticks();
    for (;;) {
        u32 hit = 0;
        for (u32 i = 0; i < n; i++) {
            Handle *h = get(M32(p + 4 * i));
            if (!h || h->sig) {
                hit++;
                if (!all) {
                    if (h && h->k == Handle::Event && !h->manual) h->sig = false;
                    return i;
                }
            }
        }
        if (all && hit == n) {
            for (u32 i = 0; i < n; i++)
                if (Handle *h = get(M32(p + 4 * i)))
                    if (h->k == Handle::Event && !h->manual) h->sig = false;
            return 0;
        }
        if (ms != ~0u && ticks() - t0 >= ms) return 258;
        nap(500); // ponytail: polling wait, condition variables if thread latency ever matters
    }
}
static void fill_find(Handle *h, u32 d) {
    auto &[n, st] = h->v[h->i++];
    memset(S(d), 0, 320);
    M32(d) = S_ISDIR(st.st_mode) ? 0x10 : 0x20;
    u64 t = ((u64)st.st_mtime + 11644473600ull) * 10000000ull;
    for (int k = 4; k <= 20; k += 8) M64(d + k) = t;
    M32(d + 32) = (u32)st.st_size;
    strncpy(S(d + 44), n.c_str(), 259);
}
static std::string trim(std::string s) {
    while (!s.empty() && isspace(s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && isspace(s[i])) i++;
    return s.substr(i);
}
static u32 glide_stub(const std::string &name) { // names the missing function if the game ever calls it
    static std::vector<std::string *> names;
    static int n;
    if (n >= 256) fatal("too many stubs");
    (void)names;
    logf_("note: %s is not implemented\n", name.c_str());
    n++;
    return thunk_addr([](Ctx *) { fatal("call to an unimplemented library function (see notes above)"); });
}

void init_kernel() {
    STD("GetTickCount", ()->u32 { return ticks(); });
    STD(
        "Sleep", (u32 ms) {
            Unlocked u;
            if (ms)
                usleep(ms * 1000);
            else
                sched_yield();
        });
    STD("GetLastError", ()->u32 { return last_error; });
    STD("GetProcessHeap", ()->u32 { return 1; });
    STD("HeapAlloc", (u32, u32, u32 n)->u32 { return gmalloc(n); });
    STD(
        "HeapFree", (u32, u32, u32 p)->u32 {
            gfree(p);
            return 1;
        });
    STD("GlobalLock", (u32 p)->u32 { return p; });
    STD("GlobalUnlock", (u32)->u32 { return 1; });
    STD(
        "VirtualProtect", (u32, u32, u32, u32 o)->u32 {
            if (o) M32(o) = 0x20;
            return 1;
        });
    STD(
        "GlobalMemoryStatus", (u32 p) {
            M32(p) = 32;
            M32(p + 4) = 20;
            for (int i = 8; i < 32; i += 4) M32(p + i) = 512u << 20;
        });
    STD("GetVersion", ()->u32 { return 0x0A280105; });
    STD(
        "GetCommandLineA", ()->u32 {
            static u32 s = gstrdup("Mask.exe");
            return s;
        });
    STD(
        "GetStartupInfoA", (u32 p) {
            memset(S(p), 0, 68);
            M32(p) = 68;
        });
    STD("GetModuleHandleA", (u32)->u32 { return 0x400000; });
    STD("ExitProcess", (u32 c) { quit_game(c); });
    STD("DebugBreak", () { fatal("DebugBreak"); });
    STD("OutputDebugStringA", (u32 s) { logf_("[debug] %s\n", trim(S(s)).c_str()); });
    STD("lstrlenA", (u32 s)->u32 { return s ? (u32)strlen(S(s)) : 0; });
    STD("GetCurrentProcessId", ()->u32 { return 77; });
    STD("GetCurrentThreadId", ()->u32 { return cur->fsbase; });
    // libraries: only Glide exists here; Direct3D and WinG report as missing
    STD("LoadLibraryA", (u32 n)->u32 { return !strcasecmp(S(n), "glide2x.dll") ? 0x70000000 : 0; });
    STD("FreeLibrary", (u32)->u32 { return 1; });
    STD(
        "GetProcAddress", (u32, u32 n)->u32 {
            Fn f = find_fn(S(n));
            return f ? thunk_addr(f) : glide_stub(S(n));
        });
    STD(
        "DirectDrawCreate", (u32, u32 p, u32)->u32 {
            if (p) M32(p) = 0;
            return 0x80004005;
        });
    // files
    STD(
        "CreateFileA", (u32 n, u32 acc, u32, u32, u32 disp, u32, u32)->u32 {
            if (!strncasecmp(S(n), "D:", 2)) {
                last_error = 21;
                return ~0u;
            } // GOG's build needs a CD drive to exist, not a disc: D: is an empty one
            int fl = (acc & 0x40000000) ? ((acc & 0x80000000) ? O_RDWR : O_WRONLY) : O_RDONLY;
            if (disp == 1) fl |= O_CREAT | O_EXCL;
            if (disp == 2) fl |= O_CREAT | O_TRUNC;
            if (disp == 4) fl |= O_CREAT;
            if (disp == 5) fl |= O_TRUNC;
            std::string p = host_path(S(n));
            struct stat st = {};
            int fd = !stat(p.c_str(), &st) && S_ISDIR(st.st_mode) ? -1 : -1;
            if (fl == O_RDWR || fl == O_WRONLY) unpack_here(p.c_str());
            Packed_ small = fl == O_RDONLY && !S_ISDIR(st.st_mode) ? look_packed(p.c_str()) : nullptr;
            if (!small && !S_ISDIR(st.st_mode)) fd = open(p.c_str(), fl | O_BINARY, 0644);
            if (trace) logf_("CreateFile %s -> %d\n", p.c_str(), fd);
            if (fd < 0 && !small) {
                last_error = 2;
                return ~0u;
            }
            last_error = 0;
            auto *x = new Handle{Handle::File, fd};
            if (small) soon(small, p, game_dir);
            x->small = small;
            return add(x);
        });
    STD(
        "CloseHandle", (u32 h)->u32 {
            Handle *x = get(h);
            if (!x) return 0;
            if ((x->k == Handle::File || x->k == Handle::Mapping) && x->fd >= 0) close(x->fd);
            hs[(h - 0x1000) / 4] = nullptr;
            if (x->k != Handle::Thread) delete x;
            return 1;
        });
    STD(
        "ReadFile", (u32 h, u32 b, u32 n, u32 r, u32)->u32 {
            Handle *x = get(h);
            if (!x) return 0;
            ssize_t k;
            if (x->small) {
                k = std::clamp<int64_t>(packed_size(*x->small) - x->at, 0, n);
                read_packed(*x->small, x->at, (uint8_t *)S(b), k) ? (void)(x->at += k) : (void)(k = -1);
            } else
                k = read(x->fd, S(b), n);
            if (r) M32(r) = k < 0 ? 0 : (u32)k;
            return k >= 0;
        });
    STD(
        "WriteFile", (u32 h, u32 b, u32 n, u32 r, u32)->u32 {
            Handle *x = get(h);
            if (!x) return 0;
            ssize_t k = write(x->fd, S(b), n);
            if (r) M32(r) = k < 0 ? 0 : (u32)k;
            return k == n;
        });
    STD(
        "SetFilePointer", (u32 h, u32 o, u32, u32 w)->u32 {
            Handle *x = get(h);
            if (x && x->small) return (u32)(x->at = std::max<int64_t>((s32)o + (w == SEEK_CUR ? x->at : w == SEEK_END ? packed_size(*x->small) : 0), 0));
            return x ? (u32)lseek(x->fd, (s32)o, w) : ~0u;
        });
    STD(
        "GetFileSize", (u32 h, u32 hi)->u32 {
            Handle *x = get(h);
            struct stat st;
            if (hi && x) M32(hi) = 0;
            if (x && x->small) return (u32)packed_size(*x->small);
            if (!x || fstat(x->fd, &st)) return ~0u;
            return (u32)st.st_size;
        });
    STD(
        "SetEndOfFile", (u32 h)->u32 {
            Handle *x = get(h);
            return x && !ftruncate(x->fd, lseek(x->fd, 0, SEEK_CUR));
        });
    STD("FlushFileBuffers", (u32)->u32 { return 1; });
    STD(
        "CreateFileMappingA", (u32 h, u32, u32, u32, u32, u32)->u32 {
            Handle *x = get(h);
            if (!x) return 0;
            auto *m = new Handle{Handle::Mapping, x->small ? -1 : dup(x->fd)};
            m->small = x->small;
            return add(m);
        });
    STD(
        "MapViewOfFile", (u32 h, u32 acc, u32, u32 o, u32 n)->u32 {
            Handle *x = get(h);
            struct stat st;
            if (x && x->small) { // a sound may take a moment: the game gets its place in memory at once, and wait_for_view() sees to the rest
                if (!n) n = (u32)packed_size(*x->small) - o;
                u32 p = gmalloc(n);
                bool later = is_sound(*x->small) && !o && n == packed_size(*x->small);
                if (!later) read_packed(*x->small, o, (uint8_t *)S(p), n);
                views.push_back({p, -1, n, o, false, later ? arrive(x->small, (uint8_t *)S(p)) : nullptr});
                return p;
            }
            if (!x || fstat(x->fd, &st)) return 0;
            if (!n) n = (u32)st.st_size - o;
            u32 p = gmalloc(n);
            pread(x->fd, S(p), n, o);
            views.push_back({p, dup(x->fd), n, o, (acc & 2) != 0, nullptr});
            return p;
        });
    STD(
        "UnmapViewOfFile", (u32 p)->u32 {
            for (size_t i = 0; i < views.size(); i++)
                if (views[i].p == p) {
                    View v = views[i];
                    if (v.rest) stop(v.rest);
                    if (v.wr) pwrite(v.fd, S(p), v.n, v.off);
                    if (v.fd >= 0) close(v.fd);
                    gfree(p);
                    views.erase(views.begin() + i);
                    return 1;
                }
            return 0;
        });
    STD(
        "GetFileAttributesA", (u32 n)->u32 {
            struct stat st;
            if (stat(host_path(S(n)).c_str(), &st)) {
                last_error = 2;
                return ~0u;
            }
            return S_ISDIR(st.st_mode) ? 0x10 : 0x20;
        });
    STD("SetFileAttributesA", (u32 n, u32)->u32 { return !access(host_path(S(n)).c_str(), F_OK); });
    STD(
        "DeleteFileA", (u32 n)->u32 {
            struct stat st;
            std::string p = host_path(S(n));
            return !stat(p.c_str(), &st) && !S_ISDIR(st.st_mode) && !unlink(p.c_str());
        });
    STD(
        "CopyFileA", (u32 a, u32 b, u32 ex)->u32 {
            std::string d = host_path(S(b));
            if (ex && !access(d.c_str(), F_OK)) return 0;
            if (copy_packed(host_path(S(a)).c_str(), d.c_str())) return 1;
            FILE *i = open_packed(host_path(S(a)).c_str());
            if (!i) return 0;
            FILE *o = fopen(d.c_str(), "wb");
            if (!o) {
                fclose(i);
                return 0;
            }
            char t[65536];
            size_t n;
            bool ok = true;
            while ((n = fread(t, 1, sizeof t, i))) ok &= fwrite(t, 1, n, o) == n;
            fclose(i);
            return !fclose(o) && ok;
        });
    STD("CreateDirectoryA", (u32 n, u32)->u32 { return !mkdir(host_path(S(n)).c_str(), 0755); });
    STD(
        "RemoveDirectoryA", (u32 n)->u32 {
            std::string p = host_path(S(n));
            return p != game_dir && !rmdir(p.c_str());
        });
    STD(
        "GetCurrentDirectoryA", (u32 n, u32 b)->u32 {
            if (n > cwd.size()) strcpy(S(b), cwd.c_str());
            return (u32)cwd.size();
        });
    CDECL(
        "_getcwd", (u32 b, u32 n)->u32 {
            if (!b) b = gmalloc(n < 260 ? 260 : n);
            strcpy(S(b), cwd.c_str());
            return b;
        });
    STD(
        "SetCurrentDirectoryA", (u32 p)->u32 {
            std::string h = host_path(S(p));
            struct stat st;
            if (stat(h.c_str(), &st) || !S_ISDIR(st.st_mode)) return 0;
            cwd = ROOT + h.substr(game_dir.size());
            for (char &c : cwd)
                if (c == '/') c = '\\';
            return 1;
        });
    STD(
        "FindFirstFileA", (u32 p, u32 d)->u32 {
            auto v = glob_dir(S(p));
            if (v.empty()) {
                last_error = 2;
                return ~0u;
            }
            Handle *h = new Handle{Handle::Find};
            h->v = v;
            fill_find(h, d);
            return add(h);
        });
    STD(
        "FindNextFileA", (u32 h, u32 d)->u32 {
            Handle *x = get(h);
            if (!x || x->i >= x->v.size()) {
                last_error = 18;
                return 0;
            }
            fill_find(x, d);
            return 1;
        });
    STD(
        "FindClose", (u32 h)->u32 {
            Handle *x = get(h);
            if (!x) return 0;
            hs[(h - 0x1000) / 4] = nullptr;
            delete x;
            return 1;
        });
    STD("GetDriveTypeA", (u32 p)->u32 { return p && (M8(p) | 32) == 'd' ? 5 : 3; });
    STD(
        "GetLogicalDriveStringsA", (u32 n, u32 b)->u32 {
            if (n < 9) return 9;
            memcpy(S(b), "C:\\\0D:\\\0", 9);
            return 8;
        });
    STD(
        "GetVolumeInformationA", (u32, u32 v, u32 vn, u32 ser, u32 mx, u32 fl, u32 fs, u32 fn)->u32 {
            if (v && vn) strncpy(S(v), "KQMOE", vn);
            if (ser) M32(ser) = 1;
            if (mx) M32(mx) = 255;
            if (fl) M32(fl) = 0;
            if (fs && fn) strncpy(S(fs), "CDFS", fn);
            return 1;
        });
    STD(
        "GetDiskFreeSpaceA", (u32, u32 a, u32 b, u32 c, u32 d)->u32 {
            M32(a) = 8;
            M32(b) = 512;
            M32(c) = 262144;
            M32(d) = 524288;
            return 1;
        });
    STD(
        "GetPrivateProfileStringA", (u32 sec, u32 key, u32 def, u32 buf, u32 n, u32 file)->u32 {
            std::string r = def ? S(def) : "";
            bool in = false;
            char l[1024];
            if (FILE *f = fopen(host_path(S(file)).c_str(), "r")) {
                while (fgets(l, sizeof l, f)) {
                    std::string s = trim(l);
                    if (s[0] == '[')
                        in = !strcasecmp(s.c_str(), ("[" + std::string(S(sec)) + "]").c_str());
                    else if (in) {
                        size_t e = s.find('=');
                        if (e != std::string::npos && !strcasecmp(trim(s.substr(0, e)).c_str(), S(key))) {
                            r = trim(s.substr(e + 1));
                            break;
                        }
                    }
                }
                fclose(f);
            }
            if (!n) return 0;
            strncpy(S(buf), r.c_str(), n - 1);
            M8(buf + n - 1) = 0;
            return (u32)strlen(S(buf));
        });
    // threads
    STD(
        "CreateThread", (u32, u32, u32 fn, u32 arg, u32 fl, u32 id)->u32 {
            Handle *h = new Handle{Handle::Thread};
            h->fn = fn;
            h->arg = arg;
            h->suspend = fl & 4 ? 1 : 0;
            if (id) M32(id) = 99;
            pthread_t t;
            pthread_create(
                &t, 0,
                [](void *p) -> void * {
                    Handle *h = (Handle *)p;
                    self_thread = h;
                    for (;;) {
                        gil_lock();
                        bool go = !h->suspend;
                        gil_unlock();
                        if (go) break;
                        usleep(500);
                    }
                    run_guest_thread(h->fn, h->arg);
                    h->sig = true;
                    return 0;
                },
                h);
            pthread_detach(t);
            return add(h);
        });
    STD(
        "ResumeThread", (u32 h)->u32 {
            Handle *x = get(h);
            return x && x->suspend ? x->suspend-- : 0;
        });
    STD(
        "SuspendThread", (u32 h)->u32 {
            logf_("SuspendThread %x ignored\n", h);
            return 0;
        });
    STD("SetThreadPriority", (u32, u32)->u32 { return 1; });
    STD(
        "CreateEventA", (u32, u32 man, u32 init, u32)->u32 {
            Handle *h = new Handle{Handle::Event};
            h->manual = man;
            h->sig = init;
            return add(h);
        });
    STD(
        "SetEvent", (u32 h)->u32 {
            if (Handle *x = get(h)) x->sig = true;
            return 1;
        });
    STD(
        "ResetEvent", (u32 h)->u32 {
            if (Handle *x = get(h)) x->sig = false;
            return 1;
        });
    STD(
        "WaitForSingleObject", (u32 h, u32 ms)->u32 {
            u32 p = gmalloc(4);
            M32(p) = h;
            u32 r = wait_any(1, p, false, ms);
            gfree(p);
            return r;
        });
    STD("WaitForMultipleObjects", (u32 n, u32 p, u32 all, u32 ms)->u32 { return wait_any(n, p, all, ms); });
    STD("InitializeCriticalSection", (u32 p) { memset(S(p), 0, 24); });
    STD("DeleteCriticalSection", (u32){});
    STD(
        "EnterCriticalSection", (u32 p) {
            while (M32(p + 12) && M32(p + 12) != cur->fsbase) nap(100);
            M32(p + 12) = cur->fsbase;
            M32(p + 8)++;
        });
    STD(
        "LeaveCriticalSection", (u32 p) {
            if (M32(p + 8) && !--M32(p + 8)) {
                M32(p + 12) = 0;
                gil_yield();
            }
        });
}
