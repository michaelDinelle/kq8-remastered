// macOS and iPadOS: AVFoundation.
#include "film.h"
#import <AVFoundation/AVFoundation.h>

struct AppleFilm : Film {
    AVAssetReader *__strong reader;
    AVAssetReaderTrackOutput *__strong track;
    bool next() override {
        @autoreleasepool {
            while (CMSampleBufferRef b = [track copyNextSampleBuffer]) {
                CVImageBufferRef i = CMSampleBufferGetImageBuffer(b);
                CMTime d = CMSampleBufferGetDuration(b);
                due = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(b));
                if (CMTIME_IS_NUMERIC(d) && d.value) lasts = CMTimeGetSeconds(d);
                if (i) {
                    CVPixelBufferLockBaseAddress(i, kCVPixelBufferLock_ReadOnly);
                    w = (int)CVPixelBufferGetWidth(i), h = (int)CVPixelBufferGetHeight(i);
                    px.resize(w * h * 4);
                    auto *from = (const u8 *)CVPixelBufferGetBaseAddress(i);
                    size_t row = CVPixelBufferGetBytesPerRow(i);
                    for (int y = 0; y < h; y++) memcpy(&px[y * w * 4], from + y * row, w * 4);
                    CVPixelBufferUnlockBaseAddress(i, kCVPixelBufferLock_ReadOnly);
                }
                CFRelease(b);
                if (i) return true;
            }
        }
        return false;
    }
    ~AppleFilm() { [reader cancelReading]; }
};
std::unique_ptr<Film> open_film(const std::string &file) {
    @autoreleasepool {
        auto f = std::make_unique<AppleFilm>();
        AVAsset *a = [AVURLAsset assetWithURL:[NSURL fileURLWithPath:@(file.c_str())]];
        AVAssetTrack *t = [a tracksWithMediaType:AVMediaTypeVideo].firstObject;
        if (!t || !(f->reader = [AVAssetReader assetReaderWithAsset:a error:nil])) return nullptr;
        f->track = [AVAssetReaderTrackOutput
            assetReaderTrackOutputWithTrack:t
                             outputSettings:@{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)}];
        [f->reader addOutput:f->track];
        if (![f->reader startReading]) return nullptr;
        return f;
    }
}
bool film_sound(const std::string &file, SDL_AudioSpec &spec, Uint8 *&data, Uint32 &size) {
    @autoreleasepool {
        AVAudioFile *f = [[AVAudioFile alloc] initForReading:[NSURL fileURLWithPath:@(file.c_str())]
                                                commonFormat:AVAudioPCMFormatInt16
                                                 interleaved:YES
                                                       error:nil];
        AVAudioPCMBuffer *b = f ? [[AVAudioPCMBuffer alloc] initWithPCMFormat:f.processingFormat frameCapacity:(AVAudioFrameCount)f.length] : nil;
        if (!b || ![f readIntoBuffer:b error:nil]) return false;
        spec = {SDL_AUDIO_S16LE, (int)f.processingFormat.channelCount, (int)f.processingFormat.sampleRate};
        size = b.frameLength * spec.channels * 2;
        if (!(data = (Uint8 *)SDL_malloc(size))) return false;
        memcpy(data, b.int16ChannelData[0], size);
        return true;
    }
}
