#include "pack.h"
#include <cstring>
#ifdef __APPLE__
#include <algorithm>
#include <atomic>
#include <compression.h>
#include <copyfile.h>
#include <deque>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <unistd.h>

// --- the library written in Blood: blood/live ---
extern "C" uint64_t small_unpack_sound(uint8_t kind, const uint8_t *src, size_t n, uint8_t *to, size_t size, uint64_t who);
extern "C" bool small_unpack_pictures(const uint8_t *src, size_t n, const uint8_t *pals, size_t m, const uint32_t *sizes, size_t k, uint8_t *to, size_t size);
extern "C" void small_unpack_speech(const uint8_t *src, size_t n, uint8_t *to, size_t size);
extern "C" int32_t blood_thread_enter();
extern "C" void blood_thread_leave();
#ifndef __arm64__ // nothing of Blood there, and no packed sounds
uint64_t small_unpack_sound(uint8_t, const uint8_t *, size_t, uint8_t *, size_t, uint64_t) { return 0; }
bool small_unpack_pictures(const uint8_t *, size_t, const uint8_t *, size_t, const uint32_t *, size_t, uint8_t *, size_t) { return false; }
void small_unpack_speech(const uint8_t *, size_t, uint8_t *, size_t) {}
int32_t blood_thread_enter() { return 0; }
void blood_thread_leave() {}
#endif
// Blood sleeps and wakes with calls that came in macOS 14.4 and iOS 17.4. Before that it may simply look again after a moment.
extern "C" int os_sync_wait_on_address(void *at, uint64_t value, size_t n, uint32_t how) {
    static auto real = (int (*)(void *, uint64_t, size_t, uint32_t))dlsym(RTLD_NEXT, "os_sync_wait_on_address");
    return real ? real(at, value, n, how) : (usleep(50), 0);
}
extern "C" int os_sync_wake_by_address_all(void *at, size_t n, uint32_t how) {
    static auto real = (int (*)(void *, size_t, uint32_t))dlsym(RTLD_NEXT, "os_sync_wake_by_address_all");
    return real ? real(at, n, how) : 0;
}

struct Progress { // of one block
    std::atomic<int64_t> done{0};
    const std::atomic<bool> *stop = nullptr;
};
extern "C" bool small_heard(uint64_t who, uint64_t bytes) {
    auto *p = (Progress *)who;
    if (!p) return true;
    if (p->done < (int64_t)bytes) p->done = (int64_t)bytes, p->done.notify_all();
    return !*p->stop;
}

struct Head { // see blood/small/src/small.blood
    char mark[8];
    int64_t size;
    uint64_t sum;
    uint32_t block, count;
};
// The game wants the first second of a sound at once, when it starts to play. So that is unpacked when a sound is first looked at, long before.
struct Start {
    std::vector<uint8_t> data;
    std::atomic<bool> there{false};
};
// --- the store: see blood/small/src/small.blood ---
std::string packed_store;
struct Block {
    std::once_flag once;
    std::vector<uint8_t> data;
    uint64_t used = 0;
};
static struct Store {
    int fd = -1;
    uint64_t things = 0;
    std::vector<std::pair<uint32_t, uint32_t>> sizes; // of each block: packed, real
    std::vector<int64_t> starts;
    std::vector<uint8_t> index; // all sums, sorted; sizes; blocks; places
    std::mutex lock;
    std::map<uint32_t, std::shared_ptr<Block>> kept;
    uint64_t clock = 0;

    std::vector<uint8_t> unpack(uint32_t i) {
        auto [packed, real] = sizes[i];
        std::vector<uint8_t> d(packed), to(real);
        if (pread(fd, d.data(), packed, starts[i]) != (ssize_t)packed) return {};
        if (packed == real) return d; // it was not worth it
        if (compression_decode_buffer(to.data(), real, d.data(), packed, nullptr, COMPRESSION_LZMA) != real) return {};
        return to;
    }
    bool open() {
        static std::once_flag once;
        std::call_once(once, [&] {
            struct { char mark[8]; uint64_t things, zero; uint32_t blocks, none; } h;
            int f = ::open(packed_store.c_str(), O_RDONLY | O_CLOEXEC);
            if (f < 0 || read(f, &h, sizeof h) != sizeof h || memcmp(h.mark, "SMALLERT", 8)) return;
            sizes.resize(h.blocks);
            if (read(f, sizes.data(), 8ll * h.blocks) != 8ll * h.blocks) return;
            int64_t at = sizeof h + 8ll * h.blocks;
            for (auto &z : sizes) starts.push_back(at), at += z.first;
            fd = f, index = unpack(0), things = index.size() == h.things * 20 ? h.things : 0;
        });
        return things;
    }
    bool find(uint64_t sum, uint32_t size, uint32_t &block, uint32_t &at) {
        if (!open()) return false;
        auto *sums = (const uint64_t *)index.data();
        auto *rest = (const uint32_t *)(sums + things);
        for (size_t i = std::lower_bound(sums, sums + things, sum) - sums; i < things && sums[i] == sum; i++)
            if (rest[i] == size) return block = rest[things + i], at = rest[2 * things + i], true;
        return false;
    }
    std::shared_ptr<Block> block(uint32_t i) {
        std::shared_ptr<Block> b;
        {
            std::lock_guard l(lock);
            auto &k = kept[i];
            if (!k) k = std::make_shared<Block>();
            b = k, b->used = ++clock;
            if (kept.size() > 128) // about 1 MB each
                kept.erase(std::min_element(kept.begin(), kept.end(), [](auto &a, auto &b) { return a.second->used < b.second->used; }));
        }
        std::call_once(b->once, [&] { b->data = unpack(i); });
        return b;
    }
} store;

// --- files of the Unreal Engine, read here and there: see blood/small/src/small.blood ---
static const size_t LOADING = 128 << 20, PLAYING = 64 << 20; // how much may lie unpacked
struct Mixed : std::enable_shared_from_this<Mixed> {
    struct One { uint32_t packed, real, kind; };
    int fd = -1;
    int64_t size = 0;
    uint64_t sum = 0;
    std::string path;
    std::vector<One> blocks;
    std::vector<int64_t> starts; // of each block in the file
    std::vector<int64_t> at;     // of each piece in the real file, and the end
    std::vector<uint32_t> in, place, wide, pal, first; // of each piece; first: of each block its first piece
    std::vector<std::shared_ptr<Block>> there;
    std::unique_ptr<std::atomic<uint8_t>[]> asked; // 1: some time, 2: now
    static std::mutex lock;
    static std::deque<std::pair<std::shared_ptr<Mixed>, uint32_t>> kept; // what is unpacked, in all files
    static size_t room, limit;
    ~Mixed() { if (fd >= 0) close(fd); }

    std::vector<uint8_t> unpack(uint32_t i) {
        One b = blocks[i];
        std::vector<uint8_t> d(b.packed), to(b.real);
        if (pread(fd, d.data(), b.packed, starts[i]) != (ssize_t)b.packed) return {};
        if (b.packed == b.real) return d;
        if (b.kind == 0) return compression_decode_buffer(to.data(), b.real, d.data(), b.packed, nullptr, COMPRESSION_LZMA) == b.real ? to : std::vector<uint8_t>();
        bool good = false;
        if (b.kind == 1) {
            std::vector<uint8_t> pals;
            std::vector<uint32_t> sizes;
            uint32_t sum = 0;
            for (size_t k = first[i]; k < in.size() && sum < b.real; k++) {
                if (in[k] != i) continue;
                uint32_t n = (uint32_t)(at[k + 1] - at[k]);
                sizes.push_back(wide[k]), sizes.push_back(n), sum += n;
                if (wide[k] >> 31) continue;
                pals.resize(pals.size() + 1024);
                int64_t piece = -1;
                std::shared_ptr<Block> held;
                if (!read(pal[k], &pals[pals.size() - 1024], 1024, piece, held, false)) return {};
            }
            blood_thread_enter();
            good = small_unpack_pictures(d.data(), d.size(), pals.data(), pals.size(), sizes.data(), sizes.size(), to.data(), to.size());
            blood_thread_leave();
        } else {
            blood_thread_enter();
            good = b.kind == 4 ? small_unpack_speech(d.data(), d.size(), to.data(), to.size()), true : small_unpack_sound((uint8_t)b.kind, d.data(), d.size(), to.data(), to.size(), 0) == b.real;
            blood_thread_leave();
        }
        return good ? to : std::vector<uint8_t>();
    }
    static void tidy(Block *but) { // whatever was not used since the last round has to go. The lock is held
        for (size_t n = 2 * kept.size(); room > limit && n; n--) {
            auto [m, k] = kept.front();
            auto &b = m->there[k];
            kept.pop_front();
            if (b->used || b.get() == but) b->used = 0, kept.push_back({m, k});
            else room -= m->blocks[k].real, b = nullptr, m->asked[k] = 0;
        }
    }
    std::shared_ptr<Block> block(uint32_t i) {
        std::shared_ptr<Block> b;
        {
            std::lock_guard l(lock);
            if (!there[i]) {
                there[i] = std::make_shared<Block>(), asked[i] = 2;
                kept.push_back({shared_from_this(), i}), room += blocks[i].real;
                tidy(there[i].get());
            }
            b = there[i], b->used = 1;
        }
        std::call_once(b->once, [&] { b->data = unpack(i); });
        return b;
    }
    static FILE *noting;
    static bool known; // somebody wrote down what this level reads: no need to guess
    static std::set<std::pair<Mixed *, uint32_t>> noted;
    void note(uint32_t i) {
        if (pthread_main_np() && noted.insert({this, i}).second) fprintf(noting, "%s %lld\n", path.c_str(), at[first[i]]);
    }
    void want(uint32_t i, bool now = true) {
        uint8_t was = i < blocks.size() ? asked[i].load() : 2, to = now ? 2 : 1;
        while (was < to && !asked[i].compare_exchange_weak(was, to)) {}
        if (was >= to) return;
        auto me = shared_from_this();
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, now ? 0 : NSEC_PER_SEC), dispatch_get_global_queue(now ? QOS_CLASS_USER_INITIATED : QOS_CLASS_BACKGROUND, 0), ^{ me->block(i); });
    }
    void ahead(uint32_t i) { // files are mostly read from front to back: the other cores can start on what comes next
        size_t n = 0;
        for (uint32_t k = i + 1, count = 0; k < blocks.size() && count < 28 && n < 4 << 20; k++, count++) {
            n += blocks[k].kind == 1 ? 4ull * blocks[k].real : blocks[k].real; // pictures take longest, and few are wanted
            want(k);
        }
    }
    bool read(int64_t from, uint8_t *to, int64_t n, int64_t &piece, std::shared_ptr<Block> &b, bool game = true) { // PIECE and its block: where the reader was
        while (n > 0) {
            if (piece < 0 || from < at[piece] || from >= at[piece + 1]) {
                piece = std::upper_bound(at.begin(), at.end(), from) - at.begin() - 1;
                if (piece < 0 || piece >= (int64_t)in.size()) return false;
                if (game && noting) note(in[piece]);
                if (game && (!known || blocks[in[piece]].kind >= 3)) ahead(in[piece]); // a sound is read when it is heard, then all of it
                b = block(in[piece]);
            }
            int64_t k = std::min(n, at[piece + 1] - from);
            if ((int64_t)b->data.size() < place[piece] + (at[piece + 1] - at[piece])) return false;
            memcpy(to, b->data.data() + place[piece] + (from - at[piece]), k);
            to += k, from += k, n -= k;
        }
        return true;
    }
    static std::shared_ptr<Mixed> open(const char *path, int fd) { // its beginning has been looked at
        static std::map<uint64_t, std::shared_ptr<Mixed>> all; // by their sums: one file may be opened under several names
        struct { char mark[8]; int64_t size; uint64_t sum; uint32_t blocks, pieces; } h;
        struct stat st;
        if (pread(fd, &h, sizeof h, 0) != sizeof h || fstat(fd, &st) || 12ll * h.blocks + 32 > st.st_size || h.size < 0) return nullptr;
        {
            std::lock_guard l(lock);
            if (auto &k = all[h.sum]; k && k->size == h.size) return k;
        }
        auto m = std::make_shared<Mixed>();
        m->path = path, m->fd = dup(fd), m->size = h.size, m->sum = h.sum, m->blocks.resize(h.blocks);
        if (pread(fd, m->blocks.data(), 12ll * h.blocks, 32) != 12ll * h.blocks) return nullptr;
        int64_t at = 32 + 12ll * h.blocks;
        for (auto &b : m->blocks) m->starts.push_back(at), at += b.packed;
        if (at != st.st_size) return nullptr;
        m->there.resize(h.blocks), m->asked.reset(new std::atomic<uint8_t>[h.blocks]()), m->first.assign(h.blocks, 0);
        size_t n = h.pieces;
        auto index = m->unpack(0);
        if (index.size() != 16 * n) return nullptr;
        auto *d = (const uint32_t *)index.data();
        m->in.assign(d + n, d + 2 * n), m->wide.assign(d + 2 * n, d + 3 * n), m->pal.assign(d + 3 * n, d + 4 * n);
        std::vector<uint32_t> full(h.blocks);
        int64_t real = 0;
        for (size_t i = 0; i < n; i++) {
            uint32_t b = m->in[i];
            if (b >= h.blocks) return nullptr;
            if (!full[b]) m->first[b] = (uint32_t)i;
            m->at.push_back(real), real += d[i], m->place.push_back(full[b]), full[b] += d[i];
        }
        m->at.push_back(real);
        if (real != h.size) return nullptr;
        std::lock_guard l(lock);
        return all[h.sum] = m;
    }
};
std::mutex Mixed::lock;
std::deque<std::pair<std::shared_ptr<Mixed>, uint32_t>> Mixed::kept;
size_t Mixed::room, Mixed::limit = LOADING;
FILE *Mixed::noting;
bool Mixed::known;
std::set<std::pair<Mixed *, uint32_t>> Mixed::noted;
struct Ticket {
    char mark[8];
    uint32_t sum[2], size;
};

struct Packed {
    int fd = -1;
    char how = 0;
    uint8_t kind = 0; // of sound
    uint32_t block = 0;
    int64_t size = 0, first = 0; // first: so many bytes lie there as they are, before the blocks
    int64_t held = -1;           // this block is unpacked in data
    uint64_t sum = 0;
    std::vector<int64_t> starts; // of each block in the file, and the end
    std::vector<uint8_t> front, data;
    std::shared_ptr<Start> start;
    uint32_t in = 0, at = 0; // of a ticket: the block in the store and the place there
    std::shared_ptr<Block> b;
    std::shared_ptr<Mixed> mixed;
    int64_t piece = -1;
    ~Packed() { if (fd >= 0) close(fd); }
    int64_t length(int64_t i) const { return std::min<int64_t>(block, size - first - i * block); }
    bool unpack(int64_t i, uint8_t *to, Progress *who = nullptr, int64_t only = INT64_MAX) const {
        int64_t n = starts[i + 1] - starts[i], real = std::min(length(i), only);
        if (how != 'S' && n == real) return pread(fd, to, n, starts[i]) == n; // it was not worth it and lies there as it was
        std::vector<uint8_t> room(n);
        if (pread(fd, room.data(), n, starts[i]) != n) return false;
        if (how != 'S') return (int64_t)compression_decode_buffer(to, real, room.data(), n, nullptr, how == 'F' ? COMPRESSION_LZFSE : COMPRESSION_LZMA) == real;
        blood_thread_enter();
        bool good = (int64_t)small_unpack_sound(kind, room.data(), n, to, real, (uint64_t)who) == real;
        blood_thread_leave();
        return good;
    }
};
Packed_ look_packed(const char *path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return nullptr;
    auto p = std::make_shared<Packed>();
    p->fd = fd;
    Head h = {};
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) return nullptr;
    if (Ticket t; st.st_size == sizeof t) {
        if (read(fd, &t, sizeof t) != sizeof t || memcmp(t.mark, "SMALLER!", 8)) return nullptr;
        memcpy(&p->sum, t.sum, 8);
        p->how = 'T', p->size = t.size;
        return store.find(p->sum, t.size, p->in, p->at) ? p : nullptr;
    }
    if (read(fd, &h, 24) != 24) return nullptr;
    if (!memcmp(h.mark, "SMALLERM", 8)) {
        p->how = 'M', p->size = h.size, p->sum = h.sum;
        return (p->mixed = Mixed::open(path, fd)) ? p : nullptr;
    }
    int64_t at = 32;
    if (!memcmp(h.mark, "LZFSEBLK", 8)) { // as it was until 2026: the same without a sum
        memcpy(&h.block, &h.sum, 8), h.sum = 0, p->how = 'F', at = 24;
    } else if (!memcmp(h.mark, "SMALLERS", 8) && read(fd, &h.block, 8) == 8) {
        p->how = 'S';
    } else {
        return nullptr;
    }
    if (p->how == 'S') {
        uint8_t k[2];
        if (read(fd, k, 2) != 2) return nullptr;
        p->kind = k[0], p->front.resize(p->first = k[1]), at += 2 + p->first;
        if (read(fd, p->front.data(), p->first) != p->first) return nullptr;
    }
    p->size = h.size, p->block = h.block, p->sum = h.sum;
    if (!h.block || h.size < p->first || h.count != (h.size - p->first + h.block - 1) / h.block || at + 4ll * h.count > st.st_size) return nullptr;
    std::vector<uint32_t> sizes(h.count);
    if (read(fd, sizes.data(), 4 * h.count) != (ssize_t)(4 * h.count)) return nullptr;
    p->starts.assign(1, at + 4ll * h.count);
    for (uint32_t n : sizes) p->starts.push_back(p->starts.back() + n);
    return p->starts.back() == st.st_size ? p : nullptr;
}
static std::mutex starts_lock;
static std::shared_ptr<Start> start_of(Packed_ p) {
    static std::map<uint64_t, std::shared_ptr<Start>> all; // by their sums: Sierra's copies are the same sounds
    // ponytail: kept until the end, 20 KB each and 50 MB if somebody visits every world; throw out the oldest if that is ever too much
    std::lock_guard l(starts_lock);
    auto &s = all[p->sum];
    if (!s) {
        auto mine = s = std::make_shared<Start>();
        s->data.resize(std::min<int64_t>(p->length(0), p->kind == 2 ? 44100 : 22050));
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            if (p->unpack(0, mine->data.data(), nullptr, mine->data.size())) mine->there = true;
        });
    }
    return s;
}
void soon(Packed_ p, const std::string &path, const std::string &root) {
    static std::set<std::string> ready;
    if (p->how == 'S' && p->starts.size() > 1) p->start = start_of(p);
    size_t at = root.size() + 1;
    if (!strncasecmp(path.c_str() + std::min(at, path.size()), "data/", 5)) at += 5;
    size_t end = path.find('/', at);
    if (end == path.npos || !ready.insert(path.substr(0, end)).second) return;
    std::string world = path.substr(0, end);
    bool all_worlds = !strcasecmp(world.c_str() + at, "GAME"); // what every world shares, first opened when the game starts: the menu goes first
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, all_worlds ? NSEC_PER_SEC / 2 : 0), dispatch_get_global_queue(all_worlds ? QOS_CLASS_UTILITY : QOS_CLASS_USER_INITIATED, 0), ^{ // where one is, the others will be wanted too
        std::set<uint32_t> blocks;
        std::error_code none;
        for (auto &e : std::filesystem::recursive_directory_iterator(world, none)) {
            Packed_ q = look_packed(e.path().c_str());
            if (q && q->how == 'S' && q->starts.size() > 1) start_of(q);
            if (q && q->how == 'T' && blocks.size() < 96) blocks.insert(q->in);
        }
        std::vector<uint32_t> v(blocks.begin(), blocks.end());
        const uint32_t *w = v.data();
        dispatch_apply(v.size(), dispatch_get_global_queue(all_worlds ? QOS_CLASS_UTILITY : QOS_CLASS_USER_INITIATED, 0), ^(size_t i) { store.block(w[i]); });
    });
}
void fetch(std::string path) {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        Packed_ p = look_packed(path.c_str());
        if (p && p->how == 'T') store.block(p->in);
        if (p && p->how == 'S' && p->starts.size() > 1) start_of(p);
    });
}
// A level reads hundreds of things from a dozen files, and always the same. HINTS says which, in their order: "=level", then lines with a
// file under ROOT and places in it, each from the one before. They are only hints: a wrong one costs a little time. PACK_NOTE=file writes down what is read.
bool only_starts;
void level_begins(const std::string &name, const std::string &root, const std::string &hints) {
    Mixed::limit = LOADING;
    static std::map<std::string, std::vector<std::pair<std::string, std::vector<int64_t>>>> all;
    static std::once_flag once;
    std::call_once(once, [&] {
        if (const char *n = getenv("PACK_NOTE")) Mixed::noting = fopen(n, "w");
        std::ifstream f(hints);
        std::string line, file;
        std::vector<std::pair<std::string, std::vector<int64_t>>> *to = nullptr;
        while (std::getline(f, line)) {
            if (line[0] == '=') { to = &all[line.substr(1)]; continue; }
            std::istringstream l(line);
            if (!to || !std::getline(l, file, ':')) continue;
            to->push_back({root + "/" + file, {}});
            for (int64_t at = 0, n; l >> n;) to->back().second.push_back(at += n);
        }
    });
    std::string low = name;
    for (char &c : low) c = (char)tolower(c);
    if (Mixed::noting) Mixed::noted.clear(), fprintf(Mixed::noting, "=%s\n", low.c_str());
    auto i = all.find(low);
    Mixed::known = i != all.end();
    bool starts = only_starts && (low.empty() || low == "entry"); // those of the scripts: the whole game's. A level's list has what is heard there
    int at_once = 12; // they are in the order in which they are heard, and a Quidditch match has a thousand
    for (bool sounds : {false, true})
        for (auto &[file, places] : Mixed::known ? i->second : decltype(i->second)())
            if (Packed_ p = look_packed(file.c_str()); p && p->mixed)
                for (int64_t at : places) {
                    size_t k = std::upper_bound(p->mixed->at.begin(), p->mixed->at.end(), at) - p->mixed->at.begin() - 1;
                    auto sound = [&](size_t k) { return p->mixed->blocks[p->mixed->in[k]].kind >= 3; };
                    if (k >= p->mixed->in.size() || sound(k) != sounds || (sounds && starts && k && sound(k - 1))) continue;
                    p->mixed->want(p->mixed->in[k], !sounds || (!starts && (!only_starts || at_once-- > 0)));
                }
}

void level_there() {
    std::lock_guard l(Mixed::lock);
    Mixed::limit = PLAYING, Mixed::known = false;
    Mixed::tidy(nullptr);
}
int64_t packed_size(const Packed &p) { return p.size; }
bool is_sound(const Packed &p) { return p.how == 'S'; }
bool read_packed(Packed &p, int64_t at, uint8_t *to, int64_t n) {
    if (at < 0 || n < 0 || at + n > p.size) return false;
    if (p.how == 'M') return p.mixed->read(at, to, n, p.piece, p.b);
    if (p.how == 'T') {
        if (!p.b) p.b = store.block(p.in);
        return (size_t)p.at + p.size <= p.b->data.size() && (memcpy(to, p.b->data.data() + p.at + at, n), true);
    }
    if (int64_t k = std::min(n, p.first - at); k > 0) memcpy(to, p.front.data() + at, k), to += k, at += k, n -= k;
    if (!n) return true;
    int64_t from = (at - p.first) / p.block, in = (at - p.first) % p.block, last = (at + n - 1 - p.first) / p.block;
    if (from < last && !in && at + n == p.size) { // much at once: on every core
        __block bool good = true;
        const Packed *q = &p;
        dispatch_apply(last - from + 1, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^(size_t i) {
            if (!q->unpack(from + i, to + i * q->block)) good = false;
        });
        return good;
    }
    for (; n > 0; from++, in = 0) {
        int64_t k = std::min(n, p.length(from) - in);
        if (from != p.held) {
            p.held = -1, p.data.resize(p.block);
            if (!p.unpack(from, p.data.data())) return false;
            p.held = from;
        }
        memcpy(to, p.data.data() + in, k), to += k, n -= k;
    }
    return true;
}
FILE *open_packed(const char *path) {
    Packed_ it = look_packed(path);
    if (!it) return fopen(path, "rb");
    struct Open { Packed_ p; int64_t at; };
    auto *o = new Open{it, 0};
    FILE *f = funopen(o, [](void *c, char *to, int n) -> int {
            Open &o = *(Open *)c;
            int64_t k = std::clamp<int64_t>(o.p->size - o.at, 0, n);
            if (o.at < o.p->first) k = std::min(k, o.p->first - o.at); // whoever only wants to know what it is need not wait
            if (!read_packed(*o.p, o.at, (uint8_t *)to, k)) return errno = EIO, -1;
            return o.at += k, (int)k;
        }, nullptr, [](void *c, fpos_t to, int how) -> fpos_t {
            Open &o = *(Open *)c;
            int64_t at = to + (how == SEEK_CUR ? o.at : how == SEEK_END ? o.p->size : 0);
            return at < 0 ? (errno = EINVAL, -1) : o.at = at;
        }, [](void *c) -> int { return delete (Open *)c, 0; });
    if (!f) delete o;
    return f;
}
bool read_whole(const char *path, std::vector<uint8_t> &d) {
    if (Packed_ p = look_packed(path)) return d.resize(p->size), read_packed(*p, 0, d.data(), p->size);
    FILE *f = fopen(path, "rb");
    struct stat st;
    if (!f) return false;
    d.resize(fstat(fileno(f), &st) ? 0 : st.st_size);
    d.resize(fread(d.data(), 1, d.size(), f));
    return fclose(f), true;
}
int64_t size_packed(const char *path, int64_t size) {
    Head h;
    int fd = size >= (int64_t)sizeof(Ticket) ? open(path, O_RDONLY | O_CLOEXEC) : -1;
    if (fd < 0) return size;
    ssize_t n = read(fd, &h, 24);
    close(fd);
    if (size == sizeof(Ticket) && n == size && !memcmp(h.mark, "SMALLER!", 8)) return ((Ticket *)&h)->size;
    return n == 24 && (!memcmp(h.mark, "SMALLERS", 8) || !memcmp(h.mark, "SMALLERM", 8) || !memcmp(h.mark, "LZFSEBLK", 8)) ? h.size : size;
}

// --- sums, as in blood/small ---
static uint64_t sum_of(const uint8_t *d, size_t n) {
    uint64_t h = 14695981039346656037ull;
    for (; n >= 8; d += 8, n -= 8) {
        uint64_t w;
        memcpy(&w, d, 8);
        h = (h ^ w) * 1099511628211ull, h ^= h >> 29;
    }
    for (; n; d++, n--) h = (h ^ *d) * 1099511628211ull;
    return h;
}
bool same_inside(const char *a, const char *b) {
    uint64_t sum[2];
    int64_t size[2];
    for (int i = 0; i < 2; i++) {
        const char *path = i ? b : a;
        if (Packed_ p = look_packed(path)) {
            size[i] = p->size, sum[i] = p->sum;
            if (p->how != 'F') continue;
            std::vector<uint8_t> d(p->size);
            if (!read_packed(*p, 0, d.data(), p->size)) return false;
            sum[i] = sum_of(d.data(), d.size());
        } else {
            FILE *f = fopen(path, "rb");
            struct stat st;
            if (!f || fstat(fileno(f), &st)) return f && (fclose(f), false);
            std::vector<uint8_t> d(st.st_size);
            size[i] = (int64_t)fread(d.data(), 1, d.size(), f), sum[i] = sum_of(d.data(), d.size());
            fclose(f);
        }
    }
    return size[0] == size[1] && sum[0] == sum[1];
}

// --- while the game goes on ---
struct Arriving {
    Packed_ p;
    std::atomic<bool> leave{false};
    std::unique_ptr<Progress[]> blocks;
    dispatch_group_t all = dispatch_group_create();
    ~Arriving() { dispatch_release(all); }
};
Arriving *arrive(Packed_ p, uint8_t *to) {
    auto *a = new Arriving;
    size_t n = p->starts.size() - 1;
    a->p = p, a->blocks.reset(new Progress[n]);
    memcpy(to, p->front.data(), p->first);
    for (size_t i = 0; i < n; i++) {
        Progress *who = &a->blocks[i];
        who->stop = &a->leave;
        if (!i && p->start && p->start->there) {
            auto &d = p->start->data;
            memcpy(to + p->first, d.data(), d.size());
            who->done = (int64_t)d.size();
            if ((int64_t)d.size() == p->length(0)) continue;
        }
        dispatch_group_async(a->all, dispatch_get_global_queue(i ? QOS_CLASS_USER_INITIATED : QOS_CLASS_USER_INTERACTIVE, 0), ^{
            if (!a->leave) a->p->unpack(i, to + a->p->first + i * a->p->block, who);
            who->done = INT64_MAX, who->done.notify_all(); // whatever happened, nobody waits for ever
        });
    }
    return a;
}
void wait_for(Arriving *a, int64_t from, int64_t n) {
    const Packed &p = *a->p;
    int64_t end = std::min(from + n, p.size) - p.first;
    for (int64_t i = std::max<int64_t>(from - p.first, 0) / p.block; i * p.block < end; i++)
        for (int64_t need = std::min<int64_t>(end - i * p.block, p.length(i)), is; (is = a->blocks[i].done) < need;) a->blocks[i].done.wait(is);
}
void stop(Arriving *a) {
    a->leave = true;
    dispatch_group_wait(a->all, DISPATCH_TIME_FOREVER);
    delete a;
}

// --- what the game does with files: copy them, take them out of archives, write to them ---
bool copy_packed(const char *from, const char *to) { // packed as it is
    if (!look_packed(from)) return false;
    unlink(to);
    return !clonefile(from, to, 0) || !copyfile(from, to, nullptr, COPYFILE_DATA);
}
bool copy_ticket(FILE *in, FILE *out) {
    Ticket t;
    long here = ftell(in);
    if (fread(&t, 1, sizeof t, in) == sizeof t && !memcmp(t.mark, "SMALLER!", 8)) return fwrite(&t, 1, sizeof t, out) == sizeof t;
    return fseek(in, here, SEEK_SET), false;
}
static bool replace(const std::string &path, const void *d, size_t n) {
    std::string part = path + ".part";
    FILE *f = fopen(part.c_str(), "wb");
    bool good = f && fwrite(d, 1, n, f) == n;
    if (f && fclose(f)) good = false;
    if (good && !rename(part.c_str(), path.c_str())) return true;
    return unlink(part.c_str()), false;
}
void unpack_here(const char *path) {
    Packed_ p = look_packed(path);
    std::vector<uint8_t> d(p ? p->size : 0);
    if (p && read_packed(*p, 0, d.data(), p->size)) replace(path, d.data(), d.size());
}
void shrink_folder(const std::string &folder) {
    DIR *d = opendir(folder.c_str());
    while (dirent *e = d ? readdir(d) : nullptr) {
        std::string path = folder + "/" + e->d_name;
        struct stat st;
        if (*e->d_name == '.' || lstat(path.c_str(), &st)) continue;
        if (S_ISDIR(st.st_mode)) shrink_folder(path);
        if (!S_ISREG(st.st_mode) || st.st_size <= 200 || st.st_size > 64 << 20) continue;
        std::vector<uint8_t> b(st.st_size);
        FILE *f = fopen(path.c_str(), "rb");
        size_t n = f ? fread(b.data(), 1, b.size(), f) : 0;
        if (f) fclose(f);
        uint64_t sum = sum_of(b.data(), n);
        Ticket t = {{'S', 'M', 'A', 'L', 'L', 'E', 'R', '!'}, {(uint32_t)sum, (uint32_t)(sum >> 32)}, (uint32_t)n};
        if (uint32_t x, y; n == b.size() && store.find(sum, (uint32_t)n, x, y)) replace(path, &t, sizeof t);
    }
    if (d) closedir(d);
}
#else // nothing is packed there
std::string packed_store;
struct Packed {};
struct Arriving {};
Packed_ look_packed(const char *) { return nullptr; }
int64_t packed_size(const Packed &) { return 0; }
bool is_sound(const Packed &) { return false; }
bool read_packed(Packed &, int64_t, uint8_t *, int64_t) { return false; }
FILE *open_packed(const char *path) { return fopen(path, "rb"); }
int64_t size_packed(const char *, int64_t size) { return size; }
bool same_inside(const char *, const char *) { return false; }
Arriving *arrive(Packed_, uint8_t *) { return nullptr; }
void wait_for(Arriving *, int64_t, int64_t) {}
void stop(Arriving *) {}
void fetch(std::string) {}
void soon(Packed_, const std::string &, const std::string &) {}
bool copy_packed(const char *, const char *) { return false; }
bool read_whole(const char *path, std::vector<uint8_t> &d) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END), d.resize(ftell(f)), rewind(f);
    d.resize(fread(d.data(), 1, d.size(), f));
    return fclose(f), true;
}
bool copy_ticket(FILE *, FILE *) { return false; }
void unpack_here(const char *) {}
bool only_starts;
void level_begins(const std::string &, const std::string &, const std::string &) {}
void level_there() {}
void shrink_folder(const std::string &) {}
#endif
