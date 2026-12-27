#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lc/core/ipc.hpp"
#include "lc/core/world_state.hpp"

TEST_CASE("MapId parses and formats DS3 map identifiers", "[core][world]") {
    const auto firelink = lc::core::MapId::from_u32(0x28000000u);
    REQUIRE(firelink.area == 40);
    REQUIRE(firelink.block == 0);
    REQUIRE(firelink.is_valid());
    REQUIRE(firelink.is_firelink());
    REQUIRE(firelink.format() == "m40_00_00_00");

    const auto high_wall = lc::core::MapId::from_u32(0x1E000000u);
    REQUIRE(high_wall.area == 30);
    REQUIRE(high_wall.is_valid());
    REQUIRE(!high_wall.is_firelink());
    REQUIRE(high_wall.format() == "m30_00_00_00");

    const auto invalid = lc::core::MapId::from_u32(0x00000000u);
    REQUIRE(!invalid.is_valid());
    REQUIRE(!invalid.is_firelink());
    REQUIRE(invalid.format() == "m00_00_00_00");
}

TEST_CASE("Safe-zone guard pauses in all protected states", "[core][safezone]") {
    lc::core::WorldStateSnapshot snap;

    // Not in world
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::NotInWorld);
    REQUIRE(lc::core::is_safe_zone(snap));

    // Loading / invalid map
    snap.in_world = true;
    snap.is_loading = true;
    snap.map_id = lc::core::MapId::from_u32(0x1E000000u);
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::Loading);

    snap.is_loading = false;
    snap.map_id = lc::core::MapId::from_u32(0x00000000u);
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::Loading);

    // Firelink Shrine interior (bonfire coords)
    snap.map_id = lc::core::MapId::from_u32(0x28000000u);
    snap.player.pos = lc::core::Vec3{269.62f, -56.29f, 605.39f};
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::FirelinkShrine);
    REQUIRE(lc::core::is_safe_zone(snap));

    // Combat zone: High Wall
    snap.map_id = lc::core::MapId::from_u32(0x1E000000u);
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::None);
    REQUIRE(!lc::core::is_safe_zone(snap));

    // Cutscene
    snap.is_cutscene = true;
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::Cutscene);
    snap.is_cutscene = false;

    // Bonfire rest via flag
    snap.is_bonfire_resting = true;
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::BonfireRest);
    snap.is_bonfire_resting = false;

    // Bonfire rest via animation ID
    snap.player.anim_id = 68011;
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::BonfireRest);
    snap.player.anim_id = 0;
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::None);
}

TEST_CASE("Hostile TeamType filter protects friendly and neutral NPCs", "[core][safety]") {
    // Hostile allowlist
    REQUIRE(lc::core::is_hostile_team_type(6));   // Enemy
    REQUIRE(lc::core::is_hostile_team_type(7));   // Boss
    REQUIRE(lc::core::is_hostile_team_type(16));  // Dark Spirit
    REQUIRE(lc::core::is_hostile_team_type(24));  // Darkwraiths
    REQUIRE(lc::core::is_hostile_team_type(27));  // Hostile NPC
    REQUIRE(lc::core::is_hostile_team_type(33));  // Giant crabs / dragons

    // Friendly, neutral, player, unknown strictly rejected
    REQUIRE(!lc::core::is_hostile_team_type(0));   // None
    REQUIRE(!lc::core::is_hostile_team_type(1));   // Host
    REQUIRE(!lc::core::is_hostile_team_type(2));   // Phantom
    REQUIRE(!lc::core::is_hostile_team_type(8));   // Friend
    REQUIRE(!lc::core::is_hostile_team_type(10));  // DecoyEnemy
    REQUIRE(!lc::core::is_hostile_team_type(12));  // BattleFriend
    REQUIRE(!lc::core::is_hostile_team_type(26));  // NPC
    REQUIRE(!lc::core::is_hostile_team_type(-1));
    REQUIRE(!lc::core::is_hostile_team_type(999));
}

TEST_CASE("IPC command parser handles single, array, unknown, and invalid payloads", "[core][ipc]") {
    std::string err;

    auto single = lc::core::parse_ipc_commands(R"({"command":"dump_state"})", err);
    REQUIRE(err.empty());
    REQUIRE(single.size() == 1);
    REQUIRE(single[0].type == lc::core::IpcCommandType::DumpState);

    auto batch = lc::core::parse_ipc_commands(
        R"([{"command":"toggle_debug_overlay","args":{"visible":true}},{"command":"set_heat","args":{"value":50}},{"command":"future_cmd"}])",
        err);
    REQUIRE(err.empty());
    REQUIRE(batch.size() == 3);
    REQUIRE(batch[0].type == lc::core::IpcCommandType::Unknown); // Removed command must parse as unknown
    REQUIRE(batch[1].type == lc::core::IpcCommandType::SetHeat);
    REQUIRE(batch[2].type == lc::core::IpcCommandType::Unknown);

    auto bad = lc::core::parse_ipc_commands("{not json", err);
    REQUIRE(!err.empty());
    REQUIRE(bad.empty());

    auto missing = lc::core::parse_ipc_commands(R"({"args":{}})", err);
    REQUIRE(!err.empty());
    REQUIRE(missing.empty());

    auto gp = lc::core::parse_ipc_commands(R"({"command":"send_gamepad","args":{"buttons":4096,"duration_ms":160}})", err);
    REQUIRE(err.empty());
    REQUIRE(gp.size() == 1);
    REQUIRE(gp[0].type == lc::core::IpcCommandType::SendGamepad);
    REQUIRE(gp[0].args["buttons"].get<int>() == 4096);
}

TEST_CASE("WorldStateSnapshot serializes cleanly to JSON", "[core][world]") {
    lc::core::WorldStateSnapshot snap;
    snap.in_world = true;
    snap.map_id = lc::core::MapId::from_u32(0x1E000000u);
    snap.player.chr_ptr = 0x12345678ULL;
    snap.player.hp = 450;
    snap.player.max_hp = 500;
    snap.player.pos = {1.0f, 2.0f, 3.0f};
    snap.hostile_count = 1;

    lc::core::ActorSnapshot mob;
    mob.chr_ptr = 0x9ABCDEF0ULL;
    mob.model_id = "1300";
    mob.team_type = 6;
    mob.hp = 200;
    mob.max_hp = 200;
    mob.distance = 4.5f;
    snap.nearest_hostile = mob;

    const auto j = lc::core::snapshot_to_json(snap);
    REQUIRE(j["map_id"] == "m30_00_00_00");
    REQUIRE(j["safe_zone"] == false);
    REQUIRE(j["player"]["hp"] == 450);
    REQUIRE(j["nearest_hostile"]["model_id"] == "1300");
    REQUIRE(j["nearest_hostile"]["team_type"] == 6);
    REQUIRE(j["nearest_hostile"]["distance"].get<float>() == Catch::Approx(4.5f));
}
