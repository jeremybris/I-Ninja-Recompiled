// mixer output through SDL, what xaudio2.cpp is on Windows
#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <future>
#include <thread>
#include <vector>

#include "audio/audio.h"
#include "core/log.h"

namespace audio {

namespace {

// the console's stereo downmix in the DOLBY image: centre and back pair at -3 dB, no sub
constexpr float kCentreFold = 0.707f;
constexpr float kBackFold = 0.707f;
constexpr uint32_t kFrames = kRate / 100;  // 10 ms
constexpr uint32_t kRetryBlocks = 100;     // a second between tries to open a device
constexpr uint32_t kMinQueued = 3;         // blocks kept ahead of the device
constexpr uint32_t kMaxQueued = 10;

std::atomic<bool> g_surround{false};
std::atomic<bool> g_mono{false};
std::atomic<uint32_t> g_mode{kOutputAuto};
std::atomic<bool> g_mode_changed{false};

struct Output {
    SDL_AudioStream* stream = nullptr;
    int channels = 2;  // what the stream takes: the six bins as they are, or the front pair
};

const char* OutputName() {
    if (g_mono) return "mono";
    return g_surround ? "5.1" : "stereo";
}

void Close(Output& out) {
    if (out.stream) SDL_DestroyAudioStream(out.stream);
    out = Output{};
}

// SDL's 5.1 order is the bins' own: front left, front right, centre, sub, back left, back right
bool Open(Output& out) {
    SDL_AudioSpec device{};
    int device_channels = 2;
    if (SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &device, nullptr)) device_channels = device.channels;
    uint32_t mode = g_mode;
    g_surround = mode == kOutputSurround || (mode == kOutputAuto && device_channels >= 6);
    g_mono = mode == kOutputMono;
    // a 5.1 mix on a device without 5.1 speakers is folded to stereo
    out.channels = g_surround && device_channels >= 6 ? int(kChannels) : 2;
    SDL_AudioSpec spec{SDL_AUDIO_F32, out.channels, int(kRate)};
    out.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!out.stream) return false;
    SDL_ResumeAudioStreamDevice(out.stream);
    LOGR("audio: %s output, %d device channels", OutputName(), device_channels);
    return true;
}

// L = FL + kCentreFold C + kBackFold BL and R = FR + kCentreFold C + kBackFold BR without the sub. Mono hears the
// average of the two, as the console's mono downmix.
void FoldToStereo(const float* in, float* out, uint32_t frames, bool mono) {
    for (uint32_t i = 0; i < frames; i++, in += kChannels, out += 2) {
        float left = in[0] + kCentreFold * in[2] + kBackFold * in[4];
        float right = in[1] + kCentreFold * in[2] + kBackFold * in[5];
        if (mono) left = right = (left + right) * 0.5f;
        out[0] = left;
        out[1] = right;
    }
}

// with no device the mix still runs at its rate, so the title's sounds play out and end
void RenderUnheard(const std::function<void(float*, uint32_t)>& render) {
    std::vector<float> buf(kFrames * kChannels);
    auto start = std::chrono::steady_clock::now();
    for (uint32_t done = 0; done < kRetryBlocks;) {
        auto due = std::chrono::steady_clock::now() - start;
        for (; done < kRetryBlocks && done * std::chrono::milliseconds(10) < due; done++) render(buf.data(), kFrames);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

// false when the device went or the output setting changed: the caller opens it again
void Pump(Output& out, const std::function<void(float*, uint32_t)>& render) {
    std::vector<float> mix(kFrames * kChannels), stereo(kFrames * 2);
    const int block = int(kFrames * uint32_t(out.channels) * sizeof(float));
    uint32_t depth = kMinQueued;
    for (uint32_t n = 0;; ) {
        if (g_mode_changed.exchange(false)) return;
        int queued = SDL_GetAudioStreamQueued(out.stream);
        if (queued < 0 || SDL_AudioStreamDevicePaused(out.stream)) {
            LOGR("audio: output device lost, reopening");
            return;
        }
        // a starved stream crackles: keep one block more each time, up to kMaxQueued
        if (n && !queued && depth < kMaxQueued) {
            depth++;
            LOGI("audio: output starved, queueing %u ms", depth * 10);
        }
        if (queued >= int(depth) * block) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        render(mix.data(), kFrames);
        if (out.channels == int(kChannels)) {
            SDL_PutAudioStreamData(out.stream, mix.data(), block);
        } else {
            FoldToStereo(mix.data(), stereo.data(), kFrames, g_mono);
            SDL_PutAudioStreamData(out.stream, stereo.data(), block);
        }
        n++;
    }
}

}  // namespace

bool IsSurround() { return g_surround; }

bool IsMono() { return g_mono; }

void SetOutputMode(uint32_t mode) {
    if (g_mode.exchange(mode) != mode) g_mode_changed = true;
}

void StartOutput(std::function<void(float*, uint32_t)> render) {
    std::promise<void> opened;
    std::future<void> known = opened.get_future();
    std::thread([render, opened = std::move(opened)]() mutable {
        Output out;
        bool ok = SDL_InitSubSystem(SDL_INIT_AUDIO) && Open(out);
        opened.set_value();
        if (!ok) LOGE("audio: no output device, no sound: %s", SDL_GetError());
        for (;;) {
            if (ok) {
                Pump(out, render);
                Close(out);
            } else {
                RenderUnheard(render);
            }
            ok = SDL_WasInit(SDL_INIT_AUDIO) && Open(out);
        }
    }).detach();
    known.wait();
}

}  // namespace audio
