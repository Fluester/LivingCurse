#pragma once

#include "aob_scanner.hpp"
#include "lc/core/adaptation.hpp"
#include "lc/core/director.hpp"
#include "lc/core/gear_rework.hpp"
#include "lc/core/profiler.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace lc::hook {

struct ParamPatchStats {
    bool applied = false;
    size_t rings_patched = 0;
    size_t weapons_patched = 0;
    size_t shields_patched = 0;
    size_t ranged_patched = 0;
    size_t armors_patched = 0;
    bool enemy_scaling_applied = false;
    size_t npcs_scaled = 0;
    size_t enemy_speffects_patched = 0;
    size_t calc_graphs_patched = 0;
    size_t estus_rows_patched = 0;
    bool director_speffects_ok = false;
    bool last_nightmare = false;
};

class ParamPatcher {
public:
    static ParamPatcher& instance() noexcept;

    bool apply_or_restore(
        const ResolvedAddresses& addrs,
        bool enable_gear_rework,
        bool enable_enemy_scaling = false,
        bool is_nightmare = false,
        bool enable_stat_scaling_overhaul = true,
        bool enable_player_buffs = true);
    void restore_player_buff_backups() noexcept;
    bool configure_player_kill_buff_speffect(const lc::core::ActiveKillBuff& buff) noexcept;
    bool configure_eclipse_icon_speffect(lc::core::EclipseType type, float duration_sec) noexcept;
    bool configure_light_armor_perk_speffect() noexcept;
    bool configure_gear_stat_scaling_speffect(const lc::core::ComputedGearScaling& gs) noexcept;
    bool configure_stat_mastery_speffect(const lc::core::StatMasteryBonuses& m) noexcept;
    bool configure_director_enemy_speffects(
        const lc::core::AscendedEnemyScale& mob_scale,
        const lc::core::AscendedEnemyScale& boss_scale) noexcept;
    bool configure_bloodsworn_rank_speffects(
        float phys_def_comp,
        float elem_def_comp,
        double heat_pct = 0.0) noexcept;

    float compute_player_equip_load_ratio(const lc::core::PlayerSnapshot& player) const noexcept;
    std::unordered_map<int32_t, std::u16string> build_ring_fmg_appends() const;
    std::unordered_map<int32_t, std::u16string> build_weapon_fmg_appends() const;
    std::unordered_map<int32_t, std::u16string> build_armor_fmg_appends() const;

    lc::core::DamageType query_weapon_element(int32_t raw_weapon_id) const noexcept;
    lc::core::CatalystKind query_weapon_catalyst(int32_t raw_weapon_id) const noexcept;
    bool query_is_shield(int32_t raw_weapon_id) const noexcept;
    int8_t query_magic_behavior_type(int32_t magic_id) const noexcept;
    lc::core::WeaponClassTweak query_weapon_tweak(int32_t raw_weapon_id) const noexcept;
    bool query_weapon_is_special_plus5(int32_t raw_weapon_id) const noexcept;
    lc::core::ArmorWeightClass query_armor_class(int32_t raw_armor_id) const noexcept;
    int32_t query_npc_base_hp(int32_t npc_param_id) const noexcept;
    int32_t query_npc_unscaled_hp(int32_t npc_param_id) const noexcept;
    int32_t query_npc_get_soul(int32_t npc_param_id) const noexcept;
    float query_npc_head_height(int32_t npc_param_id) const noexcept;
    ParamPatchStats stats() const noexcept;
};

} // namespace lc::hook
