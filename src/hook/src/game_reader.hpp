#pragma once

#include "aob_scanner.hpp"
#include "lc/core/projection.hpp"
#include "lc/core/world_state.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace lc::hook {

lc::core::WorldStateSnapshot read_world_state(const ResolvedAddresses& addrs);

struct LiveActorState {
    lc::core::Vec3 pos{};
    int32_t hp = 0;
    int32_t max_hp = 0;
};

bool read_active_camera(const ResolvedAddresses& addrs, lc::core::CameraFrame& out_cam) noexcept;
bool read_player_world_pos_live(const ResolvedAddresses& addrs, lc::core::Vec3& out_pos) noexcept;
uint32_t read_locked_handle_live(const ResolvedAddresses& addrs) noexcept;
void read_live_actor_states(
    const ResolvedAddresses& addrs,
    const std::vector<uintptr_t>& requested_ptrs,
    std::unordered_map<uintptr_t, LiveActorState>& out_states,
    bool allow_zero_hp = false) noexcept;

bool is_actor_alive_in_world(const ResolvedAddresses& addrs, uintptr_t chr_ptr, bool allow_zero_hp = false) noexcept;

bool invoke_apply_sp_effect(
    const ResolvedAddresses& addrs,
    uintptr_t target_chr,
    int32_t sp_effect_id,
    uintptr_t source_chr);

bool invoke_add_souls(const ResolvedAddresses& addrs, int32_t amount);

bool read_enemy_hp(uintptr_t chr_ptr, int32_t& out_hp, int32_t& out_max_hp) noexcept;
bool write_enemy_hp_boost(uintptr_t chr_ptr, int32_t new_max_hp, int32_t new_hp) noexcept;
bool write_enemy_hp_only(uintptr_t chr_ptr, int32_t new_hp) noexcept;
bool write_enemy_team_type(uintptr_t chr_ptr, int32_t new_team_type) noexcept;
bool kill_enemy_for_test(uintptr_t chr_ptr) noexcept;

bool write_enemy_anim_speed(uintptr_t chr_ptr, float speed) noexcept;
bool write_enemy_yaw(uintptr_t chr_ptr, float yaw) noexcept;

bool write_player_stamina_burst(uintptr_t player_chr, int32_t amount) noexcept;
bool write_player_stamina_drain(uintptr_t player_chr, int32_t amount) noexcept;
bool write_player_fp_drain(uintptr_t player_chr, int32_t amount) noexcept;
bool write_player_fp_restore(uintptr_t player_chr, int32_t amount) noexcept;
bool read_player_status_gauge(uintptr_t player_chr, bool is_frost, int32_t& out_cur, int32_t& out_max) noexcept;
bool write_player_status_buildup(uintptr_t player_chr, bool is_frost, float delta) noexcept;
bool write_player_hp_heal(uintptr_t player_chr, int32_t amount) noexcept;
// Strictly refuses to damage non-hostile NPCs (team_type checked against is_hostile_team_type unless is_player).
bool apply_blast_damage_safe(
    uintptr_t chr_ptr,
    int32_t team_type,
    bool is_player,
    int32_t damage,
    int32_t& out_actual_damage,
    int32_t min_hp = 0) noexcept;

} // namespace lc::hook
