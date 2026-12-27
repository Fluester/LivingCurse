#include "tae_reader.hpp"

#include <cstring>

namespace lc::hook {

namespace {

bool contains_ci(const std::string& hay, const char* needle) noexcept {
    const size_t nlen = std::strlen(needle);
    if (nlen == 0 || hay.size() < nlen) {
        return false;
    }
    for (size_t i = 0; i + nlen <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < nlen; ++j) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

bool is_attack_animation(const lc::core::ActorSnapshot& actor) noexcept {
    if (actor.anim_id >= 3000 && actor.anim_id < 4000) {
        return true;
    }
    if (contains_ci(actor.anim_name, "attack") ||
        contains_ci(actor.anim_name, "combo") ||
        contains_ci(actor.anim_name, "atk") ||
        contains_ci(actor.anim_name, "slash") ||
        contains_ci(actor.anim_name, "swing") ||
        contains_ci(actor.anim_name, "thrust")) {
        return true;
    }
    return false;
}

} // namespace

TaeAttackWindow read_enemy_tae_window(const lc::core::ActorSnapshot& actor) noexcept {
    TaeAttackWindow win{};
    win.anim_time = actor.anim_time;
    win.max_time = actor.anim_max_time;

    if (!is_attack_animation(actor)) {
        return win;
    }

    win.in_attack = true;
    const float max_t = actor.anim_max_time > 0.15f ? actor.anim_max_time : 1.0f;
    const float cur_t = actor.anim_time >= 0.0f ? actor.anim_time : 0.0f;

    // Normalized TAE anim_time / max_anim_time window
    win.hit_start = max_t * 0.42f;
    win.hit_end = max_t * 0.65f;
    win.source = "tae_time";

    // 3-4 frames @ 30fps lead before hitbox activation
    const float windup_end = win.hit_start > 0.12f ? (win.hit_start - 0.12f) : (win.hit_start * 0.85f);
    if (cur_t < windup_end) {
        win.phase = lc::core::EnemyAnimPhase::Windup;
    } else if (cur_t <= win.hit_end) {
        win.phase = lc::core::EnemyAnimPhase::HitboxRelease;
    } else {
        win.phase = lc::core::EnemyAnimPhase::Recovery;
    }

    return win;
}

} // namespace lc::hook
