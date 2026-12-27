#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "lc/core/adaptation.hpp"
#include "lc/core/affix.hpp"
#include "lc/core/config.hpp"
#include "lc/core/director.hpp"
#include "lc/core/gear_rework.hpp"
#include "lc/core/localization.hpp"
#include "lc/core/world_state.hpp"

#include <filesystem>

using lc::core::AiDirector;
using lc::core::Config;
using lc::core::EclipseType;
using lc::core::MapId;
using lc::core::MobAffix;
using lc::core::RingPatchKind;
using lc::core::Vec3;
using lc::core::WeaponClassTweak;

TEST_CASE("Firelink interior bounds protect shrine while Cemetery of Ash & Gundyr stay combat", "[safezone]") {
    const MapId m40 = MapId::from_u32(0x28000000u); // m40_00_00_00
    REQUIRE(m40.is_firelink());

    // Actual 01_firelink.sl2 bonfire coords -> SAFE
    REQUIRE(lc::core::is_firelink_shrine_interior(m40, Vec3{269.62f, -56.29f, 605.39f}));
    // Inside shrine interior edge
    REQUIRE(lc::core::is_firelink_shrine_interior(m40, Vec3{245.0f, -50.0f, 620.0f}));

    // Outside: Cemetery of Ash / Iudex Gundyr arena -> ACTIVE COMBAT
    REQUIRE_FALSE(lc::core::is_firelink_shrine_interior(m40, Vec3{140.0f, -64.0f, 530.0f}));
    REQUIRE_FALSE(lc::core::is_firelink_shrine_interior(m40, Vec3{200.0f, -55.0f, 580.0f}));

    // Other map never treated as Firelink interior
    const MapId m30 = MapId::from_u32(0x1E000000u);
    REQUIRE_FALSE(lc::core::is_firelink_shrine_interior(m30, Vec3{269.62f, -56.29f, 605.39f}));

    // SprjFade loading flag triggers SafeZone::Loading
    lc::core::WorldStateSnapshot snap{};
    snap.in_world = true;
    snap.map_id = m30;
    snap.is_fading = true;
    REQUIRE(lc::core::evaluate_safe_zone(snap) == lc::core::SafeZoneReason::Loading);
}

TEST_CASE("Combined AnimSpeed safety ceilings enforce 1.55x HC, 1.58x NM, and 1.65x punish", "[balance]") {
    REQUIRE(lc::core::clamp_combined_anim_speed(2.20f, false, false) == Catch::Approx(1.55f));
    REQUIRE(lc::core::clamp_combined_anim_speed(2.20f, false, true) == Catch::Approx(1.58f));
    REQUIRE(lc::core::clamp_combined_anim_speed(1.25f, false, false) == Catch::Approx(1.25f));
    REQUIRE(lc::core::clamp_combined_anim_speed(2.20f, true, false) == Catch::Approx(1.65f));
    REQUIRE(lc::core::clamp_combined_anim_speed(0.30f, false, false) == Catch::Approx(0.58f));
}

TEST_CASE("Boss arena Director is active across presets", "[director]") {
    AiDirector dir;
    Config hc{};
    hc.preset = "Hardcore";
    REQUIRE(dir.set_heat(80.0, false));
    REQUIRE(dir.trigger_eclipse(EclipseType::BloodMoon, false, true));

    // Active across presets; Blood Moon adds 1.12x surge speed independently of Heat
    REQUIRE(dir.eclipse_surge_speed_multiplier() == Catch::Approx(1.12f));
    dir.tick(10.0, false, true, hc);
    REQUIRE(dir.heat_pct() > 80.0);

    Config nm = hc;
    nm.preset = "Nightmare";
    REQUIRE(dir.set_heat(100.0, false));
    REQUIRE(lc::core::evaluate_ascended_difficulty(100.0, true, true).action_speed_mult == Catch::Approx(1.28f));
    dir.on_boss_fog_cutoff(false); // leave boss arena so anti-cheese chase boost applies
    REQUIRE(lc::core::evaluate_ascended_difficulty(100.0, false, true).action_speed_mult == Catch::Approx(1.24f));
}

TEST_CASE("Heat soul multiplier calculates exact bonus delta", "[director]") {
    REQUIRE(lc::core::compute_heat_bonus_souls(100, 0.0, EclipseType::None) == 0);
    REQUIRE(lc::core::compute_heat_bonus_souls(100, 25.0, EclipseType::None) == 25);   // 1.25x -> +25
    REQUIRE(lc::core::compute_heat_bonus_souls(100, 50.0, EclipseType::None) == 50);   // 1.50x -> +50
    REQUIRE(lc::core::compute_heat_bonus_souls(100, 75.0, EclipseType::None) == 100);  // 2.00x -> +100
    REQUIRE(lc::core::compute_heat_bonus_souls(100, 100.0, EclipseType::None) == 150); // 2.50x -> +150
    // Shadow Hunt doubles total multiplier: 1.50 * 2 = 3.00x -> +200 bonus
    REQUIRE(lc::core::compute_heat_bonus_souls(100, 50.0, EclipseType::ShadowHunt) == 200);
}

TEST_CASE("All base and DLC DS3 bosses have English names", "[i18n]") {
    REQUIRE(lc::core::localized_boss_name("5110", 511000, "en") == "Iudex Gundyr");
    REQUIRE(lc::core::localized_boss_name("", 511100, "en") == "Champion Gundyr");
    REQUIRE(lc::core::localized_boss_name("2240", 224000, "en") == "Vordt of the Boreal Valley");
    REQUIRE(lc::core::localized_boss_name("", 514000, "en") == "Pontiff Sulyvahn");
    REQUIRE(lc::core::localized_boss_name("", 527000, "en") == "Dancer of the Boreal Valley");
    REQUIRE(lc::core::localized_boss_name("", 316000, "en") == "Dragonslayer Armour");
    REQUIRE(lc::core::localized_boss_name("", 501000, "en") == "Nameless King");
    REQUIRE(lc::core::localized_boss_name("", 528000, "en") == "Soul of Cinder");
    REQUIRE(lc::core::localized_boss_name("", 602000, "en") == "Sister Friede");
    REQUIRE(lc::core::localized_boss_name("", 502001, "en") == "Demon in Pain");
    REQUIRE(lc::core::localized_boss_name("", 502002, "en") == "Demon from Below");
    REQUIRE(lc::core::localized_boss_name("", 21800, "en") == "Halflight, Spear of the Church");
    REQUIRE(lc::core::localized_boss_name("", 621100, "en") == "Darkeater Midir");
    REQUIRE(lc::core::localized_boss_name("", 620000, "en") == "Slave Knight Gael");
}

TEST_CASE("Mob Affixes assign deterministically and compute Vampiric/Enraged math", "[affix]") {
    const auto r1 = lc::core::assign_affixes(0x12345678ULL, false, true, 1, false);
    REQUIRE(r1.size() == 1);
    const auto r3 = lc::core::assign_affixes(0x12345678ULL, false, true, 3, false);
    REQUIRE(r3.size() == 2);
    REQUIRE(r3[0] != r3[1]);

    REQUIRE(lc::core::vampiric_heal_amount(100) == 12);
    REQUIRE(lc::core::vampiric_heal_amount(0) == 0);
    REQUIRE(lc::core::is_enraged_active(40, 100));
    REQUIRE_FALSE(lc::core::is_enraged_active(41, 100));
    REQUIRE_FALSE(lc::core::is_enraged_active(0, 100));

    REQUIRE(lc::core::localized_affix_name(MobAffix::Vampiric, "en") == "Vampiric");
    REQUIRE(lc::core::localized_affix_name(MobAffix::Volatile, "en") == "Volatile");
}

TEST_CASE("Gear rework catalog, weapon tweaks, and INI round-trip", "[gear]") {
    REQUIRE(lc::core::ring_rework_catalog().size() == 20);
    REQUIRE(lc::core::lookup_reworked_ring(20000) != nullptr);
    REQUIRE(lc::core::lookup_reworked_ring(20003)->kind == RingPatchKind::Life); // Life Ring+3
    REQUIRE(lc::core::lookup_reworked_ring(20010 | 0x20000000)->kind == RingPatchKind::Chloranthy);
    REQUIRE(lc::core::lookup_reworked_ring(99999) == nullptr);

    const int32_t rings[4] = {20010, -1, 20400, -1};
    REQUIRE(lc::core::player_has_ring(rings, RingPatchKind::Chloranthy));
    REQUIRE(lc::core::player_has_ring(rings, RingPatchKind::SilverSerpent));
    REQUIRE_FALSE(lc::core::player_has_ring(rings, RingPatchKind::Havel));

    REQUIRE(lc::core::classify_weapon_tweak(0, 20) == WeaponClassTweak::Dagger);
    REQUIRE(lc::core::classify_weapon_tweak(0, 25) == WeaponClassTweak::UltraHeavy);
    REQUIRE(lc::core::classify_weapon_tweak(50, 38) == WeaponClassTweak::ShieldPierce);
    REQUIRE(lc::core::tweak_weapon_poise_or_stamina(100) == 140);
    REQUIRE(lc::core::tweak_dagger_critical(0) == 30);
    REQUIRE(lc::core::tweak_dagger_critical(10) == 40);
    REQUIRE(lc::core::tweak_dagger_critical(85) == 100);
    REQUIRE(lc::core::tweak_shield_pierce(0) == 65);
    REQUIRE(lc::core::tweak_shield_pierce(70) == 70);

    const std::filesystem::path tmp = std::filesystem::temp_directory_path() / "lc_test_cfg.ini";
    Config c{};
    c.affixes = false;
    c.gear_rework = true;
    REQUIRE(lc::core::save_config_to_file(tmp, c));
    const Config loaded = lc::core::load_config_from_file(tmp);
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    // locks unified core modules ON regardless of legacy INI values
    REQUIRE(loaded.affixes == true);
    REQUIRE(loaded.gear_rework == true);
}

TEST_CASE("Hotfix Ring of Favor stamina multiplier direction and GuardBreaker cooldown", "[gear][affix]") {
    // Ring of Favor maxStaminaCutRate (0x018) is a >1.0 multiplier in DS3 (1.085..1.115) - must BUFF, never nerf!
    const float fav0 = lc::core::tweak_favor_stamina_rate(1.085f);
    REQUIRE(fav0 > 1.085f);
    REQUIRE(fav0 == Catch::Approx(1.15f).margin(0.002f));
    REQUIRE(lc::core::tweak_favor_stamina_rate(1.115f) > 1.115f);
    REQUIRE(lc::core::tweak_favor_stamina_rate(1.50f) == Catch::Approx(1.35f)); // safety clamp
    REQUIRE(lc::core::tweak_favor_stamina_rate(0.0f) == Catch::Approx(0.0f));

    // GuardBreaker 0.65s per-enemy cooldown prevents multi-tick instant guard-breaks
    REQUIRE(lc::core::can_trigger_guard_breaker(1000ULL, 0ULL));
    REQUIRE_FALSE(lc::core::can_trigger_guard_breaker(1200ULL, 1000ULL));
    REQUIRE_FALSE(lc::core::can_trigger_guard_breaker(1649ULL, 1000ULL));
    REQUIRE(lc::core::can_trigger_guard_breaker(1650ULL, 1000ULL));
    REQUIRE(lc::core::can_trigger_guard_breaker(2500ULL, 1000ULL));
}

TEST_CASE("Boss registry includes Champion's Gravetender, excludes HP dummy and Deacon adds, and NG+ dampens cleanly", "[boss][director][i18n]") {
    REQUIRE(lc::core::is_named_boss("", 21300));
    REQUIRE(lc::core::localized_boss_name("", 21300, "en") == "Champion's Gravetender");
    REQUIRE_FALSE(lc::core::is_named_boss("", 502000)); // Demon Prince - HP Dummy
    REQUIRE(lc::core::is_named_boss("", 502001));       // Demon in Pain
    REQUIRE(lc::core::is_named_boss("", 502002));       // Demon from Below
    REQUIRE(lc::core::is_named_boss("", 522000));       // Deacons of the Deep (true boss)
    REQUIRE_FALSE(lc::core::is_named_boss("", 522098)); // HP dummy
    REQUIRE_FALSE(lc::core::is_named_boss("", 522100)); // Fat Deacon add
    REQUIRE_FALSE(lc::core::is_named_boss("", 522301)); // Regular Deacon add

    // NG+ dampening relative to NG+0 while staying strictly above vanilla NG+
    const auto ng0 = lc::core::evaluate_ascended_difficulty(50.0, true, true, {}, false, 0);
    const auto ng1 = lc::core::evaluate_ascended_difficulty(50.0, true, true, {}, false, 1);
    const auto ng3 = lc::core::evaluate_ascended_difficulty(50.0, true, true, {}, false, 3);
    const auto ng7 = lc::core::evaluate_ascended_difficulty(50.0, true, true, {}, false, 7);
    REQUIRE(ng1.total_hp_mult < ng0.total_hp_mult);
    REQUIRE(ng3.total_hp_mult < ng1.total_hp_mult);
    REQUIRE(ng7.total_hp_mult < ng3.total_hp_mult);
    REQUIRE(ng7.total_hp_mult >= ng0.base_npc_hp_mult * 0.65f);
    REQUIRE(ng1.total_dmg_mult < ng0.total_dmg_mult);
    REQUIRE(ng7.total_dmg_mult < ng1.total_dmg_mult);
    REQUIRE(ng7.total_dmg_mult >= 1.20f);
    REQUIRE(ng7.total_elem_dmg_mult >= 1.20f);
    // At NG+0, sp_incoming_cut_rate remains <= 1.0f; at high NG+ 0% Heat, dampening works cleanly.
    REQUIRE(ng0.sp_incoming_cut_rate <= 1.0f);
    const auto ng7_h0 = lc::core::evaluate_ascended_difficulty(0.0, true, true, {}, false, 7);
    REQUIRE(ng7_h0.sp_incoming_cut_rate > 1.0f);
    REQUIRE(ng7_h0.sp_incoming_cut_rate <= 1.45f);

    // UTF-8 codepoint-safe ellipsize_text never splits multi-byte sequences (· / —)
    const std::string utf8_src = "Bloodsworn \xE2\x80\x94 Ironclad \xC2\xB7 Relentless";
    const std::string ell = lc::core::ellipsize_text(utf8_src, 15);
    REQUIRE(ell.size() >= 3);
    REQUIRE(ell.substr(ell.size() - 3) == "...");
    // Verify valid UTF-8 continuation bytes after ellipsizing
    size_t i = 0;
    while (i < ell.size()) {
        const auto c = static_cast<unsigned char>(ell[i]);
        if (c < 0x80u) { ++i; }
        else if ((c & 0xE0u) == 0xC0u) { REQUIRE(i + 1 < ell.size()); REQUIRE((static_cast<unsigned char>(ell[i + 1]) & 0xC0u) == 0x80u); i += 2; }
        else if ((c & 0xF0u) == 0xE0u) { REQUIRE(i + 2 < ell.size()); REQUIRE((static_cast<unsigned char>(ell[i + 1]) & 0xC0u) == 0x80u); REQUIRE((static_cast<unsigned char>(ell[i + 2]) & 0xC0u) == 0x80u); i += 3; }
        else { FAIL("Invalid UTF-8 lead byte in ellipsize_text output"); }
    }
    REQUIRE(lc::core::ellipsize_text(utf8_src, 60) == utf8_src);
}
