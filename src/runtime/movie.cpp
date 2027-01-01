// The three big cutscenes. Replaces the game's own player (0x4821e0), which leaves Glide for DirectDraw. They are Indeo films under the names
// W32*.dll, which no system plays any more: tools/films.py turns them into films/W32*.mp4, and their sound into W32*.m4a (or .wav, for Windows), next to the program.
#include "film.h"
#include "menu.h"
#include "touch.h"
#include "video.h"
#include <SDL3/SDL.h>

void hush(bool on); // sound.cpp
bool take_key();    // a key or mouse press happened since the last call
bool film;

void play_avi(Ctx *c) { // thiscall (const char *file, int skippable); Sierra let only the first one be skipped, here all can
    const char *base = SDL_GetBasePath(), *name = S(M32(c->r[ESP] + 4));
    std::string file = host_path(name);
    file = file.substr(file.rfind('/') + 1);
    file = std::string(base ? base : "") + "films/" + file.substr(0, file.rfind('.'));
    auto m = open_film(file + ".mp4");
    logf_("movie %s%s\n", name, m ? "" : " cannot be opened");
    SDL_AudioStream *sound = nullptr;
    SDL_AudioSpec spec;
    Uint8 *data;
    if (Uint32 n; m && (film_sound(file + ".m4a", spec, data, n) || SDL_LoadWAV((file + ".wav").c_str(), &spec, &data, &n))) { // short films: all the sound at once
        sound_ready();
        if ((sound = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, 0, 0)))
            SDL_PutAudioStreamData(sound, data, (int)n);
        SDL_free(data);
    }
    take_key();
    if (m) {
        hush(true);
        film = true;
        bool more = m->next();
        u64 t0 = SDL_GetTicksNS();
        if (sound) SDL_ResumeAudioStreamDevice(sound);
        for (; more; more = m->next()) {
            u64 before = SDL_GetTicksNS();
            bool key = take_key();
            u64 now = SDL_GetTicksNS();
            if (key) {
                logf_("film skipped\n");
                break;
            }
            if (now - before > 300000000ull) t0 += now - before; // the app was away
            u64 at = t0 + (u64)(m->due * 1e9);
            if (at > now) {
                Unlocked u;
                SDL_DelayPrecise(at - now);
            }
            if (now >= at + 200000000ull) continue; // far behind: leave some out
            // All three films are 568x320 pictures framed in black: show the picture alone.
            bool framed = !set.original && m->w == 640 && m->h == 480;
            if (framed) show_frame(m->px.data() + (80 * 640 + 36) * 4, 568, 320, 640 * 4);
            else show_frame(m->px.data(), m->w, m->h, m->w * 4);
        }
    }
    film = false;
    if (sound) SDL_DestroyAudioStream(sound);
    hush(false);
    c->r[EAX] = 0;
    c->r[ESP] += 12;
}
void init_movie() {
    STD(
        "AVIFileOpenA", (u32 p, u32, u32, u32)->u32 {
            if (p) M32(p) = 0;
            return 0x80044066;
        });
    STD("AVIFileRelease", (u32)->u32 { return 0; });
    STD("AVIStreamRelease", (u32)->u32 { return 0; });
}
