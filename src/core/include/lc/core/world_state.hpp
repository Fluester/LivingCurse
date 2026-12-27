#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace lc::core {

struct MapId {
    uint8_t area = 0;
    uint8_t block = 0;
    uint8_t region = 0;
    uint8_t index = 0;

    static MapId from_u32(uint32_t raw) noexcept;
    std::string format() const;
    bool is_valid() const noexcept;
    bool is_firelink() const noexcept;

    bool operator==(const MapId& other) const noexcept = default;
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    float distance_to(const Vec3& other) const noexcept;
};

struct PlayerAttributes {
    int32_t soul_level = 1;
    int32_t vigor = 10;
    int32_t attunement = 10;
    int32_t endurance = 10;
    int32_t vitality = 10;
    int32_t strength = 10;
    int32_t dexterity = 10;
    int32_t intelligence = 10;
    int32_t faith = 10;
    int32_t luck = 10;
    float equip_load_ratio = 0.50f; // 0.0..1.5
};

struct PlayerSnapshot {
    uint64_t chr_ptr = 0;
    int32_t hp = 0;
    int32_t max_hp = 0;
    int32_t fp = 0;
    int32_t max_fp = 0;
    int32_t stamina = 0;
    int32_t max_stamina = 0;
    uint8_t estus_max = 0;
    uint8_t ashen_estus_max = 0;
    int32_t souls = 0;
    int32_t anim_id = -1;
    std::string anim_name;
    float anim_time = 0.0f;
    float anim_max_time = 0.0f;
    int32_t team_type = 0;
    float yaw = 0.0f;
    bool is_iframes = false;
    bool is_parry = false;
    bool is_guarding = false;
    int32_t right_hand_weapon_id = -1;
    int32_t left_hand_weapon_id = -1;
    int32_t left_weapons[3] = {-1, -1, -1};
    int32_t right_weapons[3] = {-1, -1, -1};
    PlayerAttributes attrs{};
    int32_t active_spell_id = -1;
    int32_t active_quick_item_id = -1;
    int32_t active_quick_item_count = -1;
    int32_t armor_ids[4] = {-1, -1, -1, -1};
    bool has_shield_equipped = false;
    int32_t rings[4] = {-1, -1, -1, -1};
    std::vector<int32_t> active_speffects;
    std::string character_name;
    Vec3 pos{};
};

struct ActorSnapshot {
    uint64_t chr_ptr = 0;
    uint32_t handle = 0;
    int32_t character_id = 0;
    std::string model_id;
    int32_t team_type = 0;
    int32_t hp = 0;
    int32_t max_hp = 0;
    float poise = 0.0f;
    float max_poise = 0.0f;
    float anim_speed = 1.0f;
    int32_t anim_id = -1;
    std::string anim_name;
    float anim_time = 0.0f;
    float anim_max_time = 0.0f;
    float yaw = 0.0f;
    float bleed_buildup = 0.0f;
    float frost_buildup = 0.0f;
    Vec3 pos{};
    float distance = 0.0f;
    bool is_locked = false;
};

enum class SafeZoneReason {
    None,
    NotInWorld,
    Loading,
    FirelinkShrine,
    Cutscene,
    Dialogue,
    BonfireRest
};

const char* to_string(SafeZoneReason reason) noexcept;

struct WorldStateSnapshot {
    bool in_world = false;
    bool is_loading = false;
    bool is_fading = false;
    bool is_cutscene = false;
    bool is_dialogue_open = false;
    bool is_bonfire_resting = false;
    bool menu_man_open = false;
    bool new_menu_open = false;
    int32_t talk_id = 0;
    uint64_t locked_target_ptr = 0;
    MapId map_id{};
    PlayerSnapshot player{};
    std::optional<ActorSnapshot> nearest_hostile{};
    std::vector<ActorSnapshot> nearby_hostiles{};
    int32_t hostile_count = 0;
    int32_t total_actors_scanned = 0;
    int32_t sprj_remo_id = 0;
    int32_t clear_count = 0;
};

bool is_bonfire_anim_id(int32_t anim_id) noexcept;
bool is_firelink_shrine_interior(const MapId& map_id, const Vec3& pos) noexcept;
bool is_hostile_team_type(int32_t team_type) noexcept;
const ActorSnapshot* select_priority_target(const WorldStateSnapshot& snap) noexcept;
SafeZoneReason evaluate_safe_zone(const WorldStateSnapshot& snap) noexcept;
bool is_safe_zone(const WorldStateSnapshot& snap) noexcept;
nlohmann::json snapshot_to_json(const WorldStateSnapshot& snap);

} // namespace lc::core
