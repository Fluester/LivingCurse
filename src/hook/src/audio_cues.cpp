#include "audio_cues.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include <windows.h>
#include <mmsystem.h>

namespace lc::hook {

namespace {

constexpr uint32_t kSampleRate = 22050;
constexpr double kTwoPi = 6.28318530717958647692;

std::vector<uint8_t> build_wav(const std::vector<float>& samples) {
    const uint32_t num_samples = static_cast<uint32_t>(samples.size());
    const uint32_t data_bytes = num_samples * sizeof(int16_t);
    const uint32_t riff_size = 36u + data_bytes;

    std::vector<uint8_t> buf(44u + data_bytes);
    auto write_u32 = [&](size_t off, uint32_t v) { std::memcpy(buf.data() + off, &v, 4); };
    auto write_u16 = [&](size_t off, uint16_t v) { std::memcpy(buf.data() + off, &v, 2); };

    std::memcpy(buf.data() + 0, "RIFF", 4);
    write_u32(4, riff_size);
    std::memcpy(buf.data() + 8, "WAVE", 4);
    std::memcpy(buf.data() + 12, "fmt ", 4);
    write_u32(16, 16u);                  // PCM fmt chunk size
    write_u16(20, 1u);                   // AudioFormat = PCM
    write_u16(22, 1u);                   // Mono
    write_u32(24, kSampleRate);          // SampleRate
    write_u32(28, kSampleRate * 2u);     // ByteRate
    write_u16(32, 2u);                   // BlockAlign
    write_u16(34, 16u);                  // BitsPerSample
    std::memcpy(buf.data() + 36, "data", 4);
    write_u32(40, data_bytes);

    for (uint32_t i = 0; i < num_samples; ++i) {
        const float clamped = std::clamp(samples[i], -1.0f, 1.0f);
        const int16_t s16 = static_cast<int16_t>(std::lround(clamped * 32000.0f));
        std::memcpy(buf.data() + 44u + static_cast<size_t>(i) * 2u, &s16, 2);
    }
    return buf;
}

std::vector<float> synth_cue(AudioCue cue) {
    switch (cue) {
        case AudioCue::BloodswornToll: {
            // Deep ominous bell toll (82 Hz + 123 Hz + 164 Hz dark harmonics, 1.1s decay)
            const uint32_t n = static_cast<uint32_t>(kSampleRate * 1.10);
            std::vector<float> out(n);
            for (uint32_t i = 0; i < n; ++i) {
                const double t = static_cast<double>(i) / kSampleRate;
                const double atk = std::min(1.0, t / 0.015);
                const double env = atk * std::exp(-t * 2.7);
                const double w = 0.55 * std::sin(kTwoPi * 82.4 * t) +
                                 0.30 * std::sin(kTwoPi * 123.6 * t) +
                                 0.15 * std::sin(kTwoPi * 164.8 * t);
                out[i] = static_cast<float>(0.65 * env * w);
            }
            return out;
        }
        case AudioCue::EclipsePulse: {
            // Low resonant sub-swell (65 Hz + 98 Hz, 0.85s)
            const uint32_t n = static_cast<uint32_t>(kSampleRate * 0.85);
            std::vector<float> out(n);
            for (uint32_t i = 0; i < n; ++i) {
                const double t = static_cast<double>(i) / kSampleRate;
                const double atk = std::min(1.0, t / 0.12);
                const double dec = std::exp(-std::max(0.0, t - 0.12) * 3.4);
                const double w = 0.68 * std::sin(kTwoPi * 65.4 * t) +
                                 0.32 * std::sin(kTwoPi * 98.0 * t);
                out[i] = static_cast<float>(0.60 * atk * dec * w);
            }
            return out;
        }
        case AudioCue::CountdownTick: {
            // Subtle muted dark tick (175 Hz, 0.08s)
            const uint32_t n = static_cast<uint32_t>(kSampleRate * 0.08);
            std::vector<float> out(n);
            for (uint32_t i = 0; i < n; ++i) {
                const double t = static_cast<double>(i) / kSampleRate;
                const double env = std::min(1.0, t / 0.005) * std::exp(-t * 42.0);
                out[i] = static_cast<float>(0.38 * env * std::sin(kTwoPi * 175.0 * t));
            }
            return out;
        }
        case AudioCue::CountdownWarn: {
            // Low warning pulse right before detonation (110 Hz + 146 Hz, 0.24s)
            const uint32_t n = static_cast<uint32_t>(kSampleRate * 0.24);
            std::vector<float> out(n);
            for (uint32_t i = 0; i < n; ++i) {
                const double t = static_cast<double>(i) / kSampleRate;
                const double env = std::min(1.0, t / 0.010) * std::exp(-t * 11.0);
                const double w = 0.65 * std::sin(kTwoPi * 110.0 * t) +
                                 0.35 * std::sin(kTwoPi * 146.8 * t);
                out[i] = static_cast<float>(0.55 * env * w);
            }
            return out;
        }
    }
    return {};
}

std::vector<uint8_t> scale_wav(const std::vector<float>& base, float vol) {
    std::vector<float> scaled(base.size());
    for (size_t i = 0; i < base.size(); ++i) {
        scaled[i] = base[i] * vol;
    }
    return build_wav(scaled);
}

std::mutex g_audio_mutex;
std::vector<float> g_audio_base[4];
bool g_audio_inited = false;
bool g_audio_shutdown = false;
int g_active_priority = -1;
uint64_t g_active_until_ms = 0;
uint64_t g_last_cue_ms[4]{};
// Heap-allocated so process-exit teardown (lpReserved != nullptr) never destroys the active WAV
// buffer while winmm.dll plays asynchronously; freed explicitly in AudioCues::shutdown().
std::vector<uint8_t>* g_active_wav = nullptr;

int cue_priority(AudioCue cue) noexcept {
    switch (cue) {
        case AudioCue::BloodswornToll: return 3;
        case AudioCue::EclipsePulse:   return 2;
        case AudioCue::CountdownWarn:  return 1;
        case AudioCue::CountdownTick:  return 0;
    }
    return 0;
}

uint64_t cue_duration_ms(AudioCue cue) noexcept {
    switch (cue) {
        case AudioCue::BloodswornToll: return 1100ULL;
        case AudioCue::EclipsePulse:   return 850ULL;
        case AudioCue::CountdownWarn:  return 240ULL;
        case AudioCue::CountdownTick:  return 80ULL;
    }
    return 80ULL;
}

} // namespace

AudioCues& AudioCues::instance() noexcept {
    static AudioCues s;
    return s;
}

void AudioCues::play(AudioCue cue, const lc::core::Config& cfg) {
    if (!cfg.audio_cues || cfg.audio_volume <= 0.01) {
        return;
    }

    std::lock_guard<std::mutex> lock(g_audio_mutex);
    if (g_audio_shutdown) {
        return;
    }
    if (!g_audio_inited) {
        g_audio_base[0] = synth_cue(AudioCue::BloodswornToll);
        g_audio_base[1] = synth_cue(AudioCue::EclipsePulse);
        g_audio_base[2] = synth_cue(AudioCue::CountdownTick);
        g_audio_base[3] = synth_cue(AudioCue::CountdownWarn);
        g_audio_inited = true;
    }

    const size_t idx = static_cast<size_t>(cue);
    if (idx >= 4 || g_audio_base[idx].empty()) {
        return;
    }

    const uint64_t now_ms = GetTickCount64();
    const int prio = cue_priority(cue);
    // Do not let lower-priority cues cut off active BloodswornToll or EclipsePulse cues.
    if (now_ms < g_active_until_ms && prio < g_active_priority) {
        return;
    }
    // Anti-spam guard on repeated CountdownTick cues.
    if (cue == AudioCue::CountdownTick && g_last_cue_ms[idx] > 0 && (now_ms - g_last_cue_ms[idx]) < 60ULL) {
        return;
    }

    const float vol = static_cast<float>(std::clamp(cfg.audio_volume, 0.0, 1.0));
    PlaySoundW(nullptr, nullptr, 0); // Stop any prior cue before replacing buffer
    if (g_active_wav == nullptr) {
        g_active_wav = new std::vector<uint8_t>();
    }
    *g_active_wav = scale_wav(g_audio_base[idx], vol);
    g_active_priority = prio;
    g_active_until_ms = now_ms + cue_duration_ms(cue);
    g_last_cue_ms[idx] = now_ms;
    PlaySoundW(reinterpret_cast<LPCWSTR>(g_active_wav->data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

void AudioCues::shutdown() noexcept {
    std::lock_guard<std::mutex> lock(g_audio_mutex);
    g_audio_shutdown = true;
    PlaySoundW(nullptr, nullptr, 0);
    delete g_active_wav;
    g_active_wav = nullptr;
}

} // namespace lc::hook
