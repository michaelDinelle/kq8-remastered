#include "tool.h"
#include <memory>
#include "platform.h"
#if TARGET_OS_IPHONE
void record_frame(int, int) {}
void record_sound(const float *, int) {}
void record_end() {}
void record_take(const char *) {}
float record_time() { return -1; }
#else
// KQ_RECORD=folder: scripts save the picture (60 fps, NAME.mkv) and sound (NAME.f32) of a take, from "rec NAME" to "rec
// off".
#include "video.h"
#include <SDL3/SDL.h>
#include "gl.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

static std::atomic<bool> on;
static FILE *snd;
static std::mutex mx, sx;
static std::condition_variable cv;
static std::string take;
static u64 t0, done, missed;
static std::deque<std::pair<std::vector<u8>, int>> q;
void record_end() {
    if (!on) return;
    {
        std::lock_guard l(mx);
        q.push_back({{}, -1});
    }
    cv.notify_one();
    while (on) SDL_Delay(5);
    std::lock_guard l(sx);
    fclose(snd);
    snd = nullptr;
    logf_("take %s: %llu pictures, %llu late\n", take.c_str(), done, missed);
}
void record_take(const char *name) {
    record_end();
    take = strcmp(name, "off") ? name : "";
    t0 = 0;
}
float record_time() { return take.empty() || !t0 ? -1 : (SDL_GetTicksNS() - t0) / 1e9f; } // how far into the take
void record_frame(int w, int h) { // the finished picture is in the back buffer
    static const char *dir = getenv("KQ_RECORD");
    if (!dir || take.empty()) return;
    static int W, H;
    u64 now = SDL_GetTicksNS();
    if (!t0) {
        t0 = now;
        done = missed = 0;
        W = w;
        H = h;
        std::string d = std::string(dir) + "/" + take;
        {
            std::lock_guard l(sx);
            snd = fopen((d + ".f32").c_str(), "wb");
        }
        on = true;
        std::vector<std::string> words = {
            "ffmpeg",   "-v",       "error",    "-y",      "-f",
            "rawvideo", "-pix_fmt", "bgra",     "-s",      std::to_string(w) + "x" + std::to_string(h),
            "-r",       "60",       "-i",       "-",       "-vf",
            "vflip",    "-c:v",     "libx264",  "-preset", "ultrafast",
            "-qp",      "8",        "-pix_fmt", "yuv444p", d + ".mkv"};
        std::thread([words] {
            {
                Tool to(words);
                for (;;) {
                    std::unique_lock l(mx);
                    cv.wait(l, [] { return !q.empty(); });
                    auto f = std::move(q.front());
                    q.pop_front();
                    l.unlock();
                    if (f.second < 0) break;
                    while (f.second--) to.write(f.first.data(), f.first.size());
                }
            }
            on = false;
        }).detach();
    }
    if (w != W || h != H) return;
    u64 due = (now - t0) * 60 / 1000000000ull + 1;
    if (due <= done) return;
    std::vector<u8> p(w * h * 4);
    glReadPixels(0, 0, w, h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, p.data());
    missed += due - done - 1;
    {
        std::lock_guard l(mx);
        q.push_back({std::move(p), (int)(due - done)});
    }
    done = due;
    cv.notify_one();
}
void record_sound(const float *s, int frames) {
    std::lock_guard l(sx);
    if (snd) fwrite(s, 8, frames, snd);
}
#endif
