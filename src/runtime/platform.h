// What differs between the systems the game runs on. Everything else is written once, with POSIX names for files and
// threads.
#pragma once
#ifdef __APPLE__
#include <TargetConditionals.h>
#else
#define TARGET_OS_IPHONE 0
#define TARGET_OS_SIMULATOR 0
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>

#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_stdinc.h>
#define FNM_CASEFOLD 0
int fnmatch(const char *pattern, const char *name, int); // 0 when it fits, whatever the capitals
static inline int mkdir(const char *p, int) { return _mkdir(p); }
static inline int setenv(const char *n, const char *v, int again) { return again || !getenv(n) ? _putenv_s(n, v) : 0; }
static inline void nap_us(uint64_t us) {
    SDL_DelayNS(us * 1000);
} // their own usleep() counts in sixty-fourths of a second
#define usleep nap_us
static inline int replace_file(const char *a, const char *b) {
    return SDL_RenamePath(a, b) ? 0 : -1;
} // their own rename() refuses when b exists
#define rename replace_file
// Only ever called while no other thread of the game runs, so moving the file's place and back is safe.
static inline long pread(int f, void *b, unsigned n, long at) {
    long was = _lseek(f, 0, SEEK_CUR), r = _lseek(f, at, SEEK_SET) < 0 ? -1 : _read(f, b, n);
    return _lseek(f, was, SEEK_SET), r;
}
static inline long pwrite(int f, const void *b, unsigned n, long at) {
    long was = _lseek(f, 0, SEEK_CUR), r = _lseek(f, at, SEEK_SET) < 0 ? -1 : _write(f, b, n);
    return _lseek(f, was, SEEK_SET), r;
}
#else
#define O_BINARY 0
#endif

bool map_memory(void *at, uint64_t size); // readable and writable memory at exactly this place; its first 64 KB fault
void watch_crashes(void (*report)(int kind,
                                  uint64_t address)); // called once, on the thread that crashed; must not return
void print_backtrace(FILE *to); // the translated functions that were running, where the system can name them
std::string full_path(const std::string &p); // empty if there is no such folder; always with forward slashes
std::string own_folder();                    // where the game keeps its files for this player
void wake_up(); // at the very beginning
void renew_folder(const std::string &from, const std::string &to); // large files there that are the same but not packed become clones of ours
bool copy_folder(const std::string &from,
                 const std::string &to); // sharing the disk space where it can; over what is there
void remove_folder(const std::string &p);
bool link_folder(const std::string &target, const std::string &link); // false where links need special rights
