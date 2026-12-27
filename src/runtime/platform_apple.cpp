// macOS and iPadOS.
#ifdef __APPLE__
#include "platform.h"
#include <copyfile.h>
#include <execinfo.h>
#include <limits.h>
#include <removefile.h>
#include <signal.h>
#include <string.h>
#include <sys/clonefile.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

bool map_memory(void *at, uint64_t size) {
    void *m = mmap(at, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    return m == at && !mprotect(at, 0x10000, PROT_NONE);
}

static void (*report_)(int, uint64_t);
static void on_signal(int sig, siginfo_t *si, void *) {
    signal(sig, SIG_DFL); // a second one while reporting ends it
    report_(sig, (uint64_t)si->si_addr);
}
void watch_crashes(void (*report)(int, uint64_t)) {
    report_ = report;
    static char room[1 << 18];
    stack_t alt = {room, sizeof room, 0};
    sigaltstack(&alt, 0);
    struct sigaction sa = {};
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE, SIGABRT}) sigaction(s, &sa, 0);
}
void print_backtrace(FILE *to) {
    void *at[48];
    int n = backtrace(at, 48);
    char **line = backtrace_symbols(at, n);
    for (int i = 2; i < n; i++) {
        char name[64];
        const char *hex = strstr(line[i], "0x");
        if (hex && sscanf(hex, "%*s %63s", name) == 1) fprintf(to, "%s ", name);
    }
    fprintf(to, "\n");
}

std::string full_path(const std::string &p) {
    char b[PATH_MAX];
    return realpath(p.c_str(), b) ? b : "";
}
std::string own_folder() {
    std::string above = std::string(getenv("HOME")) + "/Library/Application Support";
    mkdir(above.c_str(), 0755); // an iPad starts without it
    return above + "/King's Quest 8";
}
void remove_folder(const std::string &p) { removefile(p.c_str(), nullptr, REMOVEFILE_RECURSIVE); }
bool copy_folder(const std::string &from, const std::string &to) {
    if (access(to.c_str(), F_OK)) // a clone takes no space, but only makes new folders
        return !clonefile(from.c_str(), to.c_str(), 0) ||
               !copyfile(from.c_str(), to.c_str(), nullptr, COPYFILE_ALL | COPYFILE_RECURSIVE);
    return !copyfile((from + "/").c_str(), to.c_str(), nullptr, COPYFILE_DATA | COPYFILE_RECURSIVE);
}
bool link_folder(const std::string &target, const std::string &link) {
    unlink(link.c_str());
    return !symlink(target.c_str(), link.c_str());
}
#endif
