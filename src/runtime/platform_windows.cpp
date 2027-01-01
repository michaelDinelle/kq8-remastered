// Windows 10 and newer.
#ifdef _WIN32
#include "platform.h"
#include <filesystem>
#include <windows.h>
#include <shlwapi.h>
namespace fs = std::filesystem;

// All names are UTF-8: the manifest (platform/windows) tells Windows so, and its older functions then take them as they are.
int fnmatch(const char *pattern, const char *name, int) { return !PathMatchSpecA(name, pattern); }

bool map_memory(void *at, uint64_t size) {
    DWORD was;
    return VirtualAlloc(at, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == at &&
           VirtualProtect(at, 0x10000, PAGE_NOACCESS, &was);
}

static void (*report_)(int, uint64_t);
static LONG WINAPI on_exception(EXCEPTION_POINTERS *e) {
    SetUnhandledExceptionFilter(nullptr); // a second one while reporting ends it
    auto *r = e->ExceptionRecord;
    bool memory = r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters > 1;
    report_((int)r->ExceptionCode, memory ? r->ExceptionInformation[1] : (uint64_t)r->ExceptionAddress);
    return EXCEPTION_EXECUTE_HANDLER;
}
void watch_crashes(void (*report)(int, uint64_t)) {
    report_ = report;
    SetUnhandledExceptionFilter(on_exception);
}
void print_backtrace(FILE *to) { // places in the program; its map file has the names
    void *at[48];
    uint64_t base = (uint64_t)GetModuleHandleA(nullptr);
    for (int i = 0, n = CaptureStackBackTrace(1, 48, at, nullptr); i < n; i++) fprintf(to, "+%llx ", (unsigned long long)at[i] - base);
    fprintf(to, "\n");
}

static fs::path path(const std::string &p) { return fs::path((const char8_t *)p.c_str()); }
static std::string text(const fs::path &p) {
    auto s = p.generic_u8string();
    return {(const char *)s.data(), s.size()};
}
std::string full_path(const std::string &p) {
    std::error_code e;
    fs::path r = fs::canonical(path(p), e);
    return e ? "" : text(r);
}
std::string own_folder() {
    const char *a = getenv("APPDATA");
    return text(path(a ? a : ".")) + "/King's Quest 8";
}
void wake_up() {}
void remove_folder(const std::string &p) {
    std::error_code e;
    fs::remove_all(path(p), e);
}
bool copy_folder(const std::string &from, const std::string &to) {
    std::error_code e;
    fs::copy(path(from), path(to), fs::copy_options::recursive | fs::copy_options::overwrite_existing, e);
    return !e;
}
void renew_folder(const std::string &, const std::string &) {}
bool link_folder(const std::string &, const std::string &) { return false; }
#endif
