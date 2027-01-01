// MSVCRT.dll functions used by the game.
#include "rt.h"
#include "pack.h"
#include <algorithm>
#include <ctype.h>
#ifndef _WIN32
#include <fnmatch.h>
#endif
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>
#include <map>
#include <atomic>
#include <deque>
#include <future>
#include <thread>

std::string gformat(const char *f, u32 ap) {
    std::string out;
    char buf[512];
    for (; *f; f++) {
        if (*f != '%') {
            out += *f;
            continue;
        }
        std::string spec = "%";
        f++;
        while (*f && strchr("-+ #0", *f)) spec += *f++;
        for (int k = 0; k < 2; k++) {
            if (*f == '*') {
                spec += std::to_string((s32)M32(ap));
                ap += 4;
                f++;
            } else
                while (isdigit(*f)) spec += *f++;
            if (k == 0 && *f == '.')
                spec += *f++;
            else
                break;
        }
        bool i64 = false, sh = false;
        while (*f == 'l' || *f == 'h' || *f == 'L' || *f == 'I') {
            if (*f == 'h') sh = true;
            if (!strncmp(f, "I64", 3)) {
                i64 = true;
                f += 2;
            }
            f++;
        }
        switch (*f) {
        case '%': out += '%'; break;
        case 'd':
        case 'i': {
            s64 v = i64 ? (s64)M64(ap) : sh ? (s16)M16(ap) : (s32)M32(ap);
            ap += i64 ? 8 : 4;
            snprintf(buf, sizeof buf, (spec + "lld").c_str(), v);
            out += buf;
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'o': {
            u64 v = i64 ? M64(ap) : sh ? M16(ap) : M32(ap);
            ap += i64 ? 8 : 4;
            snprintf(buf, sizeof buf, (spec + "ll" + *f).c_str(), v);
            out += buf;
            break;
        }
        case 'p':
            snprintf(buf, sizeof buf, "%08X", M32(ap));
            ap += 4;
            out += buf;
            break;
        case 'c':
            snprintf(buf, sizeof buf, (spec + "c").c_str(), (int)M32(ap));
            ap += 4;
            out += buf;
            break;
        case 's': {
            u32 p = M32(ap);
            ap += 4;
            const char *s = p ? S(p) : "(null)";
            std::vector<char> b(strlen(s) + 1024);
            snprintf(b.data(), b.size(), (spec + "s").c_str(), s);
            out += b.data();
            break;
        }
        case 'e':
        case 'E':
        case 'f':
        case 'g':
        case 'G': {
            double v = F64(ap);
            ap += 8;
            snprintf(buf, sizeof buf, (spec + *f).c_str(), v);
            out += buf;
            break;
        }
        case 0: return out;
        default: out += *f;
        }
    }
    return out;
}
static u32 varargs(int fixed) { return cur->r[ESP] + 4 + 4 * fixed; }

static int gscanf(const char *s, const char *f, u32 ap) {
    int n = 0;
    const char *s0 = s;
    while (*f) {
        if (isspace(*f)) {
            while (isspace(*f)) f++;
            while (isspace(*s)) s++;
            continue;
        }
        if (*f != '%') {
            if (*s != *f) return n;
            s++;
            f++;
            continue;
        }
        std::string sp = "%";
        f++;
        bool skip = false, sh = false, lng = false;
        if (*f == '*') {
            skip = true;
            f++;
        }
        while (isdigit(*f)) sp += *f++;
        while (*f == 'l' || *f == 'h' || *f == 'L') {
            if (*f == 'h')
                sh = true;
            else
                lng = true;
            f++;
        }
        char t = *f++;
        if (t == '%') {
            if (*s != '%') return n;
            s++;
            continue;
        }
        if (t == 'n') {
            M32(M32(ap)) = (u32)(s - s0);
            ap += 4;
            continue;
        }
        if (t == '[') {
            sp += '[';
            if (*f == '^') sp += *f++;
            if (*f == ']') sp += *f++;
            while (*f && *f != ']') sp += *f++;
            if (*f) f++;
            sp += ']';
        }
        int used = 0, r;
        static char buf[65536];
        s32 iv = 0;
        float fv = 0;
        double dv = 0;
        if (strchr("eEfgG", t))
            r = sscanf(s, (sp + "lf%n").c_str(), &dv, &used), fv = (float)dv;
        else if (t == 's' || t == '[' || t == 'c') {
            memset(buf, 0, 256);
            if (t != '[') sp += t;
            r = sscanf(s, (sp + "%n").c_str(), buf, &used);
        } else
            r = sscanf(s, (sp + t + "%n").c_str(), &iv, &used);
        if (r < 1) return n ? n : (*s ? 0 : -1);
        s += used;
        if (skip) continue;
        u32 d = M32(ap);
        ap += 4;
        n++;
        if (strchr("eEfgG", t)) {
            if (lng)
                F64(d) = dv;
            else
                F32(d) = fv;
        } else if (t == 'c')
            memcpy(S(d), buf, used);
        else if (t == 's' || t == '[')
            strcpy(S(d), buf);
        else if (sh)
            M16(d) = iv;
        else
            M32(d) = iv;
    }
    return n;
}

struct GFile {
    FILE *f;
    bool text;
};
static std::vector<GFile> files;
#define FBASE 0xF8000000u
static GFile *gf(u32 h) {
    u32 i = (h - FBASE) / 32;
    return h >= FBASE && i < files.size() && files[i].f ? &files[i] : nullptr;
}
void f_49c030_game(Ctx *c);
void explode(Ctx *c) { // PKWARE's: ecx and edx read and write with the two files that the second argument points to. 0: all went well
    u32 files = M32(c->r[ESP] + 8);
    GFile *in = gf(M32(files)), *out = gf(M32(files + 4));
    if (!in || !out || !copy_ticket(in->f, out->f)) return f_49c030_game(c);
    c->r[EAX] = 0;
    c->r[ESP] += 12;
}
static u32 strtok_pos;
static u32 off(u32 base, const char *p, const char *b) { return p ? base + (u32)(p - b) : 0; }
struct Find {
    std::vector<std::pair<std::string, struct stat>> v;
    size_t i = 0;
};
static std::vector<Find> finds;
static bool find_next(u32 h, u32 out) {
    Find &f = finds[h - 1];
    if (f.i >= f.v.size()) return false;
    auto &[n, st] = f.v[f.i++];
    M32(out) = S_ISDIR(st.st_mode) ? 0x10 : 0x20;
    M32(out + 4) = M32(out + 8) = M32(out + 12) = (u32)st.st_mtime;
    M32(out + 16) = (u32)st.st_size;
    strncpy(S(out + 20), n.c_str(), 259);
    return true;
}
// At every start the game lists all its folders, twice, and wants the real size of each of its 6000 files. While the window opens, the other
// cores find that out. Only for the folders it never writes to.
using Files = std::vector<std::pair<std::string, struct stat>>;
struct Folder {
    Files files;
    s64 changed;
};
static std::map<std::string, Folder> listed;
static std::shared_future<void> listing;
static s64 changed(const std::string &d) {
    struct stat st;
#ifdef __APPLE__
    return stat(d.c_str(), &st) ? -1 : st.st_mtimespec.tv_sec * 1000000000ll + st.st_mtimespec.tv_nsec;
#else
    return stat(d.c_str(), &st) ? -1 : st.st_mtime;
#endif
}
static std::string plain(std::string d) { // the same folder by another name
    for (size_t i; (i = d.find("/./")) != d.npos;) d.erase(i, 2);
    for (char &c : d) c = (char)tolower(c);
    return d;
}
using Found = std::vector<std::pair<std::string, Files::value_type *>>; // where each lies
static void look_at(const Found &all, int team) { // sizes and dates; a name becomes empty if nothing is there
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (size_t k; (k = next++) < all.size();) {
            auto &[path, file] = all[k];
            if (stat(path.c_str(), &file->second)) file->first.clear();
            else file->second.st_size = size_packed(path.c_str(), file->second.st_size);
        }
    };
    std::vector<std::thread> others;
    while (--team > 0) others.emplace_back(work);
    work();
    for (auto &t : others) t.join();
}
static void tidy(Files &v) {
    std::erase_if(v, [](auto &f) { return f.first.empty(); });
    std::sort(v.begin(), v.end(), [](auto &a, auto &b) { return strcasecmp(a.first.c_str(), b.first.c_str()) < 0; });
}
void list_ahead(const std::string &root) {
    listing = std::async(std::launch::async, [root] {
        std::vector<std::string> folders{root + "/GAME", root + "/data"};
        std::deque<Folder> there;
        Found all;
        for (size_t i = 0; i < folders.size(); i++) {
            Folder &f = there.emplace_back(Folder{{}, changed(folders[i])});
            DIR *dir = opendir(folders[i].c_str());
            while (dirent *e = dir ? readdir(dir) : nullptr) {
                if (!strcmp(e->d_name, ".DS_Store")) continue;
                f.files.push_back({e->d_name, {}});
#ifdef __APPLE__
                if (e->d_type == DT_DIR && *e->d_name != '.') folders.push_back(folders[i] + "/" + e->d_name);
#endif
            }
            if (dir) closedir(dir);
            for (auto &file : f.files) all.push_back({folders[i] + "/" + file.first, &file});
        }
        look_at(all, 3); // more would be in the way of the window
        for (size_t i = 0; i < folders.size(); i++) tidy(there[i].files), listed[plain(folders[i])] = std::move(there[i]);
    }).share();
}
Files glob_dir(const char *pat) {
    std::string p = host_path(pat);
    size_t k = p.rfind('/');
    std::string d = p.substr(0, k), g = p.substr(k + 1);
    if (g == "*.*") g = "*";
    if (std::string n = plain(d); g == "*" && listing.valid() && (n.find("/game/", game_dir.size()) == game_dir.size() || n.find("/data/", game_dir.size()) == game_dir.size())) {
        listing.wait();
        if (auto i = listed.find(n); i != listed.end() && i->second.changed == changed(d)) return i->second.files;
    }
    Files v;
    if (DIR *dir = opendir(d.c_str())) {
        while (dirent *e = readdir(dir))
            if (strcmp(e->d_name, ".DS_Store") && !fnmatch(g.c_str(), e->d_name, FNM_CASEFOLD)) v.push_back({e->d_name, {}});
        closedir(dir);
    }
    Found all;
    for (auto &f : v) all.push_back({d + "/" + f.first, &f});
    look_at(all, v.size() > 48 ? 8 : 1);
    tidy(v);
    return v;
}

// The game keeps lists in the order of their names and sorts them again after every name it adds: what stood in order the last time still does.
static void sort_names(u32 b, u32 n, u32 w, u32 f) {
    static std::map<u32, std::vector<u32>> before;
    std::vector<u32> key(n), at(n);
    for (u32 i = 0; i < n; i++) key[i] = f == 0x452e90 ? M32(b + i * w) : M32(M32(b + i * w)), at[i] = i;
    auto less = [&, how = f == 0x452e90 ? strcmp : strcasecmp](u32 x, u32 y) { return how(S(key[x]), S(key[y])) < 0; };
    auto &old = before[f];
    u32 done = old.size() < n && std::equal(old.begin(), old.end(), key.begin()) ? (u32)old.size() : 0;
    std::stable_sort(at.begin() + done, at.end(), less);
    std::vector<u32> more(at.begin() + done, at.end());
    at.resize(done);
    if (more.size() * 16 < done) {
        auto i = at.begin();
        for (u32 x : more) i = at.insert(std::upper_bound(i, at.end(), x, less), x) + 1;
    } else {
        std::vector<u32> both;
        std::merge(at.begin(), at.end(), more.begin(), more.end(), std::back_inserter(both), less);
        at.swap(both);
    }
    u32 from = 0;
    while (from < n && at[from] == from) from++;
    std::vector<u8> was((u8 *)S(b + from * w), (u8 *)S(b + from * w) + (n - from) * w);
    old.resize(n);
    for (u32 i = 0; i < n; i++) {
        old[i] = key[at[i]];
        if (i >= from) memcpy(S(b + i * w), &was[(at[i] - from) * w], w);
    }
}
static u32 type_name(u32 td) { // type_info::name(): "class Outer::Inner", cached in the descriptor like the original
    if (M32(td + 4)) return M32(td + 4);
    std::string m = S(td + 8), r = m;
    if (m.size() > 6 && m[0] == '.' && m[1] == '?' && m[2] == 'A' && m.find('$') == std::string::npos) {
        std::string body = m.substr(4, m.size() - 6), q;
        size_t p = 0;
        while (p <= body.size()) {
            size_t e = body.find('@', p);
            if (e == std::string::npos) e = body.size();
            std::string part = body.substr(p, e - p);
            q = q.empty() ? part : part + "::" + q;
            p = e + 1;
        }
        r = (m[3] == 'U' ? "struct " : "class ") + q;
    }
    return M32(td + 4) = gstrdup(r.c_str());
}
static u32 dyn_cast(u32 p, u32, u32, u32 dst, u32) {
    if (!p) return 0;
    u32 col = M32(M32(p) - 4), chd = M32(col + 16), base = p - M32(col + 4), n = M32(chd + 8), arr = M32(chd + 12);
    for (u32 i = 0; i < n; i++) {
        u32 b = M32(arr + 4 * i);
        if (M32(b) != dst && strcmp(S(M32(b) + 8), S(dst + 8))) continue;
        s32 pd = M32(b + 12);
        u32 r = base + M32(b + 8);
        if (pd >= 0) r += pd + M32(M32(base + pd) + M32(b + 16));
        return r;
    }
    return 0;
}
void record_end();
void quit_game(int code) {
    record_end();
    fflush(nullptr);
    _exit(code);
}

void init_crt() {
    CDECL("malloc", (u32 n)->u32 { return gmalloc(n); });
    CDECL("??2@YAPAXI@Z", (u32 n)->u32 { return gmalloc(n); });
    CDECL("free", (u32 p) { gfree(p); });
    CDECL("??3@YAXPAX@Z", (u32 p) { gfree(p); });
    CDECL(
        "realloc", (u32 p, u32 n)->u32 {
            if (!p) return gmalloc(n);
            if (!n) {
                gfree(p);
                return 0;
            }
            u32 q = gmalloc(n), o = gsize(p);
            memcpy(&M8(q), &M8(p), o < n ? o : n);
            gfree(p);
            return q;
        });
    CDECL("_strdup", (u32 s)->u32 { return gstrdup(S(s)); });
    CDECL(
        "memmove", (u32 d, u32 s, u32 n)->u32 {
            memmove(S(d), S(s), n);
            return d;
        });
    CDECL(
        "strncpy", (u32 d, u32 s, u32 n)->u32 {
            strncpy(S(d), S(s), n);
            return d;
        });
    CDECL(
        "strncat", (u32 d, u32 s, u32 n)->u32 {
            strncat(S(d), S(s), n);
            return d;
        });
    CDECL("strncmp", (u32 a, u32 b, u32 n)->u32 { return strncmp(S(a), S(b), n); });
    CDECL("_strnicmp", (u32 a, u32 b, u32 n)->u32 { return strncasecmp(S(a), S(b), n); });
    CDECL("_stricmp", (u32 a, u32 b)->u32 { return strcasecmp(S(a), S(b)); });
    CDECL("strchr", (u32 a, u32 c)->u32 { return off(a, strchr(S(a), c), S(a)); });
    CDECL("strrchr", (u32 a, u32 c)->u32 { return off(a, strrchr(S(a), c), S(a)); });
    CDECL("strstr", (u32 a, u32 b)->u32 { return off(a, strstr(S(a), S(b)), S(a)); });
    CDECL(
        "strtok", (u32 s, u32 d)->u32 {
            if (!s) s = strtok_pos;
            if (!s) return 0;
            s += (u32)strspn(S(s), S(d));
            if (!M8(s)) {
                strtok_pos = 0;
                return 0;
            }
            u32 e = s + (u32)strcspn(S(s), S(d));
            if (M8(e)) {
                M8(e) = 0;
                strtok_pos = e + 1;
            } else
                strtok_pos = 0;
            return s;
        });
    CDECL(
        "_strlwr", (u32 s)->u32 {
            for (char *p = S(s); *p; p++) *p = tolower((u8)*p);
            return s;
        });
    CDECL(
        "_strupr", (u32 s)->u32 {
            for (char *p = S(s); *p; p++) *p = toupper((u8)*p);
            return s;
        });
#define CT(f) CDECL(#f, (u32 c)->u32 { return f((u8)c); })
    CT(isspace);
    CT(isalnum);
    CT(isdigit);
    CT(islower);
    CT(isupper);
    CT(isprint);
    CT(ispunct);
    CT(tolower);
    CT(toupper);
    CDECL("iswspace", (u32 c)->u32 { return (c & 0xffff) < 128 && isspace(c & 0xffff); });
    CDECL("atoi", (u32 s)->u32 { return (u32)strtol(S(s), 0, 10); });
    CDECL("atol", (u32 s)->u32 { return (u32)strtol(S(s), 0, 10); });
    CDECL(
        "atof", (u32 s)->double {
            const char *p = S(s);
            while (isspace(*p)) p++;
            if (isalpha(*p) || (p[0] == '0' && (p[1] | 32) == 'x')) return 0;
            return strtod(p, 0);
        });
    CDECL(
        "strtod", (u32 s, u32 e)->double {
            char *q;
            double v = strtod(S(s), &q);
            if (e) M32(e) = off(s, q, S(s));
            return v;
        });
    CDECL(
        "strtol", (u32 s, u32 e, u32 b)->u32 {
            char *q;
            s64 v = strtoll(S(s), &q, b);
            if (e) M32(e) = off(s, q, S(s));
            return (u32)std::clamp<s64>(v, INT32_MIN, INT32_MAX);
        });
    CDECL(
        "strtoul", (u32 s, u32 e, u32 b)->u32 {
            char *q;
            u32 v = (u32)strtoul(S(s), &q, b);
            if (e) M32(e) = off(s, q, S(s));
            return v;
        });
    CDECL(
        "_itoa", (u32 v, u32 s, u32 r)->u32 {
            char t[40];
            int i = 0;
            bool neg = r == 10 && (s32)v < 0;
            if (neg) v = -v;
            do {
                t[i++] = "0123456789abcdefghijklmnopqrstuvwxyz"[v % r];
                v /= r;
            } while (v);
            char *o = S(s);
            if (neg) *o++ = '-';
            while (i) *o++ = t[--i];
            *o = 0;
            return s;
        });
    CDECL(
        "sprintf", (u32 d, u32 f)->u32 {
            std::string s = gformat(S(f), varargs(2));
            strcpy(S(d), s.c_str());
            return (u32)s.size();
        });
    CDECL(
        "vsprintf", (u32 d, u32 f, u32 ap)->u32 {
            std::string s = gformat(S(f), ap);
            strcpy(S(d), s.c_str());
            return (u32)s.size();
        });
    CDECL(
        "wsprintfA", (u32 d, u32 f)->u32 {
            std::string s = gformat(S(f), varargs(2));
            strcpy(S(d), s.c_str());
            return (u32)s.size();
        });
    CDECL(
        "printf", (u32 f)->u32 {
            std::string s = gformat(S(f), varargs(1));
            logf_("[game] %s", s.c_str());
            return (u32)s.size();
        });
    CDECL(
        "fprintf", (u32 h, u32 f)->u32 {
            std::string s = gformat(S(f), varargs(2));
            if (GFile *g = gf(h)) fputs(s.c_str(), g->f);
            return (u32)s.size();
        });
    CDECL("sscanf", (u32 s, u32 f)->u32 { return gscanf(S(s), S(f), varargs(2)); });
    // math
    CDECL("floor", (double x)->double { return floor(x); });
    CDECL("ceil", (double x)->double { return ceil(x); });
    reg("_CIacos", [](Ctx *c) {
        c->st[c->top] = acos(c->st[c->top]);
        c->r[ESP] += 4;
    });
    reg("_CIasin", [](Ctx *c) {
        c->st[c->top] = asin(c->st[c->top]);
        c->r[ESP] += 4;
    });
    reg("_CIpow", [](Ctx *c) {
        double e = fpop(c);
        c->st[c->top] = pow(c->st[c->top], e);
        c->r[ESP] += 4;
    });
    reg("_ftol", [](Ctx *c) {
        double x = trunc(fpop(c));
        u64 v = x >= -9.2233720368547758e18 && x < 9.2233720368547758e18 ? (u64)(s64)x : 1ull << 63;
        c->r[EAX] = (u32)v;
        c->r[EDX] = v >> 32;
        c->r[ESP] += 4;
    });
    static u32 seed = 1;
    CDECL("srand", (u32 s) { seed = s; });
    CDECL(
        "rand", ()->u32 {
            seed = seed * 214013 + 2531011;
            return seed >> 16 & 0x7fff;
        });
    CDECL(
        "qsort", (u32 b, u32 n, u32 w, u32 f) {
            if (n < 2) return;
            if (f == 0x45b100 || f == 0x4fc630 || f == 0x452e90) return sort_names(b, n, w, f);
            u32 t = gmalloc(n * w);
            memcpy(S(t), S(b), n * w);
            std::vector<u32> ix(n);
            for (u32 i = 0; i < n; i++) ix[i] = t + i * w;
            std::stable_sort(ix.begin(), ix.end(), [f](u32 x, u32 y) { return (s32)guest_call(f, {x, y}) < 0; });
            for (u32 i = 0; i < n; i++) memcpy(S(b + i * w), S(ix[i]), w);
            gfree(t);
        });
    CDECL(
        "bsearch", (u32 k, u32 b, u32 n, u32 w, u32 f)->u32 {
            u32 lo = 0, hi = n;
            while (lo < hi) {
                u32 m = (lo + hi) / 2;
                s32 r = guest_call(f, {k, b + m * w});
                if (!r) return b + m * w;
                if (r < 0)
                    hi = m;
                else
                    lo = m + 1;
            }
            return 0;
        });
    // files
    CDECL(
        "fopen", (u32 n, u32 m)->u32 {
            std::string p = host_path(S(n)), mode;
            bool text = true;
            for (const char *q = S(m); *q; q++) {
                if (*q == 'b')
                    text = false;
                else if (*q != 't')
                    mode += *q;
            }
            struct stat st;
            if (!stat(p.c_str(), &st) && S_ISDIR(st.st_mode)) return 0;
            if (mode != "r" && mode != "w") unpack_here(p.c_str());
            FILE *f = mode == "r" ? open_packed(p.c_str()) : fopen(p.c_str(), (mode + 'b').c_str()); // lines are handled here; Windows would do it a second time
            if (trace) logf_("fopen %s %s -> %p\n", p.c_str(), mode.c_str(), f);
            if (!f) return 0;
            size_t i = 0;
            while (i < files.size() && files[i].f) i++;
            if (i == files.size()) files.push_back({});
            files[i] = {f, text};
            return FBASE + (u32)i * 32;
        });
    CDECL(
        "fclose", (u32 h)->u32 {
            GFile *g = gf(h);
            if (!g) return -1;
            fclose(g->f);
            g->f = nullptr;
            return 0;
        });
    CDECL(
        "fread", (u32 d, u32 s, u32 n, u32 h)->u32 {
            GFile *g = gf(h);
            return g && s ? (u32)fread(S(d), s, n, g->f) : 0;
        });
    CDECL(
        "fwrite", (u32 d, u32 s, u32 n, u32 h)->u32 {
            GFile *g = gf(h);
            return g && s ? (u32)fwrite(S(d), s, n, g->f) : 0;
        });
    CDECL(
        "fseek", (u32 h, u32 o, u32 w)->u32 {
            GFile *g = gf(h);
            return g ? fseek(g->f, (s32)o, w) : -1;
        });
    CDECL(
        "ftell", (u32 h)->u32 {
            GFile *g = gf(h);
            return g ? (u32)ftell(g->f) : -1;
        });
    CDECL(
        "fflush", (u32 h)->u32 {
            if (GFile *g = gf(h)) fflush(g->f);
            return 0;
        });
    CDECL(
        "fgets", (u32 d, u32 n, u32 h)->u32 {
            GFile *g = gf(h);
            if (!g || !fgets(S(d), n, g->f)) return 0;
            size_t l = strlen(S(d));
            if (g->text && l > 1 && S(d)[l - 2] == '\r') strcpy(S(d) + l - 2, "\n");
            return d;
        });
    CDECL("remove", (u32 n)->u32 { return remove(host_path(S(n)).c_str()); });
    CDECL(
        "rename", (u32 a, u32 b)->u32 {
            std::string t = host_path(S(b));
            if (!access(t.c_str(), F_OK)) return -1;
            return rename(host_path(S(a)).c_str(), t.c_str());
        });
    CDECL("_chmod", (u32 n, u32)->u32 { return access(host_path(S(n)).c_str(), F_OK); });
    CDECL(
        "_findfirst", (u32 p, u32 o)->u32 {
            finds.push_back({glob_dir(S(p))});
            if (find_next((u32)finds.size(), o)) return (u32)finds.size();
            finds.pop_back();
            return -1;
        });
    CDECL("_findnext", (u32 h, u32 o)->u32 { return h - 1 < finds.size() && find_next(h, o) ? 0 : -1; });
    CDECL("_findclose", (u32)->u32 { return 0; });
    CDECL(
        "_splitpath", (u32 p, u32 d, u32 r, u32 n, u32 x) {
            std::string s = S(p), dr;
            if (s.size() > 1 && s[1] == ':') {
                dr = s.substr(0, 2);
                s = s.substr(2);
            }
            size_t k = s.find_last_of("/\\");
            std::string di = k == std::string::npos ? "" : s.substr(0, k + 1);
            s = s.substr(di.size());
            size_t e = s.rfind('.');
            if (e == std::string::npos) e = s.size();
            if (d) strcpy(S(d), dr.c_str());
            if (r) strcpy(S(r), di.c_str());
            if (n) strcpy(S(n), s.substr(0, e).c_str());
            if (x) strcpy(S(x), s.substr(e).c_str());
        });
    CDECL(
        "_makepath", (u32 p, u32 d, u32 r, u32 n, u32 x) {
            std::string s;
            if (d && M8(d)) s = std::string(1, M8(d)) + ":";
            if (r && M8(r)) {
                s += S(r);
                if (!strchr("/\\", s.back())) s += '\\';
            }
            if (n) s += S(n);
            if (x && M8(x)) {
                if (M8(x) != '.') s += '.';
                s += S(x);
            }
            strcpy(S(p), s.c_str());
        });
    CDECL("getenv", (u32)->u32 { return 0; });
    // time
    CDECL(
        "_ftime", (u32 p) {
            timeval t;
            gettimeofday(&t, 0);
            M32(p) = (u32)t.tv_sec;
            M16(p + 4) = t.tv_usec / 1000;
            M16(p + 6) = 0;
            M16(p + 8) = 0;
        });
    static u32 tb = gmalloc(64);
    CDECL(
        "ctime", (u32 p)->u32 {
            time_t t = M32(p);
            strcpy(S(tb), ctime(&t));
            return tb;
        });
    CDECL(
        "_strdate", (u32 p)->u32 {
            time_t t = time(0);
            strftime(S(p), 9, "%m/%d/%y", localtime(&t));
            return p;
        });
    CDECL(
        "_strtime", (u32 p)->u32 {
            time_t t = time(0);
            strftime(S(p), 9, "%H:%M:%S", localtime(&t));
            return p;
        });
    // start-up, exit, RTTI
    static u32 zero = gmalloc(64);
    CDECL("__p__fmode", ()->u32 { return zero; });
    CDECL("__p__commode", ()->u32 { return zero + 4; });
    CDECL(
        "__p__acmdln", ()->u32 {
            if (!M32(zero + 8)) M32(zero + 8) = gstrdup("Mask.exe");
            return zero + 8;
        });
    CDECL("__set_app_type", (u32){});
    CDECL("__setusermatherr", (u32){});
    CDECL("_controlfp", (u32, u32)->u32 { return 0x9001f; });
    CDECL(
        "__getmainargs", (u32 c, u32 v, u32 e, u32, u32)->u32 {
            u32 a = gmalloc(16);
            M32(a) = gstrdup("Mask.exe");
            M32(c) = 1;
            M32(v) = a;
            M32(e) = a + 4;
            return 0;
        });
    CDECL(
        "_initterm", (u32 a, u32 b) {
            for (; a < b; a += 4)
                if (u32 f = M32(a)) guest_call(f, {});
        });
    CDECL("_onexit", (u32 f)->u32 { return f; });
    CDECL("__dllonexit", (u32 f, u32, u32)->u32 { return f; });
    CDECL("exit", (u32 c) { quit_game(c); });
    CDECL("_exit", (u32 c) { quit_game(c); });
    CDECL("_purecall", () { fatal("pure virtual call"); });
    CDECL("?terminate@@YAXXZ", () { fatal("terminate"); });
    CDECL("_CxxThrowException", (u32 o, u32 t) { fatal("C++ exception %x type %x", o, t); });
    CDECL("__RTtypeid", (u32 p)->u32 { return M32(M32(M32(p) - 4) + 12); });
    CDECL("__RTDynamicCast", (u32 a, u32 b, u32 s, u32 d, u32 r)->u32 { return dyn_cast(a, b, s, d, r); });
    reg("?name@type_info@@QBEPBDXZ", [](Ctx *c) {
        c->r[EAX] = type_name(c->r[ECX]);
        c->r[ESP] += 4;
    });
    reg("??1type_info@@UAE@XZ", [](Ctx *c) { c->r[ESP] += 4; });
}
