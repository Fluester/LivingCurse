#pragma once

#include "lc/core/adaptation.hpp"
#include "lc/core/world_state.hpp"

namespace lc::hook {

struct TaeAttackWindow {
    bool in_attack = false;
    lc::core::EnemyAnimPhase phase = lc::core::EnemyAnimPhase::Idle;
    float anim_time = 0.0f;
    float max_time = 0.0f;
    float hit_start = 0.0f;
    float hit_end = 0.0f;
    const char* source = "none";
};

TaeAttackWindow read_enemy_tae_window(const lc::core::ActorSnapshot& actor) noexcept;

} // namespace lc::hook
