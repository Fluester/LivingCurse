#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lc/core/adaptation.hpp"
#include "lc/core/affix.hpp"
#include "lc/core/config.hpp"
#include "lc/core/database.hpp"
#include "lc/core/director.hpp"
#include "lc/core/fmg_patcher.hpp"
#include "lc/core/gear_rework.hpp"
#include "lc/core/localization.hpp"
#include "lc/core/nemesis.hpp"
#include "lc/core/projection.hpp"
#include "lc/core/world_state.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_set>

using lc::core::AiDirector;
using lc::core::Config;
using lc::core::EclipseType;
using lc::core::NemesisRecord;
using lc::core::SafeZoneReason;
using lc::core::WorldStateSnapshot;

TEST_CASE("Cursed Surge triggers on Bloodsworn defeat and full Eclipse survival, expiring at 35s", "[surge]") {
    AiDirector dir;
    Config cfg{};
    cfg.cursed_surge = true;

    // 1. Triggered on Bloodsworn defeat
    REQUIRE(dir.set_heat(60.0, false));
    dir.on_nemesis_defeated(false, cfg);
    REQUIRE(dir.heat_pct() == Catch::Approx(35.0));
    REQUIRE(dir.cursed_surge_active());
    REQUIRE(dir.cursed_surge_remaining_sec() == Catch::Approx(35.0));

    // Expire smoothly across 35s (AiDirector::tick clamps each dt step to 5.0s)
    for (int i = 0; i < 4; ++i) dir.tick(5.0, false, false, cfg);
    REQUIRE(dir.cursed_surge_active());
    REQUIRE(dir.cursed_surge_remaining_sec() == Catch::Approx(15.0));
    for (int i = 0; i < 3; ++i) dir.tick(5.0, false, false, cfg);
    REQUIRE_FALSE(dir.cursed_surge_active());

    // 2. Triggered on surviving full 45s Eclipse
    REQUIRE(dir.trigger_eclipse(EclipseType::BloodMoon, false, true));
    auto out = dir.tick(45.0, false, false, cfg);
    // dt is clamped to 5.0 per tick; advance in 5s steps
    int safety = 0;
    while (!out.eclipse_ended && ++safety < 15) {
        out = dir.tick(5.0, false, false, cfg);
    }
    REQUIRE(out.eclipse_ended);
    REQUIRE(out.cursed_surge_started);
    REQUIRE(dir.cursed_surge_active());
    REQUIRE(dir.cursed_surge_remaining_sec() == Catch::Approx(35.0));

    // Cleared on player death / bonfire rest / zone change
    dir.on_player_death();
    REQUIRE_FALSE(dir.cursed_surge_active());
    REQUIRE(dir.activate_cursed_surge(false, cfg));
    dir.on_bonfire_rest();
    REQUIRE_FALSE(dir.cursed_surge_active());
    REQUIRE(dir.activate_cursed_surge(false, cfg));
    dir.on_zone_changed();
    REQUIRE_FALSE(dir.cursed_surge_active());

    // Blocked when module disabled or in safe zone
    cfg.cursed_surge = false;
    REQUIRE_FALSE(dir.activate_cursed_surge(false, cfg));
    cfg.cursed_surge = true;
    REQUIRE_FALSE(dir.activate_cursed_surge(true, cfg));
}

TEST_CASE("Vampiric heals strictly when attacking or within 300ms and <= 3.5m", "[affix]") {
    REQUIRE(lc::core::can_vampiric_heal(true, 1000, 0, 3.0f));
    REQUIRE(lc::core::can_vampiric_heal(false, 1300, 1000, 3.5f));
    REQUIRE_FALSE(lc::core::can_vampiric_heal(false, 1301, 1000, 3.0f)); // > 300ms stale
    REQUIRE_FALSE(lc::core::can_vampiric_heal(true, 1000, 1000, 3.6f));  // out of melee reach
    REQUIRE_FALSE(lc::core::can_vampiric_heal(false, 1000, 0, 2.0f));    // never attacked (e.g. fall damage)
}

TEST_CASE("Multi-phase boss continuity preserves fog cutoff for 12s grace window", "[director]") {
    AiDirector dir;
    Config hc{};
    hc.preset = "Hardcore";

    dir.tick(1.0, false, true, hc);
    REQUIRE(dir.fog_cutoff_active());

    // Boss vanishes / refills HP during phase transition (5s < 12s grace) -> stays isolated!
    dir.tick(5.0, false, false, hc);
    REQUIRE(dir.fog_cutoff_active());

    //  actor spawns (refreshes grace window)
    dir.tick(1.0, false, true, hc);
    REQUIRE(dir.fog_cutoff_active());

    // After boss dies and 13s pass with no boss -> leaves isolation cleanly
    dir.tick(5.0, false, false, hc);
    dir.tick(5.0, false, false, hc);
    dir.tick(3.0, false, false, hc);
    REQUIRE_FALSE(dir.fog_cutoff_active());
}

TEST_CASE("Enemy SpEffects do not overlap player-patched Steel Protection or Wolf Ring IDs", "[speffect]") {
    // Forbidden player-patched ring SpEffect IDs (Steel Protection +0..+3, Wolf +0..+3, Lloyd's Sword +0..+3)
    const std::unordered_set<int32_t> player_patched = {
        112004000, 112004100, 112004200, 112004300,
        112019000, 112019100, 112019200, 112019300,
        112066000, 112066100, 112066200, 112066300
    };

    lc::core::CombatProfile p{};
    p.dmg_physical = 1.0;
    Config cfg{};
    const auto d = lc::core::evaluate_adaptation(p, cfg, lc::core::EnemyAnimPhase::Idle, 0, false);
    for (int32_t sid : d.sp_effects) {
        REQUIRE(player_patched.find(sid) == player_patched.end());
    }

    for (int32_t sid : lc::core::affix_enraged_speffects()) {
        REQUIRE(player_patched.find(sid) == player_patched.end());
    }

    NemesisRecord rec{};
    rec.rank = 5;
    rec.counter_damage_type = "physical";
    rec.traits = {
        lc::core::NemesisTrait::Unbreakable,
        lc::core::NemesisTrait::Hunter,
        lc::core::NemesisTrait::Bloodthirsty,
        lc::core::NemesisTrait::Elemental,
        lc::core::NemesisTrait::Relentless
    };
    for (int32_t sid : lc::core::nemesis_sp_effects(rec)) {
        REQUIRE(player_patched.find(sid) == player_patched.end());
    }
    REQUIRE(player_patched.find(lc::core::director_speffect::kBloodBondPoise) == player_patched.end());
}

TEST_CASE("Bloodsworn lore strings, target-lock priority, dialogue safe-zone, and INI", "[i18n][lock]") {
    NemesisRecord rec{};
    rec.display_name = "Voren";
    rec.title = "Blood Herald";
    rec.rank = 2;

    REQUIRE(lc::core::format_nemesis_risen_banner(rec, "en").find("BLOODSWORN RISEN") != std::string::npos);
    REQUIRE(lc::core::localized_cursed_surge_name("en") == "Cursed Surge");

    WorldStateSnapshot snap{};
    snap.in_world = true;
    snap.map_id = lc::core::MapId::from_u32(0x1E000000u);
    snap.is_dialogue_open = true;
    REQUIRE(lc::core::evaluate_safe_zone(snap) == SafeZoneReason::Dialogue);

    lc::core::ActorSnapshot close{};
    close.chr_ptr = 0x1000;
    close.distance = 3.0f;
    lc::core::ActorSnapshot locked{};
    locked.chr_ptr = 0x2000;
    locked.distance = 12.0f;
    locked.is_locked = true;
    snap.nearest_hostile = close;
    snap.nearby_hostiles = {close, locked};
    snap.locked_target_ptr = 0x2000;
    const auto* prio = lc::core::select_priority_target(snap);
    REQUIRE(prio != nullptr);
    REQUIRE(prio->chr_ptr == 0x2000);

    const auto tmp = std::filesystem::temp_directory_path() / "lc_test_cfg.ini";
    Config c{};
    c.cursed_surge = false;
    c.audio_cues = true;
    c.audio_volume = 1.75; // must clamp to 1.0
    REQUIRE(lc::core::save_config_to_file(tmp, c));
    const auto loaded = lc::core::load_config_from_file(tmp);
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    REQUIRE(loaded.cursed_surge); // unified locks core modules on
    REQUIRE(loaded.audio_cues);
    REQUIRE(loaded.audio_volume == Catch::Approx(1.0));
}

TEST_CASE("Active viewport handles 16:9, 16:10 letterbox, and 21:9 pillarbox accurately", "[projection]") {
    const auto vp169 = lc::core::compute_active_viewport(1280.0f, 720.0f, 16.0f / 9.0f);
    REQUIRE(vp169.x == Catch::Approx(0.0f));
    REQUIRE(vp169.y == Catch::Approx(0.0f));
    REQUIRE(vp169.w == Catch::Approx(1280.0f));
    REQUIRE(vp169.h == Catch::Approx(720.0f));

    // 1920x1200 (16:10) letterboxes 16:9 with 60px bars top and bottom
    const auto vp1610 = lc::core::compute_active_viewport(1920.0f, 1200.0f, 16.0f / 9.0f);
    REQUIRE(vp1610.x == Catch::Approx(0.0f));
    REQUIRE(vp1610.y == Catch::Approx(60.0f).margin(0.5f));
    REQUIRE(vp1610.w == Catch::Approx(1920.0f));
    REQUIRE(vp1610.h == Catch::Approx(1080.0f).margin(0.5f));

    // 3440x1440 (21:9) pillarboxes 16:9 horizontally
    const auto vp219 = lc::core::compute_active_viewport(3440.0f, 1440.0f, 16.0f / 9.0f);
    REQUIRE(vp219.y == Catch::Approx(0.0f));
    REQUIRE(vp219.h == Catch::Approx(1440.0f));
    REQUIRE(vp219.w == Catch::Approx(2560.0f).margin(0.5f));
    REQUIRE(vp219.x == Catch::Approx(440.0f).margin(0.5f));
}

TEST_CASE("World-to-screen projection handles center, offsets, culling, and 16:10 letterbox", "[projection]") {
    lc::core::CameraFrame cam{};
    cam.right = {1.0f, 0.0f, 0.0f};
    cam.up = {0.0f, 1.0f, 0.0f};
    cam.forward = {0.0f, 0.0f, 1.0f};
    cam.pos = {0.0f, 0.0f, 0.0f};
    cam.fov_y_rad = 1.5707963f; // 90 deg -> tan(45 deg) == 1.0 for exact analytical checks
    cam.aspect = 16.0f / 9.0f;
    cam.valid = true;

    const auto vp = lc::core::compute_active_viewport(1280.0f, 720.0f, cam.aspect);

    // Center point directly ahead
    const auto center = lc::core::project_world_to_screen(cam, vp, {0.0f, 0.0f, 10.0f});
    REQUIRE(center.visible);
    REQUIRE(center.clip_w == Catch::Approx(10.0f));
    REQUIRE(center.x == Catch::Approx(640.0f));
    REQUIRE(center.y == Catch::Approx(360.0f));

    // +5m up at z=10m with 90deg vFOV -> ndc_y = +0.5 -> sy = 180
    const auto up = lc::core::project_world_to_screen(cam, vp, {0.0f, 5.0f, 10.0f});
    REQUIRE(up.visible);
    REQUIRE(up.y == Catch::Approx(180.0f));

    // +5m right at z=10m -> ndc_x = 0.5 / (16/9)
    const auto right = lc::core::project_world_to_screen(cam, vp, {5.0f, 0.0f, 10.0f});
    REQUIRE(right.visible);
    REQUIRE(right.x > 640.0f);

    // Behind camera -> culled
    const auto behind = lc::core::project_world_to_screen(cam, vp, {0.0f, 0.0f, -5.0f});
    REQUIRE_FALSE(behind.visible);
    REQUIRE(behind.clip_w < 0.0f);

    // Nearly zero clip_w -> culled
    const auto too_close = lc::core::project_world_to_screen(cam, vp, {0.0f, 0.0f, 0.005f});
    REQUIRE_FALSE(too_close.visible);

    // Far off-screen left -> culled
    const auto offscreen = lc::core::project_world_to_screen(cam, vp, {-50.0f, 0.0f, 5.0f});
    REQUIRE_FALSE(offscreen.visible);

    // 16:10 letterbox center lands at (960, 600)
    const auto vp1610 = lc::core::compute_active_viewport(1920.0f, 1200.0f, cam.aspect);
    const auto center1610 = lc::core::project_world_to_screen(cam, vp1610, {0.0f, 0.0f, 10.0f});
    REQUIRE(center1610.visible);
    REQUIRE(center1610.x == Catch::Approx(960.0f));
    REQUIRE(center1610.y == Catch::Approx(600.0f));
}

TEST_CASE("Overhead distance alpha fade and vertical anti-overlap resolution", "[projection]") {
    // Elite fade 18..24m
    REQUIRE(lc::core::compute_distance_alpha(10.0f, 18.0f, 24.0f) == Catch::Approx(1.0f));
    REQUIRE(lc::core::compute_distance_alpha(18.0f, 18.0f, 24.0f) == Catch::Approx(1.0f));
    REQUIRE(lc::core::compute_distance_alpha(21.0f, 18.0f, 24.0f) == Catch::Approx(0.5f));
    REQUIRE(lc::core::compute_distance_alpha(24.0f, 18.0f, 24.0f) == Catch::Approx(0.0f));
    REQUIRE(lc::core::compute_distance_alpha(30.0f, 18.0f, 24.0f) == Catch::Approx(0.0f));

    // Bloodsworn fade 24..30m
    REQUIRE(lc::core::compute_distance_alpha(24.0f, 24.0f, 30.0f) == Catch::Approx(1.0f));
    REQUIRE(lc::core::compute_distance_alpha(27.0f, 24.0f, 30.0f) == Catch::Approx(0.5f));
    REQUIRE(lc::core::compute_distance_alpha(30.0f, 24.0f, 30.0f) == Catch::Approx(0.0f));

    // Anti-overlap: closer label stays anchored; farther label nudges cleanly upward
    std::vector<lc::core::ScreenLabelBox> boxes = {
        {640.0f, 300.0f, 120.0f, 24.0f, 15.0f, 0}, // farther
        {640.0f, 300.0f, 120.0f, 24.0f, 8.0f,  1}, // closer
        {900.0f, 300.0f, 100.0f, 24.0f, 12.0f, 2}, // non-colliding
    };
    lc::core::resolve_overhead_label_overlaps(boxes, 0.0f, 4.0f);
    // Sorted by depth: [0] is idx 1 (depth 8), [1] is idx 2 (depth 12), [2] is idx 0 (depth 15)
    REQUIRE(boxes[0].index == 1);
    REQUIRE(boxes[0].bottom_y == Catch::Approx(300.0f));
    REQUIRE(boxes[1].index == 2);
    REQUIRE(boxes[1].bottom_y == Catch::Approx(300.0f));
    REQUIRE(boxes[2].index == 0);
    REQUIRE(boxes[2].bottom_y == Catch::Approx(272.0f)); // 300 - 24 - 4

    // Clamp to top of viewport (letterbox vp_top_y = 60)
    std::vector<lc::core::ScreenLabelBox> top_boxes = {
        {640.0f, 86.0f, 100.0f, 20.0f, 5.0f, 0},
        {640.0f, 86.0f, 100.0f, 20.0f, 9.0f, 1},
    };
    lc::core::resolve_overhead_label_overlaps(top_boxes, 60.0f, 4.0f);
    REQUIRE(top_boxes[1].bottom_y - top_boxes[1].h >= 64.0f);
}

TEST_CASE("Vertical floor filter, custom invader HP bar toggle, and English-only legacy INI normalization", "[overhead][i18n]") {
    // Vertical floor filter (|dy| <= 4.0m unless locked on)
    REQUIRE(lc::core::passes_vertical_floor_filter(41.2f, 41.2f, false, 4.0f));
    REQUIRE(lc::core::passes_vertical_floor_filter(45.1f, 41.2f, false, 4.0f));
    REQUIRE(lc::core::passes_vertical_floor_filter(45.2f, 41.2f, false, 4.0f));
    REQUIRE_FALSE(lc::core::passes_vertical_floor_filter(45.3f, 41.2f, false, 4.0f));
    REQUIRE_FALSE(lc::core::passes_vertical_floor_filter(34.1f, 41.2f, false, 4.0f)); // lower floor -7.1m
    REQUIRE(lc::core::passes_vertical_floor_filter(34.1f, 41.2f, true, 4.0f));        // locked override

    // Custom thin red HP bar drawn ONLY when unlocked AND at full HP (prevents double-bar overlap)
    REQUIRE(lc::core::should_draw_custom_invader_hp_bar(false, 100, 100));
    REQUIRE_FALSE(lc::core::should_draw_custom_invader_hp_bar(true, 100, 100));
    REQUIRE_FALSE(lc::core::should_draw_custom_invader_hp_bar(false, 99, 100));
    REQUIRE_FALSE(lc::core::should_draw_custom_invader_hp_bar(true, 50, 100));
    REQUIRE_FALSE(lc::core::should_draw_custom_invader_hp_bar(false, 0, 0));

    // Legacy "uk" INI normalizes cleanly to "en"
    const auto tmp = std::filesystem::temp_directory_path() / "lc_test_legacy_uk.ini";
    {
        std::ofstream out(tmp);
        out << "[General]\nlanguage = uk\npreset = Hardcore\n";
    }
    const Config loaded = lc::core::load_config_from_file(tmp);
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    REQUIRE(loaded.language == "en");

    // Passing "uk" into localization helpers still returns clean English
    NemesisRecord rec{};
    rec.display_name = "Voren the Crimson";
    rec.title = "Blood Herald";
    rec.rank = 1;
    REQUIRE(lc::core::localized_boss_name("2240", 224000, "uk") == "Vordt of the Boreal Valley");
    REQUIRE(lc::core::localized_affix_name(lc::core::MobAffix::Vampiric, "uk") == "Vampiric");
    REQUIRE(lc::core::format_nemesis_risen_banner(rec, "uk").find("BLOODSWORN RISEN") != std::string::npos);
    REQUIRE(lc::core::localized_cursed_surge_name("uk") == "Cursed Surge");
}

TEST_CASE("Active boss gating, named-boss allowlist, elite threshold, overhead visibility, and banner INI", "[boss][overhead][config]") {
    // 1. Named bosses vs Ravenous Crystal Lizard / non-boss variants
    REQUIRE(lc::core::is_named_boss("5110", 511000));
    REQUIRE(lc::core::is_named_boss("5111", 511100));
    REQUIRE(lc::core::is_named_boss("2240", 224000));
    REQUIRE(lc::core::is_named_boss("1320", 132000));
    REQUIRE(lc::core::is_named_boss("3140", 314000));
    REQUIRE(lc::core::is_named_boss("3160", 316000));
    REQUIRE(lc::core::is_named_boss("5020", 502001));
    REQUIRE(lc::core::is_named_boss("5020", 502002));
    REQUIRE(lc::core::is_named_boss("", 21800));
    REQUIRE(lc::core::is_named_boss("6200", 620000));
    REQUIRE(lc::core::is_named_boss("6211", 621100));
    REQUIRE(lc::core::is_named_boss("6020", 602000));
    REQUIRE(lc::core::is_named_boss("6030", 603000));
    REQUIRE(lc::core::is_named_boss("5220", 522000));

    // Excluded non-bosses & Ravenous Crystal Lizards
    REQUIRE_FALSE(lc::core::is_named_boss("3100", 310500)); // Ravenous Crystal Lizard - Cemetery of Ash
    REQUIRE_FALSE(lc::core::is_named_boss("3100", 310000)); // Ravenous Crystal Lizard
    REQUIRE_FALSE(lc::core::is_named_boss("3140", 314110)); // High Wall Wyvern
    REQUIRE_FALSE(lc::core::is_named_boss("1320", 132100)); // Grand Archives Crystal Sage (non-boss)
    REQUIRE_FALSE(lc::core::is_named_boss("3160", 316010)); // Ringed City swamp Dragonslayer Armour
    REQUIRE_FALSE(lc::core::is_named_boss("5020", 502100)); // Demon Prince dummy orb
    REQUIRE_FALSE(lc::core::is_named_boss("1100", 110040)); // Hollow soldier
    REQUIRE_FALSE(lc::core::is_named_boss("5220", 522500)); // Irithyll Deacon mob
    REQUIRE(lc::core::localized_boss_name("3100", 310500, "en") == "Boss");

    // 2. Dormant/kneeling Iudex Gundyr must NOT activate adaptation or banner
    lc::core::BossActivityInput gundyr{};
    gundyr.is_named_boss = true;
    gundyr.hp = 1037;
    gundyr.max_hp = 1037;
    gundyr.distance_m = 14.0f;
    gundyr.displacement_from_spawn_m = 0.0f;
    gundyr.in_attack = false;
    gundyr.anim_changed_from_initial = false;
    gundyr.player_outside_fog_or_safe = false;
    REQUIRE_FALSE(lc::core::is_boss_fight_active(gundyr));

    // Damaged -> active immediately
    auto damaged = gundyr;
    damaged.hp = 990;
    REQUIRE(lc::core::is_boss_fight_active(damaged));

    // Attacking within 20m -> active
    auto attacking = gundyr;
    attacking.distance_m = 12.0f;
    attacking.in_attack = true;
    REQUIRE(lc::core::is_boss_fight_active(attacking));

    // Moved >= 1.25m & changed anim within 20m -> active
    auto moved = gundyr;
    moved.distance_m = 15.0f;
    moved.displacement_from_spawn_m = 2.0f;
    moved.anim_changed_from_initial = true;
    REQUIRE(lc::core::is_boss_fight_active(moved));

    // Outside fog/safe -> suppressed even when damaged
    auto safe = damaged;
    safe.player_outside_fog_or_safe = true;
    REQUIRE_FALSE(lc::core::is_boss_fight_active(safe));

    // Non-named high-HP mob (Ravenous Crystal Lizard) -> always suppressed
    auto lizard = damaged;
    lizard.is_named_boss = false;
    REQUIRE_FALSE(lc::core::is_boss_fight_active(lizard));

    // 3. Elite HP threshold raised to >= 220
    REQUIRE_FALSE(lc::core::is_elite_max_hp(110));
    REQUIRE_FALSE(lc::core::is_elite_max_hp(219));
    REQUIRE(lc::core::is_elite_max_hp(220));
    REQUIRE(lc::core::is_elite_max_hp(326));

    // 4. Overhead visibility gates (no wallhack bars on idle elites or dormant Bloodsworn)
    REQUIRE_FALSE(lc::core::should_show_elite_overhead(false, 326, 326));
    REQUIRE(lc::core::should_show_elite_overhead(true, 326, 326));
    REQUIRE(lc::core::should_show_elite_overhead(false, 250, 326));
    REQUIRE_FALSE(lc::core::should_show_elite_overhead(true, 0, 326));

    // Bloodsworn is immediately visible up to 34.0m (even unlocked & full HP)
    REQUIRE(lc::core::should_show_bloodsworn_overhead(false, 235, 235, false, 8.0f, 34.0f));
    REQUIRE(lc::core::should_show_bloodsworn_overhead(false, 235, 235, true, 33.5f, 34.0f));
    REQUIRE_FALSE(lc::core::should_show_bloodsworn_overhead(false, 235, 235, true, 36.0f, 34.0f));
    REQUIRE(lc::core::should_show_bloodsworn_overhead(true, 235, 235, false, 36.0f, 34.0f));
    REQUIRE(lc::core::should_show_bloodsworn_overhead(false, 200, 235, false, 36.0f, 34.0f));

    // 5. boss_adaptation_banner locked ON
    const auto tmp = std::filesystem::temp_directory_path() / "lc_test_banner_cfg.ini";
    Config cfg{};
    REQUIRE(cfg.boss_adaptation_banner == true);
    cfg.boss_adaptation_banner = false;
    REQUIRE(lc::core::save_config_to_file(tmp, cfg));
    const Config loaded_off = lc::core::load_config_from_file(tmp);
    REQUIRE(loaded_off.boss_adaptation_banner == true);

    cfg.boss_adaptation_banner = true;
    REQUIRE(lc::core::save_config_to_file(tmp, cfg));
    const Config loaded_on = lc::core::load_config_from_file(tmp);
    REQUIRE(loaded_on.boss_adaptation_banner == true);

    std::error_code ec;
    std::filesystem::remove(tmp, ec);
}

TEST_CASE("spell school detection and left-hand catalyst fallback", "[spells]") {
    using lc::core::CatalystKind;
    using lc::core::DamageType;

    // Verified Paramdex spell IDs
    REQUIRE(lc::core::classify_spell_element(2400000) == DamageType::Fire);      // Fireball
    REQUIRE(lc::core::classify_spell_element(1300000) == DamageType::Magic);     // Soul Arrow
    REQUIRE(lc::core::classify_spell_element(3500000) == DamageType::Lightning); // Lightning Spear
    REQUIRE(lc::core::classify_spell_element(2453000) == DamageType::Dark);      // Black Flame
    REQUIRE(lc::core::classify_spell_element(1308000) == DamageType::Dark);      // Deep Soul
    REQUIRE(lc::core::classify_spell_element(3554000) == DamageType::Dark);      // Gnaw

    // ezStateBehaviorType fallback when magic_id unknown
    REQUIRE(lc::core::classify_spell_element(-1, 0, CatalystKind::None) == DamageType::Magic);
    REQUIRE(lc::core::classify_spell_element(-1, 1, CatalystKind::None) == DamageType::Lightning);
    REQUIRE(lc::core::classify_spell_element(-1, 2, CatalystKind::None) == DamageType::Fire);

    // Catalyst fallback (e.g. left-hand Pyromancy Flame / Staff / Chime)
    REQUIRE(lc::core::classify_spell_element(-1, -1, CatalystKind::Pyromancy) == DamageType::Fire);
    REQUIRE(lc::core::classify_spell_element(-1, -1, CatalystKind::Sorcery) == DamageType::Magic);
    REQUIRE(lc::core::classify_spell_element(-1, -1, CatalystKind::Miracle) == DamageType::Lightning);
    REQUIRE(lc::core::classify_spell_element(-1, -1, CatalystKind::None) == DamageType::Physical);
}

TEST_CASE("throwable classification and strict Estus exclusion", "[throwables]") {
    using lc::core::DamageType;

    // Masked DS3 goods handle tag (0x40000000)
    const auto fb = lc::core::classify_throwable_goods_id(0x40000000 | 292);
    REQUIRE(fb.is_throwable);
    REQUIRE(fb.element == DamageType::Fire);

    REQUIRE(lc::core::classify_throwable_goods_id(297).is_throwable); // Black Firebomb
    REQUIRE(lc::core::classify_throwable_goods_id(297).element == DamageType::Fire);
    REQUIRE(lc::core::classify_throwable_goods_id(299).element == DamageType::Fire); // Rope Firebomb

    const auto urn = lc::core::classify_throwable_goods_id(300);
    REQUIRE(urn.is_throwable);
    REQUIRE(urn.element == DamageType::Lightning);

    for (int32_t phys_id : {290, 310, 311, 315, 296, 304}) {
        const auto ti = lc::core::classify_throwable_goods_id(phys_id);
        REQUIRE(ti.is_throwable);
        REQUIRE(ti.element == DamageType::Physical);
    }

    // Estus / Ashen Estus strictly excluded
    REQUIRE_FALSE(lc::core::classify_throwable_goods_id(0x40000000 | 150).is_throwable);
    REQUIRE_FALSE(lc::core::classify_throwable_goods_id(190).is_throwable);
    REQUIRE_FALSE(lc::core::classify_throwable_goods_id(-1).is_throwable);
}

TEST_CASE("fast in-fight adaptation ramp crosses threshold in 3-4 casts or throws", "[profiler]") {
    lc::core::CombatProfiler profiler;
    lc::core::Config cfg{};

    for (int i = 0; i < 3; ++i) {
        profiler.record_spell_cast(lc::core::DamageType::Fire, 2240, 1000 + i);
    }
    const auto eff = profiler.effective_profile(2240);
    REQUIRE(eff.spell_spam >= 0.35);
    REQUIRE(eff.dmg_fire >= 0.35);

    const auto dec = lc::core::evaluate_adaptation(eff, cfg, lc::core::EnemyAnimPhase::Idle, 0, false, true);
    REQUIRE(std::find(dec.active_tags.begin(), dec.active_tags.end(), lc::core::AdaptationTag::AntiCaster) != dec.active_tags.end());
    REQUIRE(std::find(dec.active_tags.begin(), dec.active_tags.end(), lc::core::AdaptationTag::ResistFire) != dec.active_tags.end());
    REQUIRE(std::find(dec.sp_effects.begin(), dec.sp_effects.end(), lc::core::speffect::kEnemyAdaptedFire) != dec.sp_effects.end());
    REQUIRE(std::find(dec.sp_effects.begin(), dec.sp_effects.end(), lc::core::speffect::kEnemyAdaptedAntiRanged) != dec.sp_effects.end());
    REQUIRE(dec.anim_speed == Catch::Approx(1.58f));

    // Unified preset cast punish speed = 1.58x
    Config nm = cfg;
    nm.preset = "Nightmare";
    const auto dec_nm = lc::core::evaluate_adaptation(eff, nm, lc::core::EnemyAnimPhase::Idle, 0, false, true);
    REQUIRE(dec_nm.anim_speed == Catch::Approx(1.58f));

    // Throwables fast ramp (3 Firebombs)
    lc::core::CombatProfiler tp;
    for (int i = 0; i < 3; ++i) {
        tp.record_throwable_use(lc::core::DamageType::Fire, 5110, 2000 + i);
    }
    const auto teff = tp.effective_profile(5110);
    REQUIRE(teff.throwable_spam >= 0.35);
    const auto tdec = lc::core::evaluate_adaptation(teff, cfg, lc::core::EnemyAnimPhase::Idle, 0, false, false);
    REQUIRE(std::find(tdec.active_tags.begin(), tdec.active_tags.end(), lc::core::AdaptationTag::AntiThrowables) != tdec.active_tags.end());
    REQUIRE(std::find(tdec.sp_effects.begin(), tdec.sp_effects.end(), lc::core::speffect::kEnemyAdaptedAntiRanged) != tdec.sp_effects.end());
}

TEST_CASE("boss baseline speed, enemy scaling multipliers, and friendly NPC guard", "[scaling]") {
    // Active boss baseline speeds
    REQUIRE(lc::core::active_boss_baseline_speed(false) == Catch::Approx(1.16f));
    REQUIRE(lc::core::active_boss_baseline_speed(true) == Catch::Approx(1.20f));

    // Enemy/boss HP & damage scaling
    REQUIRE(lc::core::enemy_hp_scale_multiplier(false, false) == Catch::Approx(2.18f));
    REQUIRE(lc::core::enemy_hp_scale_multiplier(true, false) == Catch::Approx(2.38f));
    REQUIRE(lc::core::enemy_hp_scale_multiplier(false, true) == Catch::Approx(2.18f));
    REQUIRE(lc::core::enemy_hp_scale_multiplier(true, true) == Catch::Approx(2.38f));

    REQUIRE(lc::core::enemy_damage_scale_multiplier(false, false) == Catch::Approx(1.85f));
    REQUIRE(lc::core::enemy_damage_scale_multiplier(false, true) == Catch::Approx(1.92f));
    REQUIRE(lc::core::enemy_damage_scale_multiplier(true, false) == Catch::Approx(1.85f));
    REQUIRE(lc::core::enemy_damage_scale_multiplier(true, true) == Catch::Approx(1.92f));

    // Enemy elemental resistance cut rates (0.60 = 40% absorption HC, 0.50 = 50% absorption NM)
    REQUIRE(lc::core::enemy_elem_resist_cut_rate(false) == Catch::Approx(0.60f));
    REQUIRE(lc::core::enemy_elem_resist_cut_rate(true) == Catch::Approx(0.50f));

    // Strict friendly NPC exclusion via NPC_PARAM_ST::teamType
    REQUIRE(lc::core::can_scale_npc_team_type(6));  // Enemy
    REQUIRE(lc::core::can_scale_npc_team_type(7));  // Boss
    REQUIRE(lc::core::can_scale_npc_team_type(13)); // Dragon
    REQUIRE(lc::core::can_scale_npc_team_type(24)); // Darkwraith
    for (uint8_t safe_team : {uint8_t{0}, uint8_t{1}, uint8_t{2}, uint8_t{3}, uint8_t{4},
                              uint8_t{8}, uint8_t{9}, uint8_t{10}, uint8_t{12}, uint8_t{26}}) {
        REQUIRE_FALSE(lc::core::can_scale_npc_team_type(safe_team));
    }
}

TEST_CASE("SQLite persists spell_spam and throwable_spam plus enemy_scaling INI round-trip", "[persist]") {
    const auto db_path = std::filesystem::temp_directory_path() / "lc_test_persist.db";
    std::error_code ec;
    std::filesystem::remove(db_path, ec);

    std::string err;
    {
        lc::core::Database db;
        REQUIRE(db.open(db_path, err));
        lc::core::CombatProfile gp{};
        gp.spell_spam = 0.62;
        gp.throwable_spam = 0.41;
        REQUIRE(db.save_global_profile(gp, err));

        lc::core::BossProfile bp{};
        bp.boss_id = 5110;
        bp.boss_name = "Iudex Gundyr";
        bp.profile.spell_spam = 0.77;
        bp.profile.throwable_spam = 0.52;
        REQUIRE(db.save_boss_profile(bp, err));
    }
    {
        lc::core::Database db;
        REQUIRE(db.open(db_path, err));
        const auto gp = db.load_global_profile(err);
        REQUIRE(err.empty());
        REQUIRE(gp.spell_spam == Catch::Approx(0.62));
        REQUIRE(gp.throwable_spam == Catch::Approx(0.41));

        const auto bosses = db.load_all_boss_profiles(err);
        REQUIRE(err.empty());
        REQUIRE(bosses.contains(5110));
        REQUIRE(bosses.at(5110).profile.spell_spam == Catch::Approx(0.77));
        REQUIRE(bosses.at(5110).profile.throwable_spam == Catch::Approx(0.52));
    }
    std::filesystem::remove(db_path, ec);

    // enemy_scaling locked ON
    const auto ini_path = std::filesystem::temp_directory_path() / "lc_test_cfg.ini";
    Config cfg{};
    REQUIRE(cfg.enemy_scaling == true);
    cfg.enemy_scaling = false;
    REQUIRE(lc::core::save_config_to_file(ini_path, cfg));
    REQUIRE(lc::core::load_config_from_file(ini_path).enemy_scaling == true);
    cfg.enemy_scaling = true;
    REQUIRE(lc::core::save_config_to_file(ini_path, cfg));
    REQUIRE(lc::core::load_config_from_file(ini_path).enemy_scaling == true);
    std::filesystem::remove(ini_path, ec);
}

TEST_CASE("FMG v2 parser/rebuilder appends UTF-16 ring tooltips and keeps untouched entries byte-identical", "[fmg][gear]") {
    using lc::core::build_reworked_ring_fmg_appends;
    using lc::core::build_synthetic_fmg_v2;
    using lc::core::clone_and_append_fmg_v2;
    using lc::core::fmg_lookup_string;
    using lc::core::validate_fmg_v2;

    // 1. Catalog completeness: 20 ring families x (+0..+3) = 80 IDs
    const auto appends = build_reworked_ring_fmg_appends();
    REQUIRE(appends.size() == 80);
    for (const auto& [id, text] : appends) {
        REQUIRE(id >= 20000);
        REQUIRE_FALSE(text.empty());
    }

    // 2. Build synthetic multi-group FMG v2 (with null/absent entry 20001 and untouched entry 20050)
    const std::vector<std::pair<int32_t, std::u16string>> entries = {
        {20000, u"Raises max HP."},
        {20001, u""}, // absent/null string slot
        {20003, u"Raises max HP greatly."},
        {20010, u"Raises stamina recovery."},
        {20050, u"Untouched vanilla ring description."}
    };
    const auto src = build_synthetic_fmg_v2(entries);
    REQUIRE(src.size() > 0x28);

    lc::core::FmgHeaderInfo src_info{};
    REQUIRE(validate_fmg_v2(src.data(), src.size(), 0, src_info));
    REQUIRE_FALSE(src_info.was_relocated);
    REQUIRE(fmg_lookup_string(src.data(), src.size(), 20000) == u"Raises max HP.");
    REQUIRE_FALSE(fmg_lookup_string(src.data(), src.size(), 20001).has_value());
    REQUIRE(fmg_lookup_string(src.data(), src.size(), 20050) == u"Untouched vanilla ring description.");

    // Snapshot raw offset + bytes of untouched ring 20050 (string_index = 4)
    uint64_t orig_off_20050 = 0;
    std::memcpy(&orig_off_20050, src.data() + src_info.string_offsets_rel + 4 * 8, sizeof(orig_off_20050));
    REQUIRE(orig_off_20050 > 0);
    const std::u16string untouched_expected = u"Untouched vanilla ring description.";
    const size_t untouched_bytes = (untouched_expected.size() + 1) * sizeof(char16_t);

    // 3. Unrelocated clone & append
    const auto cloned = clone_and_append_fmg_v2(src.data(), src.size(), 0, appends, false);
    REQUIRE(cloned.ok);
    REQUIRE(cloned.entries_patched == 4); // 20000, 20001 (NULL), 20003, 20010
    REQUIRE(cloned.buffer != nullptr);

    const auto r_life0 = fmg_lookup_string(cloned.buffer.get(), cloned.buffer_size, 20000);
    const auto r_life1 = fmg_lookup_string(cloned.buffer.get(), cloned.buffer_size, 20001);
    const auto r_life3 = fmg_lookup_string(cloned.buffer.get(), cloned.buffer_size, 20003);
    const auto r_chlo0 = fmg_lookup_string(cloned.buffer.get(), cloned.buffer_size, 20010);
    REQUIRE(r_life0.has_value());
    REQUIRE(r_life1.has_value());
    REQUIRE(r_life3.has_value());
    REQUIRE(r_chlo0.has_value());
    REQUIRE(r_life0->find(u"Raises max HP.\n[Living Curse] +15% Max HP; +2 HP/s regen + VIG bonus (cap 3/s)") == 0);
    REQUIRE(r_life1->find(u"[Living Curse] +15% Max HP; +2 HP/s regen + VIG bonus (cap 3/s)") == 0);
    REQUIRE(r_life3->find(u"Raises max HP greatly.\n[Living Curse] +15% Max HP; +2 HP/s regen + VIG bonus (cap 3/s)") == 0);
    REQUIRE(r_chlo0->find(u"Raises stamina recovery.\n[Living Curse] Stronger stamina regen; kill stamina burst scales with END (20+END)") == 0);

    // Untouched ID keeps EXACT original offset & byte-identical UTF-16LE bytes
    uint64_t new_off_20050 = 0;
    std::memcpy(&new_off_20050, cloned.buffer.get() + src_info.string_offsets_rel + 4 * 8, sizeof(new_off_20050));
    REQUIRE(new_off_20050 == orig_off_20050);
    REQUIRE(std::memcmp(src.data() + orig_off_20050, cloned.buffer.get() + new_off_20050, untouched_bytes) == 0);
    REQUIRE(fmg_lookup_string(cloned.buffer.get(), cloned.buffer_size, 20050) == untouched_expected);

    // Idempotency: re-running on already-patched FMG skips all entries cleanly
    const auto again = clone_and_append_fmg_v2(cloned.buffer.get(), cloned.buffer_size, 0, appends, false);
    REQUIRE(again.ok);
    REQUIRE(again.entries_patched == 0);
    REQUIRE(again.buffer == nullptr);

    // 4. Live-RAM relocated FMG v2 (mirrors DS3 FMG::Relocate at 0x2354A00)
    auto reloc_src = src;
    const uint64_t fake_src_base = reinterpret_cast<uint64_t>(reloc_src.data());
    const uint64_t relocated_ptr_in = fake_src_base + src_info.string_offsets_rel;
    std::memcpy(reloc_src.data() + 0x18, &relocated_ptr_in, sizeof(relocated_ptr_in));

    lc::core::FmgHeaderInfo reloc_info{};
    REQUIRE(validate_fmg_v2(reloc_src.data(), reloc_src.size(), fake_src_base, reloc_info));
    REQUIRE(reloc_info.was_relocated);

    const auto live_clone = clone_and_append_fmg_v2(reloc_src.data(), reloc_src.size(), fake_src_base, appends, true);
    REQUIRE(live_clone.ok);
    REQUIRE(live_clone.entries_patched == 4);
    REQUIRE(live_clone.buffer != nullptr);

    const uint64_t new_live_base = reinterpret_cast<uint64_t>(live_clone.buffer.get());
    uint64_t out_ptr_field = 0;
    std::memcpy(&out_ptr_field, live_clone.buffer.get() + 0x18, sizeof(out_ptr_field));
    REQUIRE(out_ptr_field == new_live_base + reloc_info.string_offsets_rel);

    const auto live_life = fmg_lookup_string(live_clone.buffer.get(), live_clone.buffer_size, 20000, new_live_base);
    REQUIRE(live_life.has_value());
    REQUIRE(live_life->find(u"\n[Living Curse] +15% Max HP; +2 HP/s regen + VIG bonus (cap 3/s)") != std::u16string::npos);

    // 5. Reject malformed headers strictly without allocating or crashing
    {
        auto bad_ver = src;
        bad_ver[0x02] = 1;
        lc::core::FmgHeaderInfo hi{};
        REQUIRE_FALSE(validate_fmg_v2(bad_ver.data(), bad_ver.size(), 0, hi));
    }
    {
        auto bad_be = src;
        bad_be[0x01] = 1;
        lc::core::FmgHeaderInfo hi{};
        REQUIRE_FALSE(validate_fmg_v2(bad_be.data(), bad_be.size(), 0, hi));
    }
    {
        auto bad_off = src;
        const uint64_t oob = 0xDEADBEEF0000ULL;
        std::memcpy(bad_off.data() + 0x18, &oob, sizeof(oob));
        lc::core::FmgHeaderInfo hi{};
        REQUIRE_FALSE(validate_fmg_v2(bad_off.data(), bad_off.size(), 0, hi));
    }
    {
        lc::core::FmgHeaderInfo hi{};
        REQUIRE_FALSE(validate_fmg_v2(src.data(), 0x20, 0, hi));
    }
    {
        // relaxed validation skips inverted group bounds safely rather than rejecting whole FMG
        auto bad_grp = src;
        const int32_t bad_last = 100; // last_id < first_id
        std::memcpy(bad_grp.data() + 0x28 + 0x08, &bad_last, sizeof(bad_last));
        lc::core::FmgHeaderInfo hi{};
        REQUIRE(validate_fmg_v2(bad_grp.data(), bad_grp.size(), 0, hi));
    }
}

TEST_CASE("Bloodsworn mini-boss scaling, Crimson Flask, Spellblade, pursuit, and absorption", "[bloodsworn]") {
    // Rank 1..5 unscaled-vanilla-base mini-boss stats & flask charges (1/1/2/2/3)
    REQUIRE(lc::core::nemesis_hp_multiplier(1) == Catch::Approx(4.00));
    REQUIRE(lc::core::nemesis_hp_multiplier(2) == Catch::Approx(5.20));
    REQUIRE(lc::core::nemesis_hp_multiplier(3) == Catch::Approx(6.50));
    REQUIRE(lc::core::nemesis_hp_multiplier(4) == Catch::Approx(8.00));
    REQUIRE(lc::core::nemesis_hp_multiplier(5) == Catch::Approx(9.60));
    REQUIRE(lc::core::nemesis_damage_multiplier(1) == Catch::Approx(1.65));
    REQUIRE(lc::core::nemesis_damage_multiplier(5) == Catch::Approx(3.00));
    REQUIRE(lc::core::nemesis_absorption_cut_rate(1) == Catch::Approx(0.72f));
    REQUIRE(lc::core::nemesis_absorption_cut_rate(5) == Catch::Approx(0.52f));
    REQUIRE(lc::core::nemesis_poise_bonus(1) == 65);
    REQUIRE(lc::core::nemesis_poise_bonus(5) == 165);
    REQUIRE(lc::core::nemesis_poise_cut_rate(1) == Catch::Approx(0.62f));
    REQUIRE(lc::core::nemesis_poise_cut_rate(5) == Catch::Approx(0.42f));
    REQUIRE(lc::core::nemesis_status_resist_bonus(1) == 90);
    REQUIRE(lc::core::nemesis_status_resist_bonus(5) == 280);
    REQUIRE(lc::core::nemesis_status_resist_rate(1) == Catch::Approx(1.35f));
    REQUIRE(lc::core::nemesis_status_resist_rate(5) == Catch::Approx(2.15f));
    REQUIRE(lc::core::nemesis_flask_charges(1) == 1);
    REQUIRE(lc::core::nemesis_flask_charges(2) == 1);
    REQUIRE(lc::core::nemesis_flask_charges(3) == 2);
    REQUIRE(lc::core::nemesis_flask_charges(4) == 2);
    REQUIRE(lc::core::nemesis_flask_charges(5) == 3);

    // Crimson Flask start / interrupt / heal amount
    REQUIRE_FALSE(lc::core::should_start_bloodsworn_heal(400, 1000, 1));
    REQUIRE(lc::core::should_start_bloodsworn_heal(350, 1000, 1));
    REQUIRE_FALSE(lc::core::should_start_bloodsworn_heal(350, 1000, 0));
    REQUIRE_FALSE(lc::core::is_bloodsworn_heal_interrupted(140, 1000));
    REQUIRE(lc::core::is_bloodsworn_heal_interrupted(150, 1000));
    REQUIRE(lc::core::bloodsworn_heal_amount(1000) == 400);

    // Spellblade surge i-frame dodge gating
    REQUIRE(lc::core::can_spellblade_surge_hit_player(8.0f, false));
    REQUIRE_FALSE(lc::core::can_spellblade_surge_hit_player(8.0f, true));
    REQUIRE_FALSE(lc::core::can_spellblade_surge_hit_player(9.0f, false));
    REQUIRE(lc::core::spellblade_surge_damage(5, true) > lc::core::spellblade_surge_damage(1, false));

    // Cross-zone pursuit vessel eligibility
    REQUIRE(lc::core::is_eligible_hunt_vessel(180, 6, 180, 20.0f, false));
    REQUIRE_FALSE(lc::core::is_eligible_hunt_vessel(120, 6, 120, 20.0f, false)); // too weak
    REQUIRE_FALSE(lc::core::is_eligible_hunt_vessel(180, 6, 100, 20.0f, false)); // damaged
    REQUIRE_FALSE(lc::core::is_eligible_hunt_vessel(180, 26, 180, 20.0f, false)); // friendly NPC
    REQUIRE_FALSE(lc::core::is_eligible_hunt_vessel(180, 6, 180, 20.0f, true));   // boss
    REQUIRE_FALSE(lc::core::is_eligible_hunt_vessel(180, 6, 180, 10.0f, false)); // too close

    // Bloodsworn-vs-Bloodsworn absorption (unique affixes capped 4, rank+1 capped R5) & off-screen clash
    lc::core::NemesisRegistry reg;
    lc::core::CombatProfile prof{};
    auto a = reg.promote_killer(30, 0, 110010, {10, 0, 10}, prof, "en", 100);
    auto b = reg.promote_killer(31, 0, 110020, {50, 0, 50}, prof, "en", 101);
    REQUIRE(reg.pick_cross_zone_hunter(35, 0).has_value());

    const auto clash = reg.resolve_bloodsworn_absorption(a.nemesis_key, b.nemesis_key, 200);
    REQUIRE(clash.has_value());
    REQUIRE(clash->winner.rank == 2);
    REQUIRE(clash->winner.affixes.size() <= 4);
    REQUIRE(reg.active_count() == 1);

    auto c = reg.promote_killer(32, 0, 110030, {20, 0, 20}, prof, "en", 205);
    REQUIRE(reg.active_count() == 2);
    const auto offscreen = reg.resolve_offscreen_clash(0xABCDEF123456ULL, 300);
    REQUIRE(offscreen.has_value());
    REQUIRE(reg.active_count() == 1);
    (void)c;
}

TEST_CASE("10 affixes cover regular mobs, elites, and bosses (no Volatile on bosses)", "[affix]") {
    REQUIRE(lc::core::kTotalAffixCount == 10);
    REQUIRE(lc::core::is_regular_mob_affix_eligible(60));
    REQUIRE_FALSE(lc::core::is_regular_mob_affix_eligible(59));

    // Bosses strictly NEVER receive Volatile across 200 seeds (1 HC / 2 NM)
    for (uint64_t seed = 1; seed <= 200; ++seed) {
        const auto hc = lc::core::assign_affixes(seed, false, false, 0, false, true, false);
        const auto nm = lc::core::assign_affixes(seed, false, false, 0, true, true, false);
        REQUIRE(hc.size() == 1);
        REQUIRE(nm.size() == 2);
        REQUIRE(std::find(hc.begin(), hc.end(), lc::core::MobAffix::Volatile) == hc.end());
        REQUIRE(std::find(nm.begin(), nm.end(), lc::core::MobAffix::Volatile) == nm.end());
    }

    // Relentless affix grants 1.15x speed multiplier
    REQUIRE(lc::core::affix_speed_multiplier({lc::core::MobAffix::Relentless}, false) == Catch::Approx(1.15f));
    REQUIRE(lc::core::localized_affix_name(lc::core::MobAffix::Bloodletter, "en") == "Bloodletter");
    REQUIRE(lc::core::localized_affix_name(lc::core::MobAffix::Frostbound, "en") == "Frostbound");
    REQUIRE(lc::core::localized_affix_name(lc::core::MobAffix::Ironclad, "en") == "Ironclad");
    REQUIRE(lc::core::localized_affix_name(lc::core::MobAffix::Relentless, "en") == "Relentless");
    REQUIRE(lc::core::localized_affix_name(lc::core::MobAffix::Siphoning, "en") == "Siphoning");
}

TEST_CASE("build-aware Bloodsworn kill buffs strictly respect build and rank scaling", "[buffs]") {
    lc::core::PlayerBuildProfile pure_melee{false, false, true};
    lc::core::PlayerBuildProfile pure_caster{true, false, false};

    // Pure melee NEVER rolls Sage's Haste or Ashen Well across 150 seeds
    for (uint64_t s = 1; s <= 150; ++s) {
        const auto buffs = lc::core::roll_bloodsworn_kill_buffs(5, pure_melee, s);
        REQUIRE(buffs.size() == 3);
        REQUIRE(buffs[0].tier == 3);
        REQUIRE(buffs[0].duration_sec == Catch::Approx(90.0f));
        for (const auto& b : buffs) {
            REQUIRE(b.id != lc::core::KillBuffId::SagesHaste);
            REQUIRE(b.id != lc::core::KillBuffId::AshenWell);
        }
    }

    // Pure caster NEVER rolls Unbreakable and CAN roll Sage's Haste / Ashen Well
    bool saw_caster_buff = false;
    for (uint64_t s = 1; s <= 150; ++s) {
        const auto buffs = lc::core::roll_bloodsworn_kill_buffs(4, pure_caster, s);
        REQUIRE(buffs.size() == 2);
        REQUIRE(buffs[0].tier == 3);
        REQUIRE(buffs[0].duration_sec == Catch::Approx(75.0f));
        for (const auto& b : buffs) {
            REQUIRE(b.id != lc::core::KillBuffId::Unbreakable);
            if (b.id == lc::core::KillBuffId::SagesHaste || b.id == lc::core::KillBuffId::AshenWell) {
                saw_caster_buff = true;
            }
        }
    }
    REQUIRE(saw_caster_buff);

    // Rank 1..3 counts/tiers/durations
    REQUIRE(lc::core::roll_bloodsworn_kill_buffs(1, pure_melee, 42).size() == 1);
    REQUIRE(lc::core::roll_bloodsworn_kill_buffs(1, pure_melee, 42)[0].duration_sec == Catch::Approx(45.0f));
    REQUIRE(lc::core::roll_bloodsworn_kill_buffs(2, pure_melee, 42)[0].tier == 2);
    REQUIRE(lc::core::roll_bloodsworn_kill_buffs(3, pure_melee, 42).size() == 2);
    REQUIRE(lc::core::roll_bloodsworn_kill_buffs(3, pure_melee, 42)[0].duration_sec == Catch::Approx(65.0f));
}

TEST_CASE("fast 2-cast boss adaptation, full gear rework, and active boss Director", "[director][gear]") {
    // 2 casts cross 0.35 adaptation threshold on bosses
    lc::core::CombatProfiler prof;
    prof.record_spell_cast(lc::core::DamageType::Fire, 5110, 100);
    prof.record_spell_cast(lc::core::DamageType::Fire, 5110, 101);
    const auto eff = prof.effective_profile(5110);
    REQUIRE(eff.spell_spam >= 0.35);
    REQUIRE(eff.dmg_fire >= 0.35);

    // 6 weapon classes + 3 armor tiers
    REQUIRE(lc::core::classify_weapon_tweak(0, 27, false) == lc::core::WeaponClassTweak::Dagger);
    REQUIRE(lc::core::classify_weapon_tweak(0, 29, false) == lc::core::WeaponClassTweak::KatanaOrCurved);
    REQUIRE(lc::core::classify_weapon_tweak(0, 33, false) == lc::core::WeaponClassTweak::HammerOrMace);
    REQUIRE(lc::core::classify_weapon_tweak(0, 0, true) == lc::core::WeaponClassTweak::Catalyst);
    REQUIRE(lc::core::tweak_weapon_poise_or_stamina(100) == 140);
    REQUIRE(lc::core::tweak_ultra_stamina_dmg(100) == 135);
    REQUIRE(lc::core::tweak_dagger_critical(0) == 30);
    REQUIRE(lc::core::tweak_dagger_critical(10) == 40);
    REQUIRE(lc::core::tweak_dagger_critical(85) == 100);
    REQUIRE(lc::core::tweak_shield_pierce(0) == 65);
    REQUIRE(lc::core::tweak_hammer_guard_poise(100) == 145);
    REQUIRE(lc::core::tweak_catalyst_scaling(100.0f) == Catch::Approx(125.0f));
    REQUIRE(lc::core::classify_armor_tier(1, 15.0f) == lc::core::ArmorWeightClass::Heavy);
    REQUIRE(lc::core::classify_armor_tier(1, 8.5f) == lc::core::ArmorWeightClass::Medium);
    REQUIRE(lc::core::classify_armor_tier(1, 3.5f) == lc::core::ArmorWeightClass::Light);
    REQUIRE(lc::core::tweak_heavy_poise(20.0f) == Catch::Approx(31.0f));
    REQUIRE(lc::core::tweak_medium_resist(100) == 145);

    // Active boss AI Director + Phase Surge + victory souls
    AiDirector dir;
    Config hc{};
    hc.preset = "Hardcore";
    REQUIRE(dir.set_heat(60.0, false));
    REQUIRE(lc::core::evaluate_ascended_difficulty(60.0, true, false).action_speed_mult > 1.15f);
    REQUIRE(dir.trigger_boss_phase_surge(false, hc));
    REQUIRE(dir.boss_phase_surge_active());
    REQUIRE(dir.heat_pct() == Catch::Approx(80.0));
    REQUIRE_FALSE(dir.trigger_boss_phase_surge(false, hc)); // triggers once per fight
    REQUIRE(lc::core::compute_boss_victory_bonus_souls(1000, 0.0) == 500);   // +50%
    REQUIRE(lc::core::compute_boss_victory_bonus_souls(1000, 100.0) == 1200); // +120%
}

TEST_CASE("killer promotion, immutable affixes, death freeze, HP floors & speed", "[bloodsworn]") {
    using namespace lc::core;

    // 1. select_last_attacker prioritizes attacking non-boss within 14m, falls back to nearest 12m, no HP floor
    WorldStateSnapshot snap{};
    snap.map_id = MapId::from_u32((30u << 24) | (0u << 16));
    ActorSnapshot weak_idle{};
    weak_idle.chr_ptr = 0x1001;
    weak_idle.character_id = 110011;
    weak_idle.team_type = 6;
    weak_idle.max_hp = 45; // tiny starter mob still eligible!
    weak_idle.hp = 45;
    weak_idle.distance = 3.0f;
    weak_idle.anim_id = 100;
    ActorSnapshot boss{};
    boss.chr_ptr = 0x2002;
    boss.character_id = 224000;
    boss.team_type = 7;
    boss.max_hp = 1500;
    boss.hp = 1500;
    boss.distance = 2.0f;
    boss.anim_id = 3005;
    ActorSnapshot archer_atk{};
    archer_atk.chr_ptr = 0x3003;
    archer_atk.character_id = 110020;
    archer_atk.team_type = 6;
    archer_atk.max_hp = 90;
    archer_atk.hp = 90;
    archer_atk.distance = 13.5f;
    archer_atk.anim_id = 3100;
    snap.nearby_hostiles = {weak_idle, boss, archer_atk};

    const auto picked_atk = select_last_attacker(snap, 5000);
    REQUIRE(picked_atk.has_value());
    REQUIRE(picked_atk->chr_ptr == 0x3003);

    snap.nearby_hostiles = {weak_idle, boss};
    const auto picked_fallback = select_last_attacker(snap, 6000);
    REQUIRE(picked_fallback.has_value());
    REQUIRE(picked_fallback->chr_ptr == 0x1001);

    // 2. Immutable additive affixes across R1 -> R2 -> R3 -> R4 -> R5
    NemesisRegistry reg;
    CombatProfile prof{};
    const Vec3 sp{10.0f, 2.0f, 3.0f};
    const auto r1 = reg.promote_killer(30, 0, 110011, sp, prof, "en", 100, 2.0f, true);
    REQUIRE(r1.affixes.size() == 1);
    const MobAffix first_affix = r1.affixes[0];

    std::vector<MobAffix> prev = r1.affixes;
    for (int step = 2; step <= 5; ++step) {
        const auto cur = reg.promote_killer(30, 0, 110011, sp, prof, "en", 100 + step, 2.0f, true);
        REQUIRE(cur.rank == step);
        REQUIRE(cur.affixes.size() >= prev.size());
        REQUIRE(cur.affixes[0] == first_affix);
        for (size_t i = 0; i < prev.size(); ++i) {
            REQUIRE(cur.affixes[i] == prev[i]);
        }
        // Check zero duplicates
        for (size_t i = 0; i < cur.affixes.size(); ++i) {
            for (size_t j = i + 1; j < cur.affixes.size(); ++j) {
                REQUIRE(cur.affixes[i] != cur.affixes[j]);
            }
        }
        prev = cur.affixes;
    }
    REQUIRE(prev.size() == 4);

    // 3. Death / gravity / fade / map-reload freeze guards
    REQUIRE(should_freeze_bloodsworn_death_checks(false, false, false, 500, 10000, 0, 0));
    REQUIRE(should_freeze_bloodsworn_death_checks(true, true, false, 500, 10000, 0, 0));
    REQUIRE(should_freeze_bloodsworn_death_checks(true, false, true, 500, 10000, 0, 0));
    REQUIRE(should_freeze_bloodsworn_death_checks(true, false, false, 0, 10000, 0, 0));
    REQUIRE(should_freeze_bloodsworn_death_checks(true, false, false, 500, 12000, 8000, 0));
    REQUIRE(should_freeze_bloodsworn_death_checks(true, false, false, 500, 12000, 0, 10000));
    REQUIRE_FALSE(should_freeze_bloodsworn_death_checks(true, false, false, 500, 20000, 8000, 10000));

    REQUIRE_FALSE(is_genuine_bloodsworn_slay(false, false, true, 5.0f, false));
    REQUIRE_FALSE(is_genuine_bloodsworn_slay(true, true, true, 5.0f, false));
    REQUIRE_FALSE(is_genuine_bloodsworn_slay(true, false, false, 25.0f, false));
    REQUIRE(is_genuine_bloodsworn_slay(true, false, true, 25.0f, false));
    REQUIRE(is_genuine_bloodsworn_slay(true, false, false, 12.0f, false));
    REQUIRE(is_genuine_bloodsworn_slay(false, true, false, 50.0f, true));

    // 4. Mini-boss HP floors (unscaled vanilla base) & speed scaling
    REQUIRE(compute_bloodsworn_max_hp(68, 1) == 1450);
    REQUIRE(compute_bloodsworn_max_hp(68, 2) == 2200);
    REQUIRE(compute_bloodsworn_max_hp(68, 3) == 3200);
    REQUIRE(compute_bloodsworn_max_hp(68, 4) == 4400);
    REQUIRE(compute_bloodsworn_max_hp(68, 5) == 5800);
    REQUIRE(compute_bloodsworn_max_hp(1000, 3) == 6500);
    REQUIRE(compute_bloodsworn_max_hp(1000, 1, 1.50f) == 6000);
    REQUIRE(compute_bloodsworn_max_hp(1000, 1, 2.00f, 100.0) == 13200);
    REQUIRE(nemesis_speed_multiplier(1) == Catch::Approx(1.16f));
    REQUIRE(nemesis_speed_multiplier(2) == Catch::Approx(1.20f));
    REQUIRE(nemesis_speed_multiplier(3) == Catch::Approx(1.25f));
    REQUIRE(nemesis_speed_multiplier(4) == Catch::Approx(1.30f));
    REQUIRE(nemesis_speed_multiplier(5) == Catch::Approx(1.35f));

    // 5. Dynamic souls (no flat rank floors: R1 2.5x, R2 4.5x, R3 7.5x, R4 11.5x, R5 17.0x)
    REQUIRE(compute_revenge_souls(80, 1) == 200);
    REQUIRE(compute_revenge_souls(80, 2) == 360);
    REQUIRE(compute_revenge_souls(400, 3) == 3000);
    REQUIRE(compute_revenge_souls(600, 4) == 6900);
    REQUIRE(compute_revenge_souls(800, 5) == 13600);

    // 6. Invader / buff banner formatting helpers (no DETECTED banner emitted)
    REQUIRE(format_bloodsworn_invaded_title(r1).find("INVADED BY BLOODSWORN") == 0);
    REQUIRE(format_bloodsworn_vanquished_title(3) == "BLOODSWORN VANQUISHED [R3]");
    REQUIRE_FALSE(format_bloodsworn_banner_subtext(r1).empty());
    ActiveKillBuff b1{KillBuffId::Bloodlust, 2, 65.0f, 65.0f, 201};
    ActiveKillBuff b2{KillBuffId::CrimsonLeech, 2, 65.0f, 65.0f, 203};
    const std::string sub = format_buff_gained_subtext({b1, b2});
    REQUIRE(sub.find("Bloodlust (+25% ATK)") != std::string::npos);
    REQUIRE(sub.find("Crimson Leech (60 HP/kill)") != std::string::npos);
    REQUIRE(sub.find("65s") != std::string::npos);
}

TEST_CASE("stat-scaling gear (SL10 vs SL120), Standard/UGS classification, and Weapon/Armor FMG round-trip", "[gear][fmg]") {
    using namespace lc::core;

    // Weapon class expansion (covers Straight Swords, Axes, Spears, Halberds, UGS 26, Club 59)
    REQUIRE(classify_weapon_tweak(0, 23, false) == WeaponClassTweak::Standard);
    REQUIRE(classify_weapon_tweak(0, 30, false) == WeaponClassTweak::Standard);
    REQUIRE(classify_weapon_tweak(0, 36, false) == WeaponClassTweak::Standard);
    REQUIRE(classify_weapon_tweak(0, 26, false) == WeaponClassTweak::UltraHeavy);
    REQUIRE(classify_weapon_tweak(0, 59, false) == WeaponClassTweak::HammerOrMace);
    REQUIRE(classify_weapon_tweak(0, 48, false) == WeaponClassTweak::MediumShield); // Shields now buffed

    const int32_t rings[4] = {20000, 20010, 20020, 20510}; // Life, Chloranthy, Havel, Fire Clutch
    const ArmorWeightClass heavy_set[4] = {
        ArmorWeightClass::Heavy, ArmorWeightClass::Heavy,
        ArmorWeightClass::Heavy, ArmorWeightClass::Heavy
    };
    const ArmorWeightClass light_set[4] = {
        ArmorWeightClass::Light, ArmorWeightClass::Light,
        ArmorWeightClass::Light, ArmorWeightClass::Light
    };

    PlayerAttributes sl10{};
    sl10.soul_level = 10; sl10.vigor = 12; sl10.attunement = 10; sl10.endurance = 11;
    sl10.vitality = 12; sl10.strength = 14; sl10.dexterity = 12;
    sl10.intelligence = 10; sl10.faith = 10; sl10.luck = 7; sl10.equip_load_ratio = 0.65f;

    PlayerAttributes sl120{};
    sl120.soul_level = 120; sl120.vigor = 40; sl120.attunement = 30; sl120.endurance = 35;
    sl120.vitality = 40; sl120.strength = 50; sl120.dexterity = 40;
    sl120.intelligence = 55; sl120.faith = 40; sl120.luck = 20; sl120.equip_load_ratio = 0.25f;

    const auto low_gs = evaluate_gear_scaling(sl10, rings, WeaponClassTweak::UltraHeavy, WeaponClassTweak::Catalyst, heavy_set, 20.0);
    const auto high_gs = evaluate_gear_scaling(sl120, rings, WeaponClassTweak::UltraHeavy, WeaponClassTweak::Catalyst, heavy_set, 80.0);
    const auto light_gs = evaluate_gear_scaling(sl120, rings, WeaponClassTweak::Dagger, WeaponClassTweak::Catalyst, light_set, 50.0);

    REQUIRE(low_gs.has_any_bonus());
    REQUIRE(high_gs.hp_regen_per_sec > low_gs.hp_regen_per_sec);
    REQUIRE(high_gs.kill_stamina_burst > low_gs.kill_stamina_burst);
    REQUIRE(high_gs.kill_fp_restore > low_gs.kill_fp_restore);
    REQUIRE(high_gs.phys_atk_mult > low_gs.phys_atk_mult);
    REQUIRE(high_gs.fire_atk_mult > low_gs.fire_atk_mult);
    REQUIRE(high_gs.phys_cut_mult < low_gs.phys_cut_mult);
    REQUIRE(high_gs.poise_bonus > low_gs.poise_bonus);
    REQUIRE(high_gs.heavy_armor_count == 4);
    REQUIRE(light_gs.virtual_dex_cast_speed > 0);
    REQUIRE(light_gs.stamina_recover_bonus > 0);
    REQUIRE(light_gs.elem_cut_mult < 0.95f);

    // Weapon & Armor FMG round-trip (untouched ID remains identical, target gets [Living Curse] tag)
    const auto src = build_synthetic_fmg_v2({
        {200000, u"Longsword"},
        {900000, u"Untouched Item"}
    });
    std::unordered_map<int32_t, std::u16string> appends;
    appends.emplace(200000, utf8_to_u16_fmg(localized_weapon_tweak_desc(WeaponClassTweak::Standard, "en")));
    const auto cloned = clone_and_append_fmg_v2(src.data(), src.size(), 0, appends, false);
    REQUIRE(cloned.ok);
    REQUIRE(cloned.entries_patched == 1);
    const auto patched = fmg_lookup_string(cloned.buffer.get(), cloned.buffer_size, 200000, 0);
    const auto untouched = fmg_lookup_string(cloned.buffer.get(), cloned.buffer_size, 900000, 0);
    REQUIRE(patched.has_value());
    REQUIRE(patched->find(u"[Living Curse]") != std::u16string::npos);
    REQUIRE(untouched.has_value());
    REQUIRE(*untouched == u"Untouched Item");
}

TEST_CASE("Stat Mastery perks, CalcCorrectGraph boosts, 0-100% Heat curve & anti-oneshot cap", "[scaling]") {
    using namespace lc::core;

    // 1. Stat Mastery across low (10) and high (40/60) attributes for all 9 stats
    PlayerAttributes low{};
    low.vigor = 10; low.attunement = 10; low.endurance = 10; low.vitality = 10;
    low.strength = 10; low.dexterity = 10; low.intelligence = 10; low.faith = 10; low.luck = 10;
    const auto ml = evaluate_stat_mastery(low);
    REQUIRE(ml.hp_regen_per_sec == 0);
    REQUIRE(ml.fp_regen_per_sec == 1);
    REQUIRE(ml.max_stamina_mult == Catch::Approx(1.08f));
    REQUIRE(ml.stamina_recover_bonus == 4);
    REQUIRE(ml.equip_weight_mult == Catch::Approx(1.04f));
    REQUIRE(ml.phys_cut_mult == Catch::Approx(0.98f));
    REQUIRE(ml.poise_bonus == 4);
    REQUIRE(ml.phys_atk_mult == Catch::Approx(1.03f));
    REQUIRE(ml.guard_stamina_atk_mult == Catch::Approx(1.04f));
    REQUIRE(ml.crit_dmg_mult == Catch::Approx(1.03f));
    REQUIRE(ml.elem_cut_mult == Catch::Approx(0.98f));
    REQUIRE(ml.spell_atk_mult == Catch::Approx(1.04f));
    REQUIRE(ml.luck_dmg_mult == Catch::Approx(1.0f));
    REQUIRE(ml.luck_aux_mult == Catch::Approx(1.05f));

    PlayerAttributes high{};
    high.vigor = 60; high.attunement = 40; high.endurance = 60; high.vitality = 60;
    high.strength = 60; high.dexterity = 60; high.intelligence = 60; high.faith = 50; high.luck = 60;
    const auto mh = evaluate_stat_mastery(high);
    REQUIRE(mh.has_any_bonus());
    REQUIRE(mh.hp_regen_per_sec == 4);
    REQUIRE(mh.fp_regen_per_sec == 4);
    REQUIRE(mh.max_stamina_mult == Catch::Approx(1.45f));
    REQUIRE(mh.stamina_recover_bonus == 37);
    REQUIRE(mh.equip_weight_mult == Catch::Approx(1.22f));
    REQUIRE(mh.phys_cut_mult == Catch::Approx(0.76f).margin(0.005f));
    REQUIRE(mh.poise_bonus == 47);
    REQUIRE(mh.phys_atk_mult == Catch::Approx(1.55f));
    REQUIRE(mh.guard_stamina_atk_mult == Catch::Approx(1.30f));
    REQUIRE(mh.crit_dmg_mult == Catch::Approx(1.28f));
    REQUIRE(mh.cast_speed_dex == 44);
    REQUIRE(mh.elem_cut_mult == Catch::Approx(0.80f).margin(0.005f));
    REQUIRE(mh.spell_atk_mult == Catch::Approx(1.34f));
    REQUIRE(mh.luck_dmg_mult == Catch::Approx(1.175f));
    REQUIRE(mh.luck_aux_mult == Catch::Approx(1.375f));

    // 2. CalcCorrectGraph curve boosts (VIG/ATT/END post-40 wall removed/WeaponSpell)
    CalcCorrectCurve end_orig{{1, 20, 40, 60, 99}, {80, 110, 140, 145, 160}};
    const auto end_boost = boost_calc_correct_curve(end_orig, CalcGraphKind::EndStamina);
    REQUIRE(end_boost.stage_max_val[2] >= 60.0f);
    REQUIRE(end_boost.stage_max_grow[1] > end_orig.stage_max_grow[1]);
    REQUIRE(end_boost.stage_max_grow[3] > end_boost.stage_max_grow[2]);
    REQUIRE(end_boost.stage_max_grow[4] > end_boost.stage_max_grow[3]);

    CalcCorrectCurve vig_orig{{1, 15, 27, 40, 99}, {300, 550, 1000, 1213, 1400}};
    const auto vig_boost = boost_calc_correct_curve(vig_orig, CalcGraphKind::VigHp);
    REQUIRE(vig_boost.stage_max_grow[0] == Catch::Approx(vig_orig.stage_max_grow[0]));
    REQUIRE(vig_boost.stage_max_grow[2] == Catch::Approx(1480.0f));
    REQUIRE(vig_boost.stage_max_grow[4] > vig_orig.stage_max_grow[4] * 1.60f);

    CalcCorrectCurve att_orig{{1, 15, 35, 60, 99}, {50, 110, 280, 350, 450}};
    const auto att_boost = boost_calc_correct_curve(att_orig, CalcGraphKind::AttFp);
    REQUIRE(att_boost.stage_max_grow[2] == Catch::Approx(414.4f));

    CalcCorrectCurve wep_orig{{1, 20, 40, 60, 99}, {0, 30, 75, 90, 100}};
    const auto wep_boost = boost_calc_correct_curve(wep_orig, CalcGraphKind::WeaponSpellScaling);
    REQUIRE(wep_boost.stage_max_grow[2] == Catch::Approx(106.5f));

    // 3. unified 0% / 50% / 100% Heat curve (~2.0x ratio from 0% to 100%) & DS3 sign check
    const auto mob0 = evaluate_ascended_difficulty(0.0, false, true);
    const auto mob50 = evaluate_ascended_difficulty(50.0, false, true);
    const auto mob100 = evaluate_ascended_difficulty(100.0, false, true);
    REQUIRE(mob0.total_hp_mult == Catch::Approx(2.18f));
    REQUIRE(mob0.total_dmg_mult == Catch::Approx(1.85f));
    REQUIRE(mob0.total_poise_mult == Catch::Approx(1.35f));
    REQUIRE(mob0.guard_stamina_dmg_mult == Catch::Approx(1.25f));
    REQUIRE(mob0.action_speed_mult == Catch::Approx(1.10f));
    REQUIRE(mob0.sp_incoming_cut_rate == Catch::Approx(1.0f));

    REQUIRE(mob50.total_hp_mult > mob0.total_hp_mult);
    REQUIRE(mob50.sp_incoming_cut_rate < 1.0f);
    REQUIRE(mob50.sp_poise_rate < mob0.sp_poise_rate);
    REQUIRE(mob50.sp_poise_rate <= 1.0f);
    REQUIRE(mob50.total_dmg_mult > 1.85f);

    REQUIRE(mob100.total_hp_mult == Catch::Approx(4.32f));
    REQUIRE(mob100.total_dmg_mult == Catch::Approx(3.66f));
    REQUIRE(mob100.total_poise_mult == Catch::Approx(1.95f));
    REQUIRE(mob100.sp_poise_rate < mob50.sp_poise_rate);
    REQUIRE(mob100.sp_poise_rate >= 0.45f);
    REQUIRE(mob100.guard_stamina_dmg_mult == Catch::Approx(1.50f));
    REQUIRE(mob100.action_speed_mult == Catch::Approx(1.24f));

    const auto boss0 = evaluate_ascended_difficulty(0.0, true, true);
    const auto boss100 = evaluate_ascended_difficulty(100.0, true, true);
    REQUIRE(boss0.total_hp_mult == Catch::Approx(2.38f));
    REQUIRE(boss0.total_dmg_mult == Catch::Approx(1.92f));
    REQUIRE(boss0.action_speed_mult == Catch::Approx(1.12f));
    REQUIRE(boss0.recovery_speed_mult == Catch::Approx(1.18f));
    REQUIRE(boss100.total_hp_mult == Catch::Approx(4.72f));
    REQUIRE(boss100.total_dmg_mult == Catch::Approx(3.80f));
    REQUIRE(boss100.action_speed_mult == Catch::Approx(1.28f));
    REQUIRE(boss100.recovery_speed_mult == Catch::Approx(1.36f));

    // Uncapped outgoing damage + Phase Surge
    GearCompensation huge_comp{};
    huge_comp.power_ratio = 3.0f;
    huge_comp.hp_poise_mult = 1.50f;
    huge_comp.dmg_mult = 1.50f;
    REQUIRE(evaluate_ascended_difficulty(100.0, true, true, huge_comp).total_dmg_mult == Catch::Approx(3.80f * 1.50f));
    REQUIRE(evaluate_ascended_difficulty(100.0, true, true, huge_comp, true).total_dmg_mult == Catch::Approx(3.80f * 1.50f * 1.12f));
    // Phase Surge does NOT double-multiply action speed inside difficulty scale (handled by eclipse_surge_speed_multiplier).
    REQUIRE(evaluate_ascended_difficulty(100.0, true, true, huge_comp, true).action_speed_mult ==
            Catch::Approx(evaluate_ascended_difficulty(100.0, true, true, huge_comp, false).action_speed_mult));

    // 4. Weapon upgrade normalization (+0..+10 and special +0..+5 x2)
    REQUIRE(normalize_weapon_upgrade_level(200004, false) == 4);
    REQUIRE(normalize_weapon_upgrade_level(200010, false) == 10);
    REQUIRE(normalize_weapon_upgrade_level(500003, true) == 6);
    REQUIRE(normalize_weapon_upgrade_level(500005, true) == 10);
    REQUIRE(normalize_weapon_upgrade_level(-1, false) == 0);

    // 5. Split gear compensation (on-curve baseline = 1.00x; overgeared scales up cleanly)
    PlayerPowerInput on_curve{30, 0, 18, 1, 2, 1, 0, 0};
    const auto c_eq = evaluate_gear_compensation(on_curve);
    REQUIRE(c_eq.hp_poise_mult == Catch::Approx(1.0f));
    REQUIRE(c_eq.dmg_mult == Catch::Approx(1.0f));
    REQUIRE(c_eq.heat_floor_pct == Catch::Approx(0.0));

    PlayerPowerInput sl1{30, 0, 1, 0, 0, 0, 0, 0};
    const auto c_sl1 = evaluate_gear_compensation(sl1);
    REQUIRE(c_sl1.hp_poise_mult == Catch::Approx(1.0f));
    REQUIRE(c_sl1.dmg_mult == Catch::Approx(1.0f));

    PlayerPowerInput overgeared{30, 0, 80, 10, 4, 4, 4, 3};
    overgeared.player_modded_dps_mult = 2.50f;
    overgeared.player_modded_ehp_mult = 2.60f;
    overgeared.player_modded_elem_ehp_mult = 2.00f;
    const auto c_og = evaluate_gear_compensation(overgeared);
    REQUIRE(c_og.power_ratio > 2.0f);
    REQUIRE(c_og.hp_poise_mult > 2.00f);
    REQUIRE(c_og.dmg_mult == Catch::Approx(2.60f / 1.35f));
    REQUIRE(c_og.elem_dmg_mult == Catch::Approx(2.00f / 1.35f));
    REQUIRE(c_og.elem_dmg_mult < c_og.dmg_mult);
    REQUIRE(c_og.heat_floor_pct > 0.0);
    REQUIRE(c_og.heat_floor_pct <= 25.0);

    // 6. stat_scaling_overhaul locked ON
    const auto tmp = std::filesystem::temp_directory_path() / "lc_test_cfg.ini";
    Config cfg{};
    REQUIRE(cfg.stat_scaling_overhaul == true);
    cfg.stat_scaling_overhaul = false;
    REQUIRE(save_config_to_file(tmp, cfg));
    REQUIRE(load_config_from_file(tmp).stat_scaling_overhaul == true);
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
}

TEST_CASE("SpEffect ID uniqueness invariant across all hijacked rows", "[invariant]") {
    using namespace lc::core;
    const std::vector<int32_t> ids = {
        kill_buff_speffect_id(KillBuffId::Bloodlust),
        kill_buff_speffect_id(KillBuffId::SecondWind),
        kill_buff_speffect_id(KillBuffId::CrimsonLeech),
        kill_buff_speffect_id(KillBuffId::IronWill),
        kill_buff_speffect_id(KillBuffId::Executioner),
        kill_buff_speffect_id(KillBuffId::SoulHarvest),
        kill_buff_speffect_id(KillBuffId::Unbreakable),
        kill_buff_speffect_id(KillBuffId::SagesHaste),
        kill_buff_speffect_id(KillBuffId::AshenWell),
        director_speffect::kLightArmorPerk,
        director_speffect::kGearStatScalingBuff,
        director_speffect::kStatMasteryBuff,
        speffect::kEnemyAdaptedFire,
        speffect::kEnemyAdaptedMagic,
        speffect::kEnemyAdaptedLightning,
        speffect::kEnemyAdaptedDark,
        speffect::kEnemyAdaptedAntiRanged,
        speffect::kEnemyDifficultyDamage,
        speffect::kBossDifficultyDamage,
        nemesis_speffect::kRankBuff1,
        nemesis_speffect::kRankBuff2,
        nemesis_speffect::kRankBuff3,
        nemesis_speffect::kRankBuff4,
        nemesis_speffect::kRankBuff5,
        affix_speffect::kIronclad,
        affix_speffect::kSiphoningDebuff
    };
    std::unordered_set<int32_t> seen;
    for (int32_t id : ids) {
        REQUIRE(id != 5040); // vanilla MP Decrease-1
        REQUIRE(id != 5049); // vanilla MP Recovery + 5
        REQUIRE(seen.insert(id).second);
    }
    REQUIRE(director_speffect::kLightArmorPerk == 232);
    REQUIRE(director_speffect::kLightArmorPerk != kill_buff_speffect_id(KillBuffId::SagesHaste));
    REQUIRE(affix_speffect::kSiphoningDebuff == 236);
    REQUIRE(speffect::kBossDifficultyDamage == 237);
}

TEST_CASE("speed stacking invariant never double-multiplies Heat or speeds up idle mobs", "[invariant]") {
    using namespace lc::core;
    // Idle non-punished enemies stay strictly at 1.0x even at 100% Heat + Blood Moon
    REQUIRE(combine_enemy_anim_speed(EnemyAnimPhase::Idle, 1.0f, 1.28f, 1.12f, 1.15f, false, false) == Catch::Approx(1.0f));
    REQUIRE(combine_enemy_anim_speed(EnemyAnimPhase::Idle, 1.0f, 1.30f, 1.12f, 1.20f, false, true) == Catch::Approx(1.0f));

    // Active attack uses asc_speed once (no double Heat mult)
    REQUIRE(combine_enemy_anim_speed(EnemyAnimPhase::HitboxRelease, 1.0f, 1.21f, 1.0f, 1.0f, false, false) == Catch::Approx(1.21f));
    // Blood Moon adds exactly 1.12x
    REQUIRE(combine_enemy_anim_speed(EnemyAnimPhase::HitboxRelease, 1.0f, 1.20f, 1.12f, 1.0f, false, false) == Catch::Approx(1.344f));

    // AiDirector::eclipse_surge_speed_multiplier ignores Heat completely
    AiDirector dir;
    REQUIRE(dir.set_heat(100.0, false));
    REQUIRE(dir.eclipse_surge_speed_multiplier() == Catch::Approx(1.0f));
    REQUIRE(dir.trigger_eclipse(EclipseType::BloodMoon, false, true));
    REQUIRE(dir.eclipse_surge_speed_multiplier() == Catch::Approx(1.12f));
}

TEST_CASE("player anti-double-dip caps and full-HP Lloyd's gating", "[invariant]") {
    using namespace lc::core;
    PlayerAttributes maxp{};
    maxp.soul_level = 120;
    maxp.vigor = 99; maxp.attunement = 99; maxp.endurance = 99; maxp.vitality = 99;
    maxp.strength = 99; maxp.dexterity = 99; maxp.intelligence = 99; maxp.faith = 99; maxp.luck = 99;
    maxp.equip_load_ratio = 0.25f;

    const ArmorWeightClass heavy4[4] = {
        ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy
    };
    const int32_t regen_tank_rings[4] = {20000, 20410, 20020, 20040}; // Life, Sun Princess, Havel, SteelProt
    const auto gs_regen = evaluate_gear_scaling(maxp, regen_tank_rings, WeaponClassTweak::UltraHeavy, WeaponClassTweak::None, heavy4, 100.0, true);
    const auto ms = evaluate_stat_mastery(maxp);
    // Total passive HP regen: Life RAM (2) + Sun RAM (2) + GearScaling (<=2) + Mastery (<=4) <= 10 HP/s
    REQUIRE(2 + 2 + gs_regen.hp_regen_per_sec + ms.hp_regen_per_sec <= 10);
    // Combined pre-armor physical cut stays meaningful without invulnerability
    REQUIRE(gs_regen.phys_cut_mult * ms.phys_cut_mult >= 0.62f);

    // Spell damage cap: GearScaling * StatMastery spell * luck stays strong & bounded
    const int32_t caster_rings[4] = {20490, 20500, 20510, 20520};
    const auto gs_cast = evaluate_gear_scaling(maxp, caster_rings, WeaponClassTweak::Catalyst, WeaponClassTweak::Catalyst, heavy4, 100.0, true);
    REQUIRE(gs_cast.magic_atk_mult * ms.spell_atk_mult * ms.luck_dmg_mult <= 1.92f);

    // Lloyd's Sword & Shield strictly gated on player_at_full_hp == true
    const int32_t lloyd_rings[4] = {20660, 20670, 0, 0};
    const ArmorWeightClass no_armor[4] = {
        ArmorWeightClass::None, ArmorWeightClass::None, ArmorWeightClass::None, ArmorWeightClass::None
    };
    const auto gs_full = evaluate_gear_scaling(maxp, lloyd_rings, WeaponClassTweak::None, WeaponClassTweak::None, no_armor, 0.0, true);
    const auto gs_hurt = evaluate_gear_scaling(maxp, lloyd_rings, WeaponClassTweak::None, WeaponClassTweak::None, no_armor, 0.0, false);
    REQUIRE(gs_full.phys_atk_mult > 1.0f);
    REQUIRE(gs_full.phys_cut_mult < 1.0f);
    REQUIRE(gs_hurt.phys_atk_mult == Catch::Approx(1.0f));
    REQUIRE(gs_hurt.phys_cut_mult == Catch::Approx(1.0f));

    // Katana tooltip matches 15% stamina code value
    REQUIRE(localized_weapon_tweak_desc(WeaponClassTweak::KatanaOrCurved, "en").find("15%") != std::string::npos);
}

TEST_CASE("unscaled base HP elite gate prevents scaled starter hollows becoming elites", "[invariant]") {
    using namespace lc::core;
    // With unscaled backup HP known: 125 HP hollow scaled to 225 HP -> NOT elite
    REQUIRE_FALSE(is_elite_max_hp(resolve_unscaled_mob_hp(225, 125, true, false)));
    // Without backup HP: fallback division by 1.80x -> 225 / 1.80 = 125 -> NOT elite
    REQUIRE_FALSE(is_elite_max_hp(resolve_unscaled_mob_hp(225, -1, true, false)));
    // Real elite (240 base HP scaled to 492 HP at 2.05x) -> IS elite
    REQUIRE(is_elite_max_hp(resolve_unscaled_mob_hp(492, 240, true, false)));
    REQUIRE(is_elite_max_hp(resolve_unscaled_mob_hp(492, -1, true, false)));
    // Scaled HP (2.05x): 100 * 2.05 = 205 -> NOT elite
    REQUIRE_FALSE(is_elite_max_hp(resolve_unscaled_mob_hp(259, -1, true, true)));
}

TEST_CASE("estus punish excludes idle hollows, distant mobs, and other floors", "[invariant]") {
    using namespace lc::core;
    // Idle hollows (0, 700, 701, 702) unlocked and full HP must NOT receive estus_punish
    for (int32_t idle_id : {0, 700, 701, 702}) {
        REQUIRE_FALSE(can_enemy_receive_estus_punish(5.0f, 0.2f, idle_id, EnemyAnimPhase::Idle, 200, 200, false));
    }
    // Locked-on or damaged or attacking within 14m & |dy| <= 3.5m DO receive estus_punish
    REQUIRE(can_enemy_receive_estus_punish(5.0f, 0.2f, 700, EnemyAnimPhase::Idle, 200, 200, true));
    REQUIRE(can_enemy_receive_estus_punish(5.0f, 0.2f, 700, EnemyAnimPhase::Idle, 150, 200, false));
    REQUIRE(can_enemy_receive_estus_punish(12.0f, 1.0f, 3000, EnemyAnimPhase::Windup, 200, 200, false));
    // Out of range (> 14m) or different floor (|dy| > 3.5m) excluded
    REQUIRE_FALSE(can_enemy_receive_estus_punish(15.0f, 0.2f, 3000, EnemyAnimPhase::Windup, 150, 200, true));
    REQUIRE_FALSE(can_enemy_receive_estus_punish(5.0f, 4.0f, 3000, EnemyAnimPhase::Windup, 150, 200, true));
}

TEST_CASE("percentage Estus and Ashen Estus healing rates and sign matching", "[estus]") {
    using namespace lc::core;
    // Standard DS3 negative percentage scale (e.g. Hidden Blessing -100.0f)
    REQUIRE(compute_estus_change_rate(0, false, -100.0f) == Catch::Approx(-35.0f));
    REQUIRE(compute_estus_change_rate(5, false, -100.0f) == Catch::Approx(-55.0f));
    REQUIRE(compute_estus_change_rate(10, false, -100.0f) == Catch::Approx(-75.0f));
    REQUIRE(compute_estus_change_rate(0, true, -100.0f) == Catch::Approx(-40.0f));
    REQUIRE(compute_estus_change_rate(5, true, -100.0f) == Catch::Approx(-60.0f));
    REQUIRE(compute_estus_change_rate(10, true, -100.0f) == Catch::Approx(-80.0f));

    // Normalized -1.0f reference scale
    REQUIRE(compute_estus_change_rate(0, false, -1.0f) == Catch::Approx(-0.35f));
    REQUIRE(compute_estus_change_rate(10, true, -1.0f) == Catch::Approx(-0.80f));

    // Always strictly negative when reference is negative or default
    for (int32_t u = -2; u <= 12; ++u) {
        REQUIRE(compute_estus_change_rate(u, false) < 0.0f);
        REQUIRE(compute_estus_change_rate(u, true) < 0.0f);
    }
}

TEST_CASE("FMG patcher populates NULL entries and tolerates unsorted/empty groups", "[fmg]") {
    using namespace lc::core;
    auto buf = build_synthetic_fmg_v2({
        {1010000, u""}, // Bandit's Knife NULL *Info slot
        {1020000, u"Existing desc"},
        {9990000, u"Untouched"}
    });
    std::unordered_map<int32_t, std::u16string> appends;
    appends.emplace(1010000, u"+15% Base AR, +30 Crit");
    appends.emplace(1020000, u"+15% Base AR");

    const auto res = clone_and_append_fmg_v2(buf.data(), buf.size(), 0, appends, false);
    REQUIRE(res.ok);
    REQUIRE(res.entries_patched == 2);

    const auto knife = fmg_lookup_string(res.buffer.get(), res.buffer_size, 1010000);
    REQUIRE(knife.has_value());
    REQUIRE(*knife == u"[Living Curse] +15% Base AR, +30 Crit"); // No leading newline on NULL entry!

    const auto exist = fmg_lookup_string(res.buffer.get(), res.buffer_size, 1020000);
    REQUIRE(exist.has_value());
    REQUIRE(*exist == u"Existing desc\n[Living Curse] +15% Base AR");

    // Unsorted group test: swap group 0 and group 1 so binary search falls back to linear scan
    auto unsorted = build_synthetic_fmg_v2({
        {100, u""},
        {500, u""}
    });
    uint8_t grp0[16]{};
    uint8_t grp1[16]{};
    std::memcpy(grp0, unsorted.data() + 0x28, 16);
    std::memcpy(grp1, unsorted.data() + 0x38, 16);
    std::memcpy(unsorted.data() + 0x28, grp1, 16);
    std::memcpy(unsorted.data() + 0x38, grp0, 16);

    std::unordered_map<int32_t, std::u16string> uapp{{100, u"Low"}, {500, u"High"}};
    const auto ures = clone_and_append_fmg_v2(unsorted.data(), unsorted.size(), 0, uapp, false);
    REQUIRE(ures.ok);
    REQUIRE(ures.entries_patched == 2);
}

TEST_CASE("weapon AR, throwAtkRate bonus-over-100, and armor Max HP scaling", "[gear]") {
    using namespace lc::core;
    // throwAtkRate is bonus over 100 in DS3 (0 -> 100 Crit, 10 -> 110 Crit Bandit's Knife)
    REQUIRE(tweak_dagger_critical(0) == 30);
    REQUIRE(tweak_dagger_critical(10) == 40);
    REQUIRE(tweak_dagger_critical(85) == 100);
    REQUIRE(tweak_dagger_critical(-1) == -1);

    // Base AR multipliers across weapon classes
    REQUIRE(weapon_base_ar_multiplier(WeaponClassTweak::Dagger) == Catch::Approx(1.15f));
    REQUIRE(weapon_base_ar_multiplier(WeaponClassTweak::Standard) == Catch::Approx(1.15f));
    REQUIRE(weapon_base_ar_multiplier(WeaponClassTweak::HammerOrMace) == Catch::Approx(1.18f));
    REQUIRE(weapon_base_ar_multiplier(WeaponClassTweak::ShieldPierce) == Catch::Approx(1.20f));
    REQUIRE(weapon_base_ar_multiplier(WeaponClassTweak::UltraHeavy) == Catch::Approx(1.22f));
    REQUIRE(tweak_weapon_base_ar(100, 1.15f) == 115);
    REQUIRE(tweak_weapon_base_ar(100, 1.22f) == 122);
    REQUIRE(tweak_weapon_base_ar(0, 1.22f) == 0);

    // Armor Max HP bonus per piece: Light +3%, Medium +5%, Heavy +7%
    PlayerAttributes pa{};
    pa.soul_level = 20;
    const int32_t no_rings[4] = {-1, -1, -1, -1};
    const ArmorWeightClass light4[4] = {ArmorWeightClass::Light, ArmorWeightClass::Light, ArmorWeightClass::Light, ArmorWeightClass::Light};
    const ArmorWeightClass med4[4] = {ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium};
    const ArmorWeightClass heavy4[4] = {ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy};
    REQUIRE(evaluate_gear_scaling(pa, no_rings, WeaponClassTweak::None, WeaponClassTweak::None, light4, 0.0).max_hp_mult == Catch::Approx(1.12f));
    REQUIRE(evaluate_gear_scaling(pa, no_rings, WeaponClassTweak::None, WeaponClassTweak::None, med4, 0.0).max_hp_mult == Catch::Approx(1.20f));
    REQUIRE(evaluate_gear_scaling(pa, no_rings, WeaponClassTweak::None, WeaponClassTweak::None, heavy4, 0.0).max_hp_mult == Catch::Approx(1.28f));
}

TEST_CASE("net difficulty anti-vanilla-regression (SL10, SL90, glass cannon)", "[balance]") {
    using namespace lc::core;
    const int32_t starter_rings[4] = {-1, -1, -1, -1};
    const ArmorWeightClass med4[4] = {ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium};

    // SL10 starter Knight
    PlayerAttributes sl10{};
    sl10.soul_level = 10; sl10.vigor = 12; sl10.strength = 13; sl10.dexterity = 12;
    const auto p10 = estimate_player_modded_power(sl10, starter_rings, WeaponClassTweak::Standard, WeaponClassTweak::None, med4, true, true);
    PlayerPowerInput in10{30, 0, 10, 0, 4, 0, 0, 0, p10.dps_mult, p10.ehp_mult, p10.elem_ehp_mult};
    const auto comp10 = evaluate_gear_compensation(in10);
    const auto mob10 = evaluate_ascended_difficulty(0.0, false, true, comp10);
    REQUIRE(mob10.total_hp_mult / p10.dps_mult >= 1.50f);
    REQUIRE(mob10.total_dmg_mult / p10.ehp_mult >= 1.10f);

    // SL90 late-game geared knight
    PlayerAttributes sl90{};
    sl90.soul_level = 90; sl90.vigor = 40; sl90.vitality = 30; sl90.strength = 45; sl90.dexterity = 35;
    const int32_t late_rings[4] = {20000, 20030, 20040, 20200};
    const ArmorWeightClass heavy4[4] = {ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy};
    const auto p90 = estimate_player_modded_power(sl90, late_rings, WeaponClassTweak::UltraHeavy, WeaponClassTweak::None, heavy4, true, true);
    PlayerPowerInput in90{34, 0, 90, 9, 4, 4, 4, 2, p90.dps_mult, p90.ehp_mult, p90.elem_ehp_mult};
    const auto comp90 = evaluate_gear_compensation(in90);
    const auto boss90 = evaluate_ascended_difficulty(0.0, true, true, comp90);
    const auto boss90_peak = evaluate_ascended_difficulty(100.0, true, true, comp90);
    REQUIRE(boss90.total_hp_mult / p90.dps_mult >= 1.25f);
    REQUIRE(boss90.total_dmg_mult / p90.ehp_mult >= 1.05f);
    REQUIRE(boss90_peak.total_dmg_mult / p90.ehp_mult >= 1.55f);

    // Glass cannon (high DPS, low EHP <= 1.40x): enemy dmg_mult & elem_dmg_mult stay 1.0f!
    PlayerPowerInput glass{34, 0, 90, 9, 0, 0, 0, 0, 2.20f, 1.15f, 1.15f};
    const auto cg = evaluate_gear_compensation(glass);
    REQUIRE(cg.hp_poise_mult > 1.45f);
    REQUIRE(cg.dmg_mult == Catch::Approx(1.0f));
    REQUIRE(cg.elem_dmg_mult == Catch::Approx(1.0f));
}

TEST_CASE("player-first Bloodsworn clash attribution", "[bloodsworn]") {
    using namespace lc::core;
    // Player damaged within 5s -> ALWAYS credits player even mid-clash next to another Bloodsworn
    REQUIRE(should_credit_player_bloodsworn_kill(true, true, true));
    REQUIRE(should_credit_player_bloodsworn_kill(true, true, false));
    REQUIRE(should_credit_player_bloodsworn_kill(true, false, false));

    // Only another Bloodsworn gets the devour when player did NOT damage within 5s AND in clash AND <= 10m
    REQUIRE_FALSE(should_credit_player_bloodsworn_kill(false, true, true));
    REQUIRE(should_credit_player_bloodsworn_kill(false, false, true));
    REQUIRE(should_credit_player_bloodsworn_kill(false, true, false));
}

TEST_CASE("dynamic zone/SL Bloodsworn souls with tier floors, Shadow Hunt & Serpent", "[bloodsworn]") {
    using namespace lc::core;
    const int32_t early_r1 = compute_revenge_souls(50, 1, 30, 0, 12); // Early floor 1250
    const int32_t mid_r1   = compute_revenge_souls(50, 1, 37, 0, 55); // Mid floor 4000
    const int32_t late_r1  = compute_revenge_souls(50, 1, 34, 0, 88); // Late floor 10000
    const int32_t early_r5 = compute_revenge_souls(50, 5, 30, 0, 12); // Early floor 12000
    const int32_t late_r5  = compute_revenge_souls(50, 5, 51, 0, 100);// Late floor 85000

    REQUIRE(early_r1 == 1250);
    REQUIRE(mid_r1 == 4000);
    REQUIRE(late_r1 == 10000);
    REQUIRE(early_r5 == 12000);
    REQUIRE(late_r5 == 85000);
    REQUIRE(compute_revenge_souls(50, 1, 30, 0, 12, true, false) == 2500);
    REQUIRE(compute_revenge_souls(50, 1, 30, 0, 12, false, true) == 1563);
    REQUIRE(zone_expected_kill_souls(40, 0, 1) == 100);
    REQUIRE(classify_zone_tier(40, 0, 10) == ZoneTier::Early);
    REQUIRE(classify_zone_tier(40, 0, 80) == ZoneTier::Late);
}

TEST_CASE("Vampiric excluded from regular mobs and bosses, Evil Eye+2 removed from Bloodsworn", "[affix][bloodsworn]") {
    using namespace lc::core;
    // Regular mobs NEVER roll Vampiric across 300 seeds
    for (uint64_t seed = 1; seed <= 300; ++seed) {
        const auto afx = assign_affixes(seed, false, false, 0, true, false, true);
        REQUIRE(std::find(afx.begin(), afx.end(), MobAffix::Vampiric) == afx.end());
    }
    // Bosses NEVER roll Vampiric or Volatile across 300 seeds
    for (uint64_t seed = 1; seed <= 300; ++seed) {
        const auto bfx = assign_affixes(seed, false, false, 0, true, true, false);
        REQUIRE(std::find(bfx.begin(), bfx.end(), MobAffix::Vampiric) == bfx.end());
        REQUIRE(std::find(bfx.begin(), bfx.end(), MobAffix::Volatile) == bfx.end());
    }

    // Bloodsworn traits/SpEffects must NEVER apply Evil Eye+2 (112059200)
    REQUIRE(nemesis_speffect::kTraitBloodthirsty1 != 112059200);
    NemesisRecord rec{};
    rec.rank = 5;
    rec.traits = {
        NemesisTrait::Unbreakable, NemesisTrait::Hunter, NemesisTrait::Bloodthirsty,
        NemesisTrait::Elemental, NemesisTrait::Relentless
    };
    const auto fx = nemesis_sp_effects(rec);
    REQUIRE(std::find(fx.begin(), fx.end(), 112059200) == fx.end());
}

TEST_CASE("SpEffect ID uniqueness including native Eclipse icon rows 311/312/321", "[invariant]") {
    using namespace lc::core;
    const std::vector<int32_t> ids = {
        kill_buff_speffect_id(KillBuffId::Bloodlust),
        kill_buff_speffect_id(KillBuffId::SecondWind),
        kill_buff_speffect_id(KillBuffId::CrimsonLeech),
        kill_buff_speffect_id(KillBuffId::IronWill),
        kill_buff_speffect_id(KillBuffId::Executioner),
        kill_buff_speffect_id(KillBuffId::SoulHarvest),
        kill_buff_speffect_id(KillBuffId::Unbreakable),
        kill_buff_speffect_id(KillBuffId::SagesHaste),
        kill_buff_speffect_id(KillBuffId::AshenWell),
        director_speffect::kLightArmorPerk,
        director_speffect::kGearStatScalingBuff,
        director_speffect::kStatMasteryBuff,
        director_speffect::kEclipseShadowHunt,
        director_speffect::kEclipseBloodMoon,
        director_speffect::kEclipseUnstableAsh,
        speffect::kEnemyAdaptedFire,
        speffect::kEnemyAdaptedMagic,
        speffect::kEnemyAdaptedLightning,
        speffect::kEnemyAdaptedDark,
        speffect::kEnemyAdaptedAntiRanged,
        speffect::kEnemyDifficultyDamage,
        speffect::kBossDifficultyDamage,
        nemesis_speffect::kRankBuff1,
        nemesis_speffect::kRankBuff2,
        nemesis_speffect::kRankBuff3,
        nemesis_speffect::kRankBuff4,
        nemesis_speffect::kRankBuff5,
        nemesis_speffect::kPoiseSurge,
        affix_speffect::kIronclad,
        affix_speffect::kSiphoningDebuff,
        affix_speffect::kBloodletterHit,
        affix_speffect::kFrostboundHit
    };
    std::unordered_set<int32_t> seen;
    for (int32_t id : ids) {
        REQUIRE(seen.insert(id).second);
    }
    REQUIRE(nemesis_speffect::kPoiseSurge == 5034);
    REQUIRE(affix_speffect::kBloodletterHit == 5032);
    REQUIRE(affix_speffect::kFrostboundHit == 5033);
    REQUIRE(eclipse_speffect_id(EclipseType::ShadowHunt) == 311);
    REQUIRE(eclipse_speffect_id(EclipseType::BloodMoon) == 312);
    REQUIRE(eclipse_speffect_id(EclipseType::UnstableAsh) == 321);
    REQUIRE(eclipse_donor_icon_speffect_id(EclipseType::ShadowHunt) == 112043000);
    REQUIRE(eclipse_donor_icon_speffect_id(EclipseType::BloodMoon) == 112059300);
    REQUIRE(eclipse_donor_icon_speffect_id(EclipseType::UnstableAsh) == 112005000);
}

TEST_CASE("MsgRepository FMG slot IDs match DS3 1.15.2.0 and never collide with Goods", "[fmg]") {
    using namespace lc::core;
    REQUIRE(kWeaponFmgSlots == std::array<uint32_t, 8>{110u, 21u, 218u, 258u, 100u, 25u, 222u, 262u});
    REQUIRE(kArmorFmgSlots == std::array<uint32_t, 8>{114u, 22u, 219u, 259u, 106u, 26u, 223u, 263u});
    REQUIRE(kRingFmgSlots == std::array<uint32_t, 8>{112u, 23u, 220u, 260u, 109u, 27u, 224u, 264u});

    const std::unordered_set<uint32_t> goods_slots = {20u, 24u, 217u, 221u, 257u, 261u};
    std::unordered_set<uint32_t> all;
    for (const auto* arr : {&kWeaponFmgSlots, &kArmorFmgSlots, &kRingFmgSlots}) {
        for (uint32_t id : *arr) {
            REQUIRE(goods_slots.find(id) == goods_slots.end());
            REQUIRE(all.insert(id).second);
        }
    }
}

TEST_CASE("100% equippable gear coverage (shields, ranged, armor, all rings)", "[gear]") {
    using namespace lc::core;
    // Shield classification & strict stability cap < 100
    REQUIRE(classify_weapon_tweak(12, 48, false, 2) == WeaponClassTweak::SmallShield);
    REQUIRE(classify_weapon_tweak(12, 48, false, 0) == WeaponClassTweak::MediumShield);
    REQUIRE(classify_weapon_tweak(12, 47, false, 1) == WeaponClassTweak::Greatshield);
    REQUIRE(classify_weapon_tweak(12, 48, false, 1) == WeaponClassTweak::Greatshield);
    REQUIRE(is_shield_tweak(WeaponClassTweak::SmallShield));
    REQUIRE(is_shield_tweak(WeaponClassTweak::MediumShield));
    REQUIRE(is_shield_tweak(WeaponClassTweak::Greatshield));
    REQUIRE_FALSE(is_shield_tweak(WeaponClassTweak::Ranged));

    REQUIRE(tweak_shield_stability(55, WeaponClassTweak::SmallShield) == 65);
    REQUIRE(tweak_shield_stability(65, WeaponClassTweak::SmallShield) == 68);
    REQUIRE(tweak_shield_stability(75, WeaponClassTweak::MediumShield) == 80);
    REQUIRE(tweak_shield_stability(85, WeaponClassTweak::Greatshield) == 92);
    REQUIRE(tweak_shield_stability(95, WeaponClassTweak::Greatshield) < 100);
    REQUIRE(tweak_shield_phys_guard(85.0f, WeaponClassTweak::Greatshield) == Catch::Approx(100.0f));
    REQUIRE(tweak_shield_phys_guard(80.0f, WeaponClassTweak::SmallShield) == Catch::Approx(90.0f));
    REQUIRE(tweak_shield_elem_guard(70.0f, WeaponClassTweak::MediumShield) == Catch::Approx(88.0f));
    REQUIRE(tweak_shield_elem_guard(80.0f, WeaponClassTweak::Greatshield) == Catch::Approx(94.0f));
    REQUIRE(tweak_ranged_guard_poise(20) == 25);
    REQUIRE(tweak_greatshield_poise_dmg(40) == 54);

    // Ranged, Torch, Whip, Fist, Catalyst & weapon_category fallbacks (ammo excluded)
    REQUIRE(classify_weapon_tweak(10, 44, false, 0) == WeaponClassTweak::Ranged);
    REQUIRE(classify_weapon_tweak(11, 46, false, 0) == WeaponClassTweak::Ranged);
    REQUIRE(classify_weapon_tweak(1, 49, false, 3) == WeaponClassTweak::Standard);
    REQUIRE(classify_weapon_tweak(1, 43, false, 0) == WeaponClassTweak::ShieldPierce);
    REQUIRE(classify_weapon_tweak(9, 42, false, 0) == WeaponClassTweak::Standard);
    REQUIRE(classify_weapon_tweak(8, 255, false, 0) == WeaponClassTweak::Catalyst);
    REQUIRE(classify_weapon_tweak(13, 0, false, 0) == WeaponClassTweak::None);
    REQUIRE(classify_weapon_tweak(14, 0, false, 0) == WeaponClassTweak::None);
    REQUIRE(classify_weapon_tweak(0, 255, false, 0) == WeaponClassTweak::Dagger);
    REQUIRE(classify_weapon_tweak(3, 255, false, 0) == WeaponClassTweak::KatanaOrCurved);
    REQUIRE(classify_weapon_tweak(5, 255, false, 0) == WeaponClassTweak::HammerOrMace);
    REQUIRE(classify_weapon_tweak(6, 255, false, 0) == WeaponClassTweak::Standard);

    // ID eligibility filters
    REQUIRE_FALSE(is_equippable_weapon_id(400000));   // Arrow
    REQUIRE_FALSE(is_equippable_weapon_id(90060000)); // Debug shield
    REQUIRE(is_equippable_weapon_id(2000000));        // Shortsword
    REQUIRE(is_equippable_weapon_id(23010000));       // Follower Torch
    REQUIRE_FALSE(is_equippable_protector_id(900000));// Naked head
    REQUIRE_FALSE(is_equippable_protector_id(950000));// No Travel Gear
    REQUIRE(is_equippable_protector_id(101000));      // Armor of Favor
    REQUIRE(classify_armor_tier(0, 0.0f) == ArmorWeightClass::Light);
    REQUIRE(classify_armor_tier(4, 5.0f) == ArmorWeightClass::None);

    // All equippable rings (20000..21000) receive category + tooltip; covenants excluded
    const int32_t covenants[] = {10000, 10020, 10030, 10040, 10050, 10060, 10070, 10080, 10090};
    for (int32_t cid : covenants) {
        REQUIRE(classify_universal_ring(cid) == UniversalRingCategory::None);
    }
    const int32_t all_rings[] = {
        20000,20001,20002,20003,20010,20011,20012,20013,20020,20021,20022,20023,
        20030,20031,20032,20033,20040,20041,20042,20043,20050,20051,20052,20060,
        20061,20062,20070,20071,20072,20080,20081,20082,20090,20091,20100,20101,
        20110,20111,20120,20130,20131,20140,20141,20142,20150,20160,20170,20180,
        20190,20191,20192,20193,20200,20210,20230,20231,20240,20241,20250,20251,
        20270,20271,20272,20280,20281,20282,20290,20300,20310,20320,20330,20370,
        20380,20390,20391,20392,20393,20400,20401,20402,20403,20410,20420,20430,
        20440,20450,20460,20470,20480,20490,20500,20510,20520,20540,20550,20560,
        20580,20590,20591,20592,20593,20600,20610,20620,20630,20660,20670,20700,
        20710,20720,20730,20740,20750,20790,20830,21000
    };
    for (int32_t rid : all_rings) {
        CAPTURE(rid);
        REQUIRE(classify_universal_ring(rid) != UniversalRingCategory::None);
        REQUIRE_FALSE(localized_universal_ring_desc(rid).empty());
    }
    REQUIRE(classify_universal_ring(20550) == UniversalRingCategory::PrisonersChain);
    REQUIRE(classify_universal_ring(20600) == UniversalRingCategory::Calamity);
    REQUIRE(classify_universal_ring(20280) == UniversalRingCategory::SpellBoost);
    REQUIRE(classify_universal_ring(20050) == UniversalRingCategory::Stoneplate);
    REQUIRE(classify_universal_ring(21000) == UniversalRingCategory::ResistBite);
}

TEST_CASE("9-build independent balance matrix (0% Heat baseline, 100% Heat ~2.0x)", "[balance]") {
    using namespace lc::core;
    struct SimBuild {
        const char* name;
        PlayerAttributes attrs;
        int32_t rings[4];
        WeaponClassTweak rw;
        WeaponClassTweak lw;
        ArmorWeightClass armor[4];
        uint8_t area;
        uint8_t block;
        int32_t upg;
    };

    const SimBuild builds[] = {
        {"1. Starter Melee SL10", {10, 12, 10, 11, 12, 13, 12, 10, 10, 10, 0.50f},
         {20000, -1, -1, -1}, WeaponClassTweak::Standard, WeaponClassTweak::None,
         {ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium}, 30, 0, 0},
        {"2. SL1 Challenge", {1, 10, 10, 10, 10, 10, 10, 10, 10, 10, 0.48f},
         {20000, 20010, -1, -1}, WeaponClassTweak::Standard, WeaponClassTweak::None,
         {ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium}, 35, 0, 3},
        {"3. Mid Melee SL55", {55, 27, 10, 20, 20, 28, 18, 10, 10, 10, 0.55f},
         {20000, 20010, 20030, 20040}, WeaponClassTweak::Standard, WeaponClassTweak::None,
         {ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium}, 37, 0, 6},
        {"4. Mid Caster SL55", {55, 20, 24, 14, 12, 10, 12, 32, 10, 10, 0.35f},
         {20490, 20231, 20000, 20010}, WeaponClassTweak::Catalyst, WeaponClassTweak::None,
         {ArmorWeightClass::Light, ArmorWeightClass::Light, ArmorWeightClass::Light, ArmorWeightClass::Light}, 37, 0, 6},
        {"5. Late Tank SL100", {100, 40, 10, 30, 40, 40, 18, 10, 10, 10, 0.65f},
         {20000, 20030, 20020, 20040}, WeaponClassTweak::UltraHeavy, WeaponClassTweak::None,
         {ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy}, 30, 1, 10},
        {"6. Late Pure Caster SL100", {100, 25, 30, 18, 12, 10, 14, 50, 10, 10, 0.35f},
         {20490, 20231, 20000, 20010}, WeaponClassTweak::Catalyst, WeaponClassTweak::None,
         {ArmorWeightClass::Light, ArmorWeightClass::Light, ArmorWeightClass::Light, ArmorWeightClass::Light}, 30, 1, 10},
        {"7. Late Bleed Assassin SL100", {100, 30, 10, 22, 14, 14, 40, 10, 10, 40, 0.42f},
         {20000, 20010, 20030, 20380}, WeaponClassTweak::KatanaOrCurved, WeaponClassTweak::None,
         {ArmorWeightClass::Light, ArmorWeightClass::Light, ArmorWeightClass::Light, ArmorWeightClass::Light}, 30, 1, 10},
        {"8. Mid Max-Stacked SL60", {60, 30, 10, 22, 25, 30, 22, 10, 10, 10, 0.58f},
         {20000, 20030, 20040, 20460}, WeaponClassTweak::Standard, WeaponClassTweak::MediumShield,
         {ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium, ArmorWeightClass::Medium}, 37, 0, 7},
        {"9. Late Max-Meta SL125", {125, 45, 14, 35, 40, 50, 40, 10, 10, 15, 0.68f},
         {20000, 20030, 20040, 20550}, WeaponClassTweak::UltraHeavy, WeaponClassTweak::Greatshield,
         {ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy, ArmorWeightClass::Heavy}, 51, 0, 10}
    };

    for (const auto& b : builds) {
        CAPTURE(b.name);
        const auto pow = estimate_player_modded_power(b.attrs, b.rings, b.rw, b.lw, b.armor, true, true);
        int32_t ring_cnt = 0;
        int32_t rew_cnt = 0;
        for (int i = 0; i < 4; ++i) {
            if (b.rings[i] > 0) {
                ++ring_cnt;
                if (classify_universal_ring(b.rings[i]) != UniversalRingCategory::None) ++rew_cnt;
            }
        }
        PlayerPowerInput in{b.area, b.block, b.attrs.soul_level, b.upg, 4, ring_cnt, rew_cnt, 0,
                            pow.dps_mult, pow.ehp_mult, pow.elem_ehp_mult};
        const auto comp = evaluate_gear_compensation(in);
        const auto m0 = evaluate_ascended_difficulty(0.0, false, true, comp, false);
        const auto b0 = evaluate_ascended_difficulty(0.0, true, true, comp, false);
        const auto m100 = evaluate_ascended_difficulty(100.0, false, true, comp, false);
        const auto b100 = evaluate_ascended_difficulty(100.0, true, true, comp, false);

        const float net_mhp0 = m0.total_hp_mult / pow.dps_mult;
        const float net_bhp0 = b0.total_hp_mult / pow.dps_mult;
        const float net_bpd0 = b0.total_dmg_mult / pow.ehp_mult;
        const float net_bed0 = b0.total_elem_dmg_mult / pow.elem_ehp_mult;

        REQUIRE(net_mhp0 >= 1.60f);
        REQUIRE(net_mhp0 <= 1.95f);
        REQUIRE(net_bhp0 >= 1.75f);
        REQUIRE(net_bhp0 <= 2.10f);
        REQUIRE(net_bpd0 >= 1.30f);
        REQUIRE(net_bpd0 <= 1.55f);
        REQUIRE(net_bed0 >= 1.30f);
        REQUIRE(net_bed0 <= 1.55f);

        // 100% Heat (pre-Surge) cleanly ~2.0x harder than 0% Heat on BOTH HP and Phys/Elem DMG
        const float hp_ratio_m = (m100.total_hp_mult / pow.dps_mult) / net_mhp0;
        const float hp_ratio_b = (b100.total_hp_mult / pow.dps_mult) / net_bhp0;
        const float pd_ratio_b = (b100.total_dmg_mult / pow.ehp_mult) / net_bpd0;
        const float ed_ratio_b = (b100.total_elem_dmg_mult / pow.elem_ehp_mult) / net_bed0;
        REQUIRE(hp_ratio_m >= 1.90f);
        REQUIRE(hp_ratio_m <= 2.08f);
        REQUIRE(hp_ratio_b >= 1.90f);
        REQUIRE(hp_ratio_b <= 2.08f);
        REQUIRE(pd_ratio_b >= 1.90f);
        REQUIRE(pd_ratio_b <= 2.08f);
        REQUIRE(ed_ratio_b >= 1.90f);
        REQUIRE(ed_ratio_b <= 2.08f);
        REQUIRE(b100.sp_incoming_cut_rate > 0.12f);
    }
}

TEST_CASE("Bloodsworn unscaled HP, Poise Surge anti-stunlock, 18s Flask CD & 28m ranged attacker", "[bloodsworn]") {
    using namespace lc::core;
    // Lothric Knight 110500 vanilla 357 HP -> even if live max_hp is 732, resolves back to 357!
    const int32_t vanilla = resolve_unscaled_mob_hp(732, 357, true, true);
    REQUIRE(vanilla == 357);
    const int32_t r1 = compute_bloodsworn_max_hp(vanilla, 1);
    const int32_t r5 = compute_bloodsworn_max_hp(vanilla, 5);
    REQUIRE(r1 == 1450); // max(floor 1450, 357 * 4.00 = 1428) -> 1450
    REQUIRE(r5 == 5800); // max(floor 5800, 357 * 9.60 = 3427) -> 5800

    // Anti-stunlock Poise Surge trigger (2+ hits in 1.8s OR >=15% HP in 2.0s) & 6.0s cooldown
    REQUIRE_FALSE(should_trigger_bloodsworn_poise_surge(1, 100, 1450, 10000ULL, 0ULL));
    REQUIRE(should_trigger_bloodsworn_poise_surge(2, 100, 1450, 10000ULL, 0ULL));
    REQUIRE(should_trigger_bloodsworn_poise_surge(1, 220, 1450, 10000ULL, 0ULL));
    REQUIRE_FALSE(should_trigger_bloodsworn_poise_surge(3, 500, 1450, 15999ULL, 10000ULL));
    REQUIRE(should_trigger_bloodsworn_poise_surge(2, 100, 1450, 16000ULL, 10000ULL));

    // 28m ranged archer/caster attribution succeeds; > 28m rejected
    WorldStateSnapshot rsnap{};
    rsnap.map_id = MapId::from_u32((30u << 24) | (0u << 16));
    ActorSnapshot archer{};
    archer.chr_ptr = 0xA4C4;
    archer.character_id = 110000;
    archer.team_type = 6;
    archer.hp = 120;
    archer.max_hp = 120;
    archer.distance = 24.0f;
    archer.anim_id = 3001;
    rsnap.nearby_hostiles = {archer};
    REQUIRE(select_last_attacker(rsnap, 1000ULL).has_value());
    rsnap.nearby_hostiles[0].distance = 29.0f;
    REQUIRE_FALSE(select_last_attacker(rsnap, 1000ULL).has_value());

    // Crimson Flask 18.0s cooldown
    REQUIRE(should_start_bloodsworn_heal(300, 1000, 2, 10000ULL, 0ULL));
    REQUIRE_FALSE(should_start_bloodsworn_heal(300, 1000, 2, 17400ULL, 10000ULL));
    REQUIRE_FALSE(should_start_bloodsworn_heal(300, 1000, 2, 27999ULL, 10000ULL));
    REQUIRE(should_start_bloodsworn_heal(300, 1000, 2, 28000ULL, 10000ULL));
}

TEST_CASE("dead-mob rejection and single-promotion-per-death latch", "[bloodsworn]") {
    using namespace lc::core;
    // Dead dog regression test: hp <= 0 actor within 1m MUST NEVER be selected as last_attacker
    WorldStateSnapshot snap{};
    snap.map_id = MapId::from_u32((30u << 24) | (0u << 16));
    ActorSnapshot dead_dog{};
    dead_dog.chr_ptr = 0xDEAD;
    dead_dog.character_id = 109000;
    dead_dog.team_type = 6;
    dead_dog.hp = 0;
    dead_dog.max_hp = 120;
    dead_dog.distance = 1.0f;
    dead_dog.anim_id = 3001;
    snap.nearby_hostiles = {dead_dog};
    REQUIRE_FALSE(select_last_attacker(snap, 1000ULL).has_value());

    // Single-promotion-per-death latch blocks duplicate promotions during the same death
    DeathPromotionLatch latch{};
    REQUIRE(latch.try_consume_death_promotion(0, true));
    REQUIRE_FALSE(latch.try_consume_death_promotion(0, true));
    // Brief alive blip < 2.0s must NOT reset latch
    latch.update_alive_state(500, false, 1000ULL);
    latch.update_alive_state(500, false, 2999ULL);
    REQUIRE_FALSE(latch.try_consume_death_promotion(0, true));
    // Alive & non-fading for >= 2.0s resets latch cleanly
    latch.update_alive_state(500, false, 1000ULL);
    latch.update_alive_state(500, false, 3000ULL);
    REQUIRE_FALSE(latch.try_consume_death_promotion(0, false)); // dead killer rejected, death consumed
    REQUIRE_FALSE(latch.try_consume_death_promotion(0, true));
}

TEST_CASE("FIFO banner queue, ellipsize, boss allowlist, m40_00 split, char DB & Blood Moon text", "[ui][director]") {
    using namespace lc::core;
    // FIFO banner queue + capacity 4 + hand-off expiration
    BannerQueue q;
    q.push({"First", "", 0, 1000ULL, CoreBannerStyle::Standard}, 100ULL);
    q.push({"Second", "", 0, 1500ULL, CoreBannerStyle::BuffGained}, 150ULL);
    q.push({"Third", "", 0, 1000ULL, CoreBannerStyle::Standard}, 200ULL);
    q.push({"Fourth", "", 0, 1000ULL, CoreBannerStyle::Standard}, 250ULL);
    q.push({"Fifth", "", 0, 1000ULL, CoreBannerStyle::Standard}, 300ULL);
    REQUIRE(q.size() == 4u);
    REQUIRE(q.active(500ULL).text == "First");
    REQUIRE(q.active(1100ULL).text == "Second");
    REQUIRE(q.active(2600ULL).text == "Third");
    REQUIRE(ellipsize_text("Short", 10) == "Short");
    REQUIRE(ellipsize_text("ABCDEFGHIJKLMNOP", 10) == "ABCDEFG...");

    // Named-boss-only victory soul bonus (High Wall Wyvern 314110 rejected, Vordt 224000 accepted)
    REQUIRE_FALSE(is_eligible_boss_victory_soul_bonus("3140", 314110));
    REQUIRE(is_eligible_boss_victory_soul_bonus("2240", 224000));

    // m40_00 Cemetery of Ash (SL 8) vs Untended Graves (SL 80 when player_sl >= 45)
    REQUIRE(zone_expected_baseline(40, 0, 10).expected_sl == 8);
    REQUIRE(zone_expected_baseline(40, 0, 80).expected_sl == 80);
    REQUIRE(zone_expected_kill_souls(40, 0, 80) == 1200);

    // Per-character DB filename scoping
    REQUIRE(make_character_db_filename("") == "living_curse_default.db");
    REQUIRE(make_character_db_filename("   ") == "living_curse_default.db");
    const std::string a = make_character_db_filename("Ashen One");
    const std::string b = make_character_db_filename("Pyromancer");
    REQUIRE(a == make_character_db_filename("  Ashen One  "));
    REQUIRE(a != b);
    REQUIRE(a.find("living_curse_") == 0);
    REQUIRE(a.rfind(".db") == a.size() - 3);

    // Blood Moon banner text matches actual +12% surge speed
    REQUIRE(format_eclipse_banner(EclipseType::BloodMoon, "en").find("+12% speed") != std::string::npos);
    REQUIRE(format_eclipse_banner(EclipseType::BloodMoon, "en").find("+20% speed") == std::string::npos);
}
