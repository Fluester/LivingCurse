#pragma once

#include "lc/core/config.hpp"

namespace lc::hook {

enum class AudioCue {
    BloodswornToll,
    EclipsePulse,
    CountdownTick,
    CountdownWarn
};

class AudioCues {
public:
    static AudioCues& instance() noexcept;

    void play(AudioCue cue, const lc::core::Config& cfg);
    void shutdown() noexcept;
};

} // namespace lc::hook
