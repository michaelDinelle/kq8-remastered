// DirectSound buffers mixed with SDL audio, plus the WinMM timer and joystick calls.
#include "rt.h"
#include "video.h"
#include <SDL3/SDL.h>
#include <mutex>
#include <thread>
#include <atomic>
#include <map>
#include <memory>
#include <unistd.h>

void record_sound(const float *s, int frames);
struct Data {
    u32 p, n;
    ~Data() { gfree(p); }
};
struct Buf {
    std::shared_ptr<Data> d;
    u32 obj, ref, rate, base_rate;
    int ch, bits;
    s32 vol = 0, pan = 0;
    bool play = false, loop = false, primary = false;
    double pos = 0;
    u32 last = ~0u;
    float tap[2][32];
};
static std::recursive_mutex mx;
static std::map<u32, Buf *> bufs;
static u32 dsvt, bvt;
static SDL_AudioStream *as;
static bool hushed; // a film is showing: the game's own sounds wait, music goes on from the same note afterwards
void hush(bool on) {
    std::lock_guard l(mx);
    hushed = on;
    if (on)
        for (auto &[o, b] : bufs)
            if (!b->loop) b->play = false;
}
// Sierra's sounds are 22 kHz or less. Joining their points with straight lines adds metallic tones above 11 kHz; this
// filter adds nothing.
static float fir[1024][32]; // for each place between two points, the weights of the 32 points around it
static void make_fir() {
    auto i0 = [](double x) {
        double s = 1, t = 1;
        for (int k = 1; k < 30; k++) t *= x * x / (4.0 * k * k), s += t;
        return s;
    };
    for (int p = 0; p < 1024; p++) {
        double sum = 0, h[32];
        for (int k = 0; k < 32; k++) {
            double x = k - 15 - p / 1024.0, w = 1 - x * x / 256, a = M_PI * .92 * x;
            h[k] = w <= 0 ? 0 : (fabs(a) < 1e-9 ? 1 : sin(a) / a) * i0(7 * sqrt(w));
            sum += h[k];
        }
        for (int k = 0; k < 32; k++) fir[p][k] = h[k] / sum;
    }
}
static void mix(void *, SDL_AudioStream *s, int need, int) {
    static float out[8192];
    need /= 8;
    while (need > 0) {
        int n = SDL_min(need, 1024);
        memset(out, 0, n * 8);
        {
            std::lock_guard l(mx);
            if (!skipping && !hushed)
                for (auto &[o, b] : bufs)
                    if (b->play && !b->primary) {
                        u32 fs = b->ch * b->bits / 8, fr = b->d->n / fs;
                        double st = b->rate / 44100.0;
                        if (!fr) continue;
                        float v = powf(10, b->vol / 2000.f) * .7f,
                              lv = v * (b->pan > 0 ? powf(10, -b->pan / 2000.f) : 1),
                              rv = v * (b->pan < 0 ? powf(10, b->pan / 2000.f) : 1);
                        auto at = [&](u32 f, int c) {
                            if (f >= fr) {
                                if (!b->loop) return 0.f;
                                f %= fr;
                            }
                            u32 a = b->d->p + f * fs;
                            return b->bits == 16 ? (s16)M16(a + c * 2) / 32768.f : (M8(a + c) - 128) / 128.f;
                        };
                        for (int i = 0; i < n; i++) {
                            u32 f = (u32)b->pos, k = b->last == ~0u ? 32
                                                     : f >= b->last ? f - b->last
                                                     : b->loop      ? f + fr - b->last
                                                                    : 32;
                            k = SDL_min(k, 32u);
                            b->last = f; // points already played are kept: the game may write over them
                            const float *h = fir[(int)((b->pos - f) * 1024)];
                            float y[2] = {};
                            for (int c = 0; c < b->ch; c++) {
                                float *w = b->tap[c];
                                if (k) {
                                    memmove(w, w + k, (32 - k) * 4);
                                    for (u32 j = 32 - k; j < 32; j++) w[j] = f + j < 15 ? 0 : at(f + j - 15, c);
                                }
                                for (int j = 0; j < 32; j++) y[c] += w[j] * h[j];
                            }
                            out[i * 2] += y[0] * lv;
                            out[i * 2 + 1] += y[b->ch - 1] * rv;
                            b->pos += st;
                            if (b->pos >= fr) {
                                if (b->loop)
                                    b->pos -= fr;
                                else {
                                    b->play = false;
                                    b->pos = 0;
                                    break;
                                }
                            }
                        }
                    }
        }
        for (int i = 0; i < n * 2; i++) out[i] = SDL_clamp(out[i], -1.f, 1.f);
        if (static bool lv = getenv("KQ_FPS"); lv) {
            static float pk;
            static int cnt;
            for (int i = 0; i < n * 2; i++) pk = SDL_max(pk, fabsf(out[i]));
            if ((cnt += n) > 44100 * 5) {
                int pl = 0;
                {
                    std::lock_guard l(mx);
                    for (auto &[o, b] : bufs) pl += b->play;
                }
                logf_("audio peak %.2f, %d of %zu buffers playing\n", pk, pl, bufs.size());
                pk = 0;
                cnt = 0;
            }
        }
        record_sound(out, n);
        SDL_PutAudioStreamData(s, out, n * 8);
        need -= n;
    }
}
void sound_ahead(u32 ms) { // move every playing sound on, silently
    std::lock_guard l(mx);
    for (auto &[o, b] : bufs)
        if (b->play && !b->primary) {
            double fr = b->d->n / (b->ch * b->bits / 8);
            b->pos += b->rate * ms / 1000.0;
            if (b->pos >= fr) {
                if (b->loop)
                    b->pos = fmod(b->pos, fr);
                else {
                    b->play = false;
                    b->pos = 0;
                }
            }
        }
}
static u32 make(Buf *b) {
    std::lock_guard l(mx);
    b->obj = gmalloc(16);
    M32(b->obj) = bvt;
    b->ref = 1;
    bufs[b->obj] = b;
    return b->obj;
}
static Buf *B(u32 o) {
    auto i = bufs.find(o);
    if (i == bufs.end()) fatal("bad sound buffer %x", o);
    return i->second;
}
static void fmt(Buf *b, u32 f) {
    b->ch = M16(f + 2);
    b->rate = b->base_rate = M32(f + 4);
    b->bits = M16(f + 14);
}
#define L std::lock_guard l(mx)
#define VT(...) thunk_addr(&native<+[] __VA_ARGS__, true>)
static u32 vtable(std::initializer_list<u32> v) {
    u32 p = gmalloc((u32)v.size() * 4), q = p;
    for (u32 x : v) {
        M32(q) = x;
        q += 4;
    }
    return p;
}
struct Timer {
    std::atomic<bool> stop{false};
};
static std::map<u32, std::shared_ptr<Timer>> timers;

void init_sound() {
    make_fir();
    dsvt = vtable({VT((u32, u32, u32 p)->u32 {
                       M32(p) = 0;
                       return 0x80004002;
                   }),
                   VT((u32)->u32 { return 2; }), VT((u32)->u32 { return 1; }), VT((u32, u32 d, u32 out, u32)->u32 {
                       Buf *b = new Buf;
                       u32 fl = M32(d + 4), n = M32(d + 8), f = M32(d + 16);
                       b->primary = fl & 1;
                       if (b->primary) n = 32768;
                       b->ch = 2;
                       b->bits = 16;
                       b->rate = b->base_rate = 22050;
                       if (f) fmt(b, f);
                       b->d = std::make_shared<Data>(gmalloc(n), n);
                       M32(out) = make(b);
                       return 0;
                   }),
                   VT((u32, u32 p)->u32 {
                       u32 n = M32(p);
                       memset(S(p + 4), 0, n - 4);
                       M32(p + 4) = 0xf5f;
                       M32(p + 8) = 100;
                       M32(p + 12) = 100000;
                       return 0;
                   }),
                   VT((u32, u32 o, u32 out)->u32 {
                       L;
                       Buf *b = new Buf(*B(o));
                       b->play = false;
                       b->pos = 0;
                       b->last = ~0u;
                       M32(out) = make(b);
                       return 0;
                   }),
                   VT((u32, u32, u32)->u32 { return 0; }), VT((u32)->u32 { return 0; }), VT((u32, u32 p)->u32 {
                       M32(p) = 4;
                       return 0;
                   }),
                   VT((u32, u32)->u32 { return 0; }), VT((u32, u32)->u32 { return 0; })});
    bvt = vtable({VT((u32, u32 iid, u32 p)->u32 {
                      M32(p) = 0;
                      logf_("sound buffer interface %08x refused\n", M32(iid));
                      return 0x80004002;
                  }),
                  VT((u32 o)->u32 {
                      L;
                      return ++B(o)->ref;
                  }),
                  VT((u32 o)->u32 {
                      L;
                      Buf *b = B(o);
                      if (--b->ref) return b->ref;
                      bufs.erase(o);
                      delete b;
                      gfree(o);
                      return 0;
                  }),
                  VT((u32 o, u32 p)->u32 {
                      L;
                      M32(p + 4) = 0xE0 | 8;
                      M32(p + 8) = B(o)->d->n;
                      M32(p + 12) = M32(p + 16) = 0;
                      return 0;
                  }),
                  VT((u32 o, u32 a, u32 w)->u32 {
                      L;
                      Buf *b = B(o);
                      u32 fs = b->ch * b->bits / 8, p = (u32)b->pos * fs;
                      if (a) M32(a) = p;
                      if (w) M32(w) = b->play ? (p + b->rate / 100 * fs) % b->d->n : p;
                      return 0;
                  }),
                  VT((u32 o, u32 p, u32 n, u32 w)->u32 {
                      L;
                      Buf *b = B(o);
                      if (p && n >= 16) {
                          M16(p) = 1;
                          M16(p + 2) = b->ch;
                          M32(p + 4) = b->rate;
                          M32(p + 8) = b->rate * b->ch * b->bits / 8;
                          M16(p + 12) = b->ch * b->bits / 8;
                          M16(p + 14) = b->bits;
                          if (n >= 18) M16(p + 16) = 0;
                      }
                      if (w) M32(w) = 18;
                      return 0;
                  }),
                  VT((u32 o, u32 p)->u32 {
                      L;
                      M32(p) = B(o)->vol;
                      return 0;
                  }),
                  VT((u32 o, u32 p)->u32 {
                      L;
                      M32(p) = B(o)->pan;
                      return 0;
                  }),
                  VT((u32 o, u32 p)->u32 {
                      L;
                      M32(p) = B(o)->rate;
                      return 0;
                  }),
                  VT((u32 o, u32 p)->u32 {
                      L;
                      Buf *b = B(o);
                      M32(p) = b->play ? (b->loop ? 5 : 1) : 0;
                      return 0;
                  }),
                  VT((u32, u32, u32)->u32 { return 0; }),
                  VT((u32 o, u32 off, u32 n, u32 p1, u32 n1, u32 p2, u32 n2, u32 fl)->u32 {
                      L;
                      Buf *b = B(o);
                      u32 sz = b->d->n;
                      if (fl & 1) off = (u32)b->pos * b->ch * b->bits / 8;
                      if (fl & 2) n = sz;
                      if (off >= sz || n > sz) return 0x80070057;
                      u32 a = SDL_min(n, sz - off);
                      M32(p1) = b->d->p + off;
                      M32(n1) = a;
                      if (p2) M32(p2) = n > a ? b->d->p : 0;
                      if (n2) M32(n2) = n - a;
                      return 0;
                  }),
                  VT((u32 o, u32, u32, u32 f)->u32 {
                      L;
                      Buf *b = B(o);
                      b->play = true;
                      b->loop = f & 1;
                      return 0;
                  }),
                  VT((u32 o, u32 p)->u32 {
                      L;
                      Buf *b = B(o);
                      b->pos = p / (b->ch * b->bits / 8);
                      return 0;
                  }),
                  VT((u32 o, u32 f)->u32 {
                      L;
                      Buf *b = B(o);
                      if (b->primary) fmt(b, f);
                      return 0;
                  }),
                  VT((u32 o, u32 v)->u32 {
                      L;
                      B(o)->vol = SDL_clamp((s32)v, -10000, 0);
                      return 0;
                  }),
                  VT((u32 o, u32 v)->u32 {
                      L;
                      B(o)->pan = SDL_clamp((s32)v, -10000, 10000);
                      return 0;
                  }),
                  VT((u32 o, u32 v)->u32 {
                      L;
                      Buf *b = B(o);
                      b->rate = v ? v : b->base_rate;
                      return 0;
                  }),
                  VT((u32 o)->u32 {
                      L;
                      B(o)->play = false;
                      return 0;
                  }),
                  VT((u32, u32, u32, u32, u32)->u32 { return 0; }),
                  VT((u32)->u32 { return 0; })});
    STD(
        "DirectSoundCreate", (u32, u32 p, u32)->u32 {
            if (!as) {
                SDL_AudioSpec sp{SDL_AUDIO_F32, 2, 44100};
                sound_ready();
                as = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &sp, mix, 0);
                if (!as) {
                    logf_("audio: %s\n", SDL_GetError());
                    return 0x88780078;
                }
                SDL_ResumeAudioStreamDevice(as);
            }
            u32 o = gmalloc(16);
            M32(o) = dsvt;
            M32(p) = o;
            return 0;
        });
    STD(
        "timeSetEvent", (u32 ms, u32, u32 fn, u32 user, u32 fl)->u32 {
            static u32 id = 0;
            u32 me = ++id;
            auto t = timers[me] = std::make_shared<Timer>();
            if (!ms) ms = 1;
            static u32 tramp = 0;
            (void)tramp;
            struct A {
                u32 ms, fn, user, me;
                bool per;
            };
            A a{ms, fn, user, me, (fl & 1) != 0};
            std::thread([t, a] {
                extern void timer_thread(std::atomic<bool> &, u32, u32, u32, u32, bool);
                timer_thread(t->stop, a.ms, a.fn, a.user, a.me, a.per);
            }).detach();
            return me;
        });
    STD(
        "timeKillEvent", (u32 id)->u32 {
            auto i = timers.find(id);
            if (i == timers.end()) return 97;
            i->second->stop = true;
            timers.erase(i);
            return 0;
        });
    STD("joyGetDevCapsA", (u32, u32, u32)->u32 { return 165; });
    STD("joyGetPosEx", (u32, u32)->u32 { return 167; });
}
