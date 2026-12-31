#include "pack.h"
#include <cstring>
#ifdef __APPLE__
#include <algorithm>
#include <compression.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

// "LZFSEBLK", the real size (8 bytes), the size of a block and how many there are (4 each), the packed size of every block (4 each),
// the blocks. A block as long as it is unpacked was not worth it and lies there as it was.
struct Packed {
    int fd = -1;
    uint32_t block = 0;
    int64_t size = 0, at = 0;       // at: where the reader is
    int64_t held = -1;              // this block is unpacked in data
    std::vector<int64_t> starts;    // of each block in the file, and the end
    std::vector<uint8_t> data, raw;
    ~Packed() { if (fd >= 0) close(fd); }
    int64_t length(int64_t i) const { return std::min<int64_t>(block, size - i * block); }
    bool unpack(int64_t i, uint8_t *to, std::vector<uint8_t> &room) const {
        int64_t n = starts[i + 1] - starts[i], real = length(i);
        if (n == real) return pread(fd, to, n, starts[i]) == n;
        room.resize(n);
        return pread(fd, room.data(), n, starts[i]) == n && (int64_t)compression_decode_buffer(to, real, room.data(), n, nullptr, COMPRESSION_LZFSE) == real;
    }
};
static bool look(const char *path, Packed &p) {
    struct { char mark[8]; int64_t size; uint32_t block, count; } h;
    p.fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (p.fd < 0 || fstat(p.fd, &st) || read(p.fd, &h, sizeof h) != sizeof h || memcmp(h.mark, "LZFSEBLK", 8)) return false;
    if (!h.block || h.size < 0 || h.count != (h.size + h.block - 1) / h.block || (int64_t)h.count * 4 > st.st_size) return false;
    std::vector<uint32_t> sizes(h.count);
    if (read(p.fd, sizes.data(), 4 * h.count) != (ssize_t)(4 * h.count)) return false;
    p.size = h.size, p.block = h.block, p.starts.assign(1, sizeof h + 4ll * h.count);
    for (uint32_t n : sizes) p.starts.push_back(p.starts.back() + n);
    return p.starts.back() == st.st_size;
}
FILE *open_packed(const char *path) {
    auto *p = new Packed;
    if (!look(path, *p)) return delete p, fopen(path, "rb");
    p->data.resize(p->block);
    FILE *f = funopen(p, [](void *c, char *to, int n) -> int {
            Packed &p = *(Packed *)c;
            int done = 0;
            while (done < n && p.at < p.size) {
                int64_t i = p.at / p.block, in = p.at % p.block, k = std::min<int64_t>(n - done, p.length(i) - in);
                if (i != p.held) {
                    p.held = -1;
                    if (!p.unpack(i, p.data.data(), p.raw)) return errno = EIO, -1;
                    p.held = i;
                }
                memcpy(to + done, p.data.data() + in, k), done += (int)k, p.at += k;
            }
            return done;
        }, nullptr, [](void *c, fpos_t to, int how) -> fpos_t {
            Packed &p = *(Packed *)c;
            int64_t at = to + (how == SEEK_CUR ? p.at : how == SEEK_END ? p.size : 0);
            return at < 0 ? (errno = EINVAL, -1) : p.at = at;
        }, [](void *c) -> int { return delete (Packed *)c, 0; });
    if (!f) delete p;
    return f;
}
bool read_packed(const char *path, std::vector<uint8_t> &d) {
    Packed p;
    if (!look(path, p)) {
        FILE *f = fopen(path, "rb");
        if (!f) return false;
        struct stat st;
        d.resize(fstat(fileno(f), &st) ? 0 : st.st_size);
        d.resize(fread(d.data(), 1, d.size(), f));
        return fclose(f), true;
    }
    d.resize(p.size);
    __block bool good = true;
    const Packed *q = &p;
    uint8_t *to = d.data();
    dispatch_apply(p.starts.size() - 1, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^(size_t i) {
        std::vector<uint8_t> room;
        if (!q->unpack(i, to + i * q->block, room)) good = false;
    });
    return good;
}
int open_packed_fd(const char *path) { // ponytail: the whole file into one without a name; in blocks if something large ever comes this way
    Packed p;
    if (!look(path, p)) return -1;
    std::vector<uint8_t> d;
    const char *tmp = getenv("TMPDIR");
    std::string name = std::string(tmp ? tmp : "/tmp") + "/unpacked.XXXXXX";
    int f = read_packed(path, d) ? mkstemp(name.data()) : -1;
    if (f < 0) return -1;
    unlink(name.c_str());
    if (write(f, d.data(), d.size()) != (ssize_t)d.size()) return close(f), -1;
    lseek(f, 0, SEEK_SET);
    return f;
}
int64_t size_packed(const char *path, int64_t size) {
    struct { char mark[8]; int64_t size; } h;
    int f = size > 24 ? open(path, O_RDONLY | O_CLOEXEC) : -1;
    if (f < 0) return size;
    bool ours = read(f, &h, sizeof h) == sizeof h && !memcmp(h.mark, "LZFSEBLK", 8);
    close(f);
    return ours ? h.size : size;
}
#else // nothing is packed there
FILE *open_packed(const char *path) { return fopen(path, "rb"); }
int open_packed_fd(const char *) { return -1; }
int64_t size_packed(const char *, int64_t size) { return size; }
bool read_packed(const char *path, std::vector<uint8_t> &d) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END), d.resize(ftell(f)), rewind(f);
    d.resize(fread(d.data(), 1, d.size(), f));
    return fclose(f), true;
}
#endif
