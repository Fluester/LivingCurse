#include "lc/core/world_state.hpp"

#include <cmath>
#include <cstdio>

namespace lc::core {

MapId MapId::from_u32(uint32_t raw) noexcept {
    MapId id;
    id.area = static_cast<uint8_t>((raw >> 24) & 0xFFu);
    id.block = static_cast<uint8_t>((raw >> 16) & 0xFFu);
    id.region = static_cast<uint8_t>((raw >> 8) & 0xFFu);
    id.index = static_cast<uint8_t>(raw & 0xFFu);
    return id;
}

std::string MapId::format() const {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "m%02u_%02u_%02u_%02u", area, block, region, index);
    return std::string(buf);
}

bool MapId::is_valid() const noexcept {
    return area != 0;
}

bool MapId::is_firelink() const noexcept {
    return area == 40 && block == 0 && region == 0 && index == 0;
}

float Vec3::distance_to(const Vec3& other) const noexcept {
    const float dx = x - other.x;
    const float dy = y - other.y;
    const float dz = z - other.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

const char* to_string(SafeZoneReason reason) noexcept {
    switch (reason) {
        case SafeZoneReason::None: return "None";
        case SafeZoneReason::NotInWorld: return "NotInWorld";
        case SafeZoneReason::Loading: return "Loading";
        case SafeZoneReason::FirelinkShrine: return "FirelinkShrine";
        case SafeZoneReason::Cutscene: return "Cutscene";
        case SafeZoneReason::Dialogue: return "Dialogue";
        case SafeZoneReason::BonfireRest: return "BonfireRest";
    }
    return "Unknown";
}

bool is_bonfire_anim_id(int32_t anim_id) noexcept {
    return anim_id >= 68000 && anim_id <= 68101;
}

bool is_firelink_shrine_interior(const MapId& map_id, const Vec3& pos) noexcept {
    if (!map_id.is_firelink()) {
        return false;
    }
    // Firelink Shrine interior & courtyard bounds inside m40_00_00_00.
    // Bonfire center is approx (269.6, -56.3, 605.4).
    // Cemetery of Ash & Iudex Gundyr arena lie outside (X < 225 / Z < 565) and remain active combat zones.
    return pos.x >= 225.0f && pos.x <= 325.0f &&
           pos.y >= -72.0f && pos.y <= 10.0f &&
           pos.z >= 565.0f && pos.z <= 665.0f;
}

bool is_hostile_team_type(int32_t team_type) noexcept {
    // Strict allowlist based on DS3 TeamType definitions in refs/TGA-DS3:
    //   6: Enemy
    //   7: Boss
    //   9: AngryFriend
    //  11: BloodChild
    //  13: Dragon
    //  16: Dark Spirit
    //  17: Watchdog of Farron
    //  18: Aldrich Faithful
    //  24: Darkwraiths
    //  27: Hostile NPC
    //  32: Mad Spirit
    //  33: Giant crabs / Lothric Castle dragons
    // Strictly excluded: 0 (None), 1 (Host), 2 (Phantom), 3 (Black Phantom npc ally edge),
    //   4 (Hollow - can include passive), 8 (Friend), 10 (DecoyEnemy), 12 (BattleFriend), 26 (NPC).
    switch (team_type) {
        case 6:
        case 7:
        case 9:
        case 11:
        case 13:
        case 16:
        case 17:
        case 18:
        case 24:
        case 27:
        case 32:
        case 33:
            return true;
        default:
            return false;
    }
}

const ActorSnapshot* select_priority_target(const WorldStateSnapshot& snap) noexcept {
    if (snap.locked_target_ptr != 0) {
        for (const auto& a : snap.nearby_hostiles) {
            if (a.chr_ptr == snap.locked_target_ptr) {
                return &a;
            }
        }
    }
    for (const auto& a : snap.nearby_hostiles) {
        if (a.is_locked) {
            return &a;
        }
    }
    if (snap.nearest_hostile.has_value()) {
        return &(*snap.nearest_hostile);
    }
    return nullptr;
}

SafeZoneReason evaluate_safe_zone(const WorldStateSnapshot& snap) noexcept {
    if (!snap.in_world) {
        return SafeZoneReason::NotInWorld;
    }
    if (snap.is_loading || snap.is_fading || !snap.map_id.is_valid()) {
        return SafeZoneReason::Loading;
    }
    if (is_firelink_shrine_interior(snap.map_id, snap.player.pos)) {
        return SafeZoneReason::FirelinkShrine;
    }
    if (snap.is_cutscene) {
        return SafeZoneReason::Cutscene;
    }
    if (snap.is_dialogue_open) {
        return SafeZoneReason::Dialogue;
    }
    if (snap.is_bonfire_resting || is_bonfire_anim_id(snap.player.anim_id)) {
        return SafeZoneReason::BonfireRest;
    }
    return SafeZoneReason::None;
}

bool is_safe_zone(const WorldStateSnapshot& snap) noexcept {
    return evaluate_safe_zone(snap) != SafeZoneReason::None;
}

nlohmann::json snapshot_to_json(const WorldStateSnapshot& snap) {
    const SafeZoneReason reason = evaluate_safe_zone(snap);
    char ptr_buf[32]{};
    std::snprintf(ptr_buf, sizeof(ptr_buf), "0x%llX", static_cast<unsigned long long>(snap.player.chr_ptr));
    char lptr_buf[32]{};
    std::snprintf(lptr_buf, sizeof(lptr_buf), "0x%llX", static_cast<unsigned long long>(snap.locked_target_ptr));

    nlohmann::json j = {
        {"in_world", snap.in_world},
        {"is_loading", snap.is_loading},
        {"is_fading", snap.is_fading},
        {"is_cutscene", snap.is_cutscene},
        {"is_dialogue_open", snap.is_dialogue_open},
        {"is_bonfire_resting", snap.is_bonfire_resting},
        {"menu_man_open", snap.menu_man_open},
        {"new_menu_open", snap.new_menu_open},
        {"talk_id", snap.talk_id},
        {"locked_target_ptr", lptr_buf},
        {"sprj_remo_id", snap.sprj_remo_id},
        {"clear_count", snap.clear_count},
        {"map_id", snap.map_id.format()},
        {"area", snap.map_id.area},
        {"block", snap.map_id.block},
        {"safe_zone", reason != SafeZoneReason::None},
        {"safe_zone_reason", to_string(reason)},
        {"hostile_count", snap.hostile_count},
        {"total_actors_scanned", snap.total_actors_scanned},
        {"player", {
            {"chr_ptr", ptr_buf},
            {"hp", snap.player.hp},
            {"max_hp", snap.player.max_hp},
            {"fp", snap.player.fp},
            {"max_fp", snap.player.max_fp},
            {"stamina", snap.player.stamina},
            {"max_stamina", snap.player.max_stamina},
            {"estus_max", snap.player.estus_max},
            {"ashen_estus_max", snap.player.ashen_estus_max},
            {"souls", snap.player.souls},
            {"anim_id", snap.player.anim_id},
            {"anim_name", snap.player.anim_name},
            {"is_iframes", snap.player.is_iframes},
            {"is_parry", snap.player.is_parry},
            {"is_guarding", snap.player.is_guarding},
            {"right_weapon_id", snap.player.right_hand_weapon_id},
            {"left_weapon_id", snap.player.left_hand_weapon_id},
            {"active_spell_id", snap.player.active_spell_id},
            {"active_quick_item_id", snap.player.active_quick_item_id},
            {"active_quick_item_count", snap.player.active_quick_item_count},
            {"armor_ids", {snap.player.armor_ids[0], snap.player.armor_ids[1], snap.player.armor_ids[2], snap.player.armor_ids[3]}},
            {"has_shield_equipped", snap.player.has_shield_equipped},
            {"rings", {snap.player.rings[0], snap.player.rings[1], snap.player.rings[2], snap.player.rings[3]}},
            {"attrs", {
                {"sl", snap.player.attrs.soul_level},
                {"vig", snap.player.attrs.vigor},
                {"att", snap.player.attrs.attunement},
                {"end", snap.player.attrs.endurance},
                {"vit", snap.player.attrs.vitality},
                {"str", snap.player.attrs.strength},
                {"dex", snap.player.attrs.dexterity},
                {"int", snap.player.attrs.intelligence},
                {"fth", snap.player.attrs.faith},
                {"lck", snap.player.attrs.luck},
                {"load_ratio", snap.player.attrs.equip_load_ratio}
            }},
            {"team_type", snap.player.team_type},
            {"pos", {{"x", snap.player.pos.x}, {"y", snap.player.pos.y}, {"z", snap.player.pos.z}}}
        }}
    };

    if (snap.nearest_hostile.has_value()) {
        const ActorSnapshot& t = *snap.nearest_hostile;
        char tptr_buf[32]{};
        std::snprintf(tptr_buf, sizeof(tptr_buf), "0x%llX", static_cast<unsigned long long>(t.chr_ptr));
        j["nearest_hostile"] = {
            {"chr_ptr", tptr_buf},
            {"handle", t.handle},
            {"character_id", t.character_id},
            {"model_id", t.model_id},
            {"team_type", t.team_type},
            {"hp", t.hp},
            {"max_hp", t.max_hp},
            {"poise", t.poise},
            {"max_poise", t.max_poise},
            {"anim_speed", t.anim_speed},
            {"anim_id", t.anim_id},
            {"distance", t.distance},
            {"is_locked", t.is_locked},
            {"pos", {{"x", t.pos.x}, {"y", t.pos.y}, {"z", t.pos.z}}}
        };
    } else {
        j["nearest_hostile"] = nullptr;
    }

    return j;
}

} // namespace lc::core
