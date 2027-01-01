// Windows: Media Foundation.
#ifdef _WIN32
#include "film.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

template <class T> struct Com { // lets go of it at the end
    T *p = nullptr;
    ~Com() {
        if (p) p->Release();
    }
    T *operator->() { return p; }
    T **operator&() { return &p; }
};
struct WindowsFilm : Film {
    Com<IMFSourceReader> reader;
    int down = 0;            // how many rows the decoder keeps: a few more than are shown
    bool from_below = false; // the lowest row comes first
    bool measure() {
        Com<IMFMediaType> t;
        UINT64 size = 0;
        if (FAILED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &t))) return false;
        if (FAILED(t->GetUINT64(MF_MT_FRAME_SIZE, &size))) return false;
        w = (int)(size >> 32), h = down = (int)(u32)size;
        from_below =
            (INT32)MFGetAttributeUINT32(t.p, MF_MT_DEFAULT_STRIDE, 1) < 0; // not every decoder is right about its size
        MFVideoArea a;
        if (SUCCEEDED(t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8 *)&a, sizeof a, nullptr)) && a.Area.cx > 0)
            w = a.Area.cx, h = a.Area.cy;
        return true;
    }
    bool next() override {
        for (;;) {
            DWORD flags = 0;
            LONGLONG at = 0, d = 0;
            Com<IMFSample> s;
            Com<IMFMediaBuffer> b;
            if (FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &at, &s)))
                return false;
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) return false;
            if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) && !measure()) return false;
            if (!s.p || FAILED(s->ConvertToContiguousBuffer(&b))) continue;
            BYTE *from;
            DWORD n;
            if (FAILED(b->Lock(&from, nullptr, &n))) return false;
            size_t row = n / down;
            bool whole = row >= (size_t)w * 4;
            px.resize(w * h * 4);
            for (int y = 0; whole && y < h; y++)
                memcpy(&px[y * w * 4], from + (from_below ? down - 1 - y : y) * row, w * 4);
            b->Unlock();
            if (!whole) return false;
            due = at / 1e7;
            if (SUCCEEDED(s->GetSampleDuration(&d)) && d > 0) lasts = d / 1e7;
            return true;
        }
    }
};
std::unique_ptr<Film> open_film(const std::string &file) {
    static HRESULT ready = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); // a thread of our own needs it; for the main one SDL has seen to it
    wchar_t name[1024];
    if (FAILED(ready) || !MultiByteToWideChar(CP_UTF8, 0, file.c_str(), -1, name, 1024)) return nullptr;
    auto f = std::make_unique<WindowsFilm>();
    Com<IMFAttributes> a;
    Com<IMFMediaType> t;
    MFCreateAttributes(&a, 1);
    a->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE); // or it would not turn the picture into RGB
    if (FAILED(MFCreateSourceReaderFromURL(name, a.p, &f->reader))) return nullptr;
    MFCreateMediaType(&t);
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (FAILED(f->reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, t.p)) || !f->measure())
        return nullptr;
    return f;
}
bool film_sound(const std::string &, SDL_AudioSpec &, Uint8 *&, Uint32 &) { return false; }
#endif
