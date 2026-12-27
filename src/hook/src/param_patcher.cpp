#include "param_patcher.hpp"
#include "logger.hpp"
#include "safe_memory.hpp"

#include "lc/core/affix.hpp"
#include "lc/core/fmg_patcher.hpp"
#include "lc/core/localization.hpp"
#include "lc/core/nemesis.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace lc::hook {

namespace {

// Verified offsets from refs/TGA-DS3/resources/include/tga/param_containers.h & dl_types.h
constexpr uintptr_t kRegManListBegin = 0x10;
constexpr uintptr_t kRegManListEnd = 0x18;
constexpr uintptr_t kParamResCapName = 0x10;     // DLWString
constexpr uintptr_t kParamResCapHeader = 0x68;   // ParamHeader*
constexpr uintptr_t kParamHeaderTable = 0x68;    // ParamTable*
constexpr uintptr_t kParamTableNumRows = 0x0A;   // uint16_t
constexpr uintptr_t kParamTableRows = 0x40;      // ParamRowInfo[] (stride 0x18)
constexpr uintptr_t kRowInfoStride = 0x18;

// Verified Paramdex DS3 offsets
constexpr uintptr_t kAccRefId0 = 0x000;
constexpr uintptr_t kAccWeight = 0x008;

constexpr uintptr_t kWepWeight = 0x00C;
constexpr uintptr_t kWepCorrectMagic = 0x028;
constexpr uintptr_t kWepCorrectFaith = 0x02C;
constexpr uintptr_t kWepPhysGuard = 0x030;
constexpr uintptr_t kWepMagGuard = 0x034;
constexpr uintptr_t kWepFireGuard = 0x038;
constexpr uintptr_t kWepThunGuard = 0x03C;
constexpr uintptr_t kWepOriginEquip5 = 0x070;
constexpr uintptr_t kWepOriginEquip6 = 0x074;
constexpr uintptr_t kWepAtkPhys = 0x0C4;
constexpr uintptr_t kWepAtkMagic = 0x0C6;
constexpr uintptr_t kWepAtkFire = 0x0C8;
constexpr uintptr_t kWepAtkThunder = 0x0CA;
constexpr uintptr_t kWepAtkStamina = 0x0CC;
constexpr uintptr_t kWepSaDamage = 0x0CE;
constexpr uintptr_t kWepStaminaGuardDef = 0x0D4;
constexpr uintptr_t kWepReinforceTypeId = 0x0D6;
constexpr uintptr_t kWepThrowAtk = 0x0DC;
constexpr uintptr_t kWepCategory = 0x0E2;
constexpr uintptr_t kWepMotionCategory = 0x0E3;
constexpr uintptr_t kWepGuardMotionCategory = 0x0E4;
constexpr uintptr_t kWepGuardCutCancel = 0x0F7;
constexpr uintptr_t kWepFlags101 = 0x101;        // bit 7 (0x80): enableMagic
constexpr uintptr_t kWepFlags102 = 0x102;        // bit 0 (0x01): enablePyromancy, bit 1 (0x02): enableMiracle
constexpr uintptr_t kWepDarkGuard = 0x184;
constexpr uintptr_t kWepAtkDark = 0x188;
constexpr uintptr_t kWepStaminaConsumeRate = 0x1F0;

// EQUIP_PARAM_PROTECTOR_ST (verified via Paramdex XML offset calculation)
constexpr uintptr_t kProtWeight = 0x020;         // f32
constexpr uintptr_t kProtResistPoison = 0x0C0;   // s16
constexpr uintptr_t kProtResistToxic = 0x0C2;    // s16
constexpr uintptr_t kProtResistBlood = 0x0C4;    // s16
constexpr uintptr_t kProtCategory = 0x0D2;       // u8 (0=Head, 1=Body, 2=Arms, 3=Legs)
constexpr uintptr_t kProtPhysCut = 0x0E0;        // f32
constexpr uintptr_t kProtSlashCut = 0x0E4;       // f32
constexpr uintptr_t kProtStrikeCut = 0x0E8;      // f32
constexpr uintptr_t kProtThrustCut = 0x0EC;      // f32
constexpr uintptr_t kProtMagicCut = 0x0F0;       // f32
constexpr uintptr_t kProtFireCut = 0x0F4;        // f32
constexpr uintptr_t kProtThunderCut = 0x0F8;     // f32
constexpr uintptr_t kProtPoise = 0x110;          // f32
constexpr uintptr_t kProtDarkCut = 0x118;        // f32
constexpr uintptr_t kProtResistFrost = 0x12C;    // s16

constexpr uintptr_t kMagicEzBehaviorType = 0x022;

// SP_EFFECT_PARAM_ST (verified via Paramdex XML offset calculation)
constexpr uintptr_t kSpIconId = 0x000;
constexpr uintptr_t kSpConditionHp = 0x004;
constexpr uintptr_t kSpEffectEndurance = 0x008;
constexpr uintptr_t kSpMotionInterval = 0x00C;
constexpr uintptr_t kSpMaxHpRate = 0x010;
constexpr uintptr_t kSpMaxMpRate = 0x014;
constexpr uintptr_t kSpMaxStaminaCutRate = 0x018;
constexpr uintptr_t kSpSlashCut = 0x01C;
constexpr uintptr_t kSpBlowCut = 0x020;
constexpr uintptr_t kSpThrustCut = 0x024;
constexpr uintptr_t kSpNeutralCut = 0x028;
constexpr uintptr_t kSpMagicCut = 0x02C;
constexpr uintptr_t kSpFireCut = 0x030;
constexpr uintptr_t kSpThunderCut = 0x034;
constexpr uintptr_t kSpMagicAtkRate0 = 0x03C;
constexpr uintptr_t kSpFireAtkRate0 = 0x040;
constexpr uintptr_t kSpThunderAtkRate0 = 0x044;
constexpr uintptr_t kSpPhysAtkRate = 0x048;
constexpr uintptr_t kSpMagicAtkRate = 0x04C;
constexpr uintptr_t kSpFireAtkRate = 0x050;
constexpr uintptr_t kSpThunderAtkRate = 0x054;
constexpr uintptr_t kSpVitalSpotChangeRate = 0x08C;
constexpr uintptr_t kSpChangeHpRate = 0x09C;
constexpr uintptr_t kSpChangeHpPoint = 0x0A0;
constexpr uintptr_t kSpChangeMpRate = 0x0A4;
constexpr uintptr_t kSpChangeMpPoint = 0x0A8;
constexpr uintptr_t kSpStaminaRecover = 0x0B8;
constexpr uintptr_t kSpMagicEffectTime = 0x0BC;
constexpr uintptr_t kSpStaminaAtkRate = 0x0C8;
constexpr uintptr_t kSpRegistPoison = 0x0CC;
constexpr uintptr_t kSpRegistToxic = 0x0D0;
constexpr uintptr_t kSpRegistBlood = 0x0D4;
constexpr uintptr_t kSpRegistCurse = 0x0D8;
constexpr uintptr_t kSpEquipWeightRate = 0x0E4;
constexpr uintptr_t kSpHaveSoulRate = 0x0F4;
constexpr uintptr_t kSpRegistPoisonRate = 0x108;
constexpr uintptr_t kSpRegistToxicRate = 0x10C;
constexpr uintptr_t kSpRegistBloodRate = 0x110;
constexpr uintptr_t kSpRegistCurseRate = 0x114;
constexpr uintptr_t kSpHpRecoverRate = 0x120;
constexpr uintptr_t kSpGuardStaminaCutRate = 0x134;
constexpr uintptr_t kSpChangeSuperArmor = 0x13A;
constexpr uintptr_t kSpBowDistRate = 0x13C;
constexpr uintptr_t kSpDmgLvS = 0x149;
constexpr uintptr_t kSpStateInfo = 0x156;
constexpr uintptr_t kSpMoveType = 0x159;
constexpr uintptr_t kSpRegistFrost = 0x1AC;
constexpr uintptr_t kSpPoiseRate = 0x1B8;
constexpr uintptr_t kSpDarkCut = 0x1D4;
constexpr uintptr_t kSpDarkAtkRate = 0x1E4;
constexpr uintptr_t kSpPoisonAtkRate = 0x228;
constexpr uintptr_t kSpBleedAtkRate = 0x230;
constexpr uintptr_t kSpMagicSpAtkRate = 0x24C;
constexpr uintptr_t kSpFireSpAtkRate = 0x250;
constexpr uintptr_t kSpThunderSpAtkRate = 0x254;
constexpr uintptr_t kSpDarkSpAtkRate = 0x258;
constexpr uintptr_t kSpMagicDmgRate2 = 0x2AC;
constexpr uintptr_t kSpFireDmgRate2 = 0x2B0;
constexpr uintptr_t kSpThunderDmgRate2 = 0x2B4;
constexpr uintptr_t kSpDarkDmgRate2 = 0x2B8;
constexpr uintptr_t kSpRegistFrostRate = 0x2BC;
constexpr uintptr_t kSpFakeDexCastSpeed = 0x2C7;
constexpr uintptr_t kSpSwordArtMpRate = 0x2CC;
constexpr uintptr_t kSpMagicMpRate = 0x2D0;
constexpr uintptr_t kSpPyroMpRate = 0x2D4;
constexpr uintptr_t kSpMiracleMpRate = 0x2D8;
constexpr uintptr_t kSpSubMpRestoreRate = 0x2F0;
constexpr uintptr_t kSpStatVigor = 0x308;
constexpr uintptr_t kSpStatFaith = 0x30F;
constexpr uintptr_t kSpEffectRowSize = 0x320;

constexpr uintptr_t kNpcHitHeight = 0x010;
constexpr uintptr_t kNpcHp = 0x020;
constexpr uintptr_t kNpcGetSoul = 0x028;
constexpr uintptr_t kNpcSuperArmorDurability = 0x118;
constexpr uintptr_t kNpcTeamType = 0x12F;

// CACL_CORRECT_GRAPH_ST (verified via Paramdex XML)
constexpr uintptr_t kCalcStageMaxVal0 = 0x000;
constexpr uintptr_t kCalcStageMaxGrowVal0 = 0x014;

struct SavedField {
    uint8_t size = 0;
    uint8_t orig[4]{};
};

using BackupPool = std::unordered_map<uintptr_t, SavedField>;

std::mutex g_mutex;
BackupPool g_gear_backups;
BackupPool g_stat_curve_backups;
BackupPool g_enemy_scale_backups;
BackupPool g_enemy_adapt_backups;
BackupPool g_player_buff_backups;
BackupPool g_estus_backups;
std::unordered_map<int32_t, int32_t> g_npc_orig_hp;
bool g_gear_patched = false;
bool g_stat_curves_patched = false;
bool g_estus_patched = false;
bool g_enemy_scale_patched = false;
bool g_enemy_scale_nightmare = false;
bool g_enemy_adapt_patched = false;
bool g_enemy_adapt_nightmare = false;
bool g_logged_scaling_summary = false;
ParamPatchStats g_stats{};
uintptr_t g_acc_table = 0;
uintptr_t g_wep_table = 0;
uintptr_t g_prot_table = 0;
uintptr_t g_sp_table = 0;
uintptr_t g_npc_table = 0;
uintptr_t g_magic_table = 0;
uintptr_t g_calc_graph_table = 0;
std::unordered_map<uint64_t, uintptr_t> g_acc_rows;
std::unordered_map<uint64_t, uintptr_t> g_wep_rows;
std::unordered_map<uint64_t, uintptr_t> g_prot_rows;
bool g_bloodbite_uses_flat = false;
bool g_chillbite_uses_flat = false;

bool read_dlw_string(uintptr_t addr, std::wstring& out) {
    out.clear();
    uint64_t length = 0;
    uint64_t capacity = 0;
    if (!safe_read<uint64_t>(addr + 0x10, length) ||
        !safe_read<uint64_t>(addr + 0x18, capacity)) {
        return false;
    }
    if (length == 0 || length > 64) {
        return false;
    }
    uintptr_t chars_addr = addr;
    if (capacity > 7) {
        if (!safe_read<uintptr_t>(addr, chars_addr) || !is_valid_user_ptr(chars_addr)) {
            return false;
        }
    }
    wchar_t buf[65]{};
    if (!safe_read_bytes(chars_addr, buf, static_cast<size_t>(length) * sizeof(wchar_t))) {
        return false;
    }
    out.assign(buf, static_cast<size_t>(length));
    return true;
}

template <typename T>
void backup_and_write(BackupPool& pool, uintptr_t addr, T new_val) noexcept {
    if (pool.find(addr) == pool.end()) {
        T cur{};
        if (!safe_read<T>(addr, cur)) {
            return;
        }
        SavedField sf{};
        sf.size = static_cast<uint8_t>(sizeof(T));
        std::memcpy(sf.orig, &cur, sizeof(T));
        pool.emplace(addr, sf);
    }
    safe_write<T>(addr, new_val);
}

void restore_backup_pool(BackupPool& pool) noexcept {
    for (const auto& [addr, sf] : pool) {
        safe_write_bytes(addr, sf.orig, sf.size);
    }
    pool.clear();
}

void restore_gear_backups() noexcept {
    restore_backup_pool(g_gear_backups);
    g_gear_patched = false;
    g_stats.applied = false;
    g_stats.rings_patched = 0;
    g_stats.weapons_patched = 0;
    g_stats.armors_patched = 0;
}

void restore_enemy_scale_backups() noexcept {
    restore_backup_pool(g_enemy_scale_backups);
    g_npc_orig_hp.clear();
    g_enemy_scale_patched = false;
    g_stats.enemy_scaling_applied = false;
    g_stats.npcs_scaled = 0;
}

void restore_enemy_adapt_backups() noexcept {
    restore_backup_pool(g_enemy_adapt_backups);
    g_enemy_adapt_patched = false;
    g_stats.enemy_speffects_patched = 0;
}

bool resolve_param_tables(const ResolvedAddresses& addrs) {
    if (g_acc_table != 0 && g_wep_table != 0 && g_prot_table != 0 &&
        g_sp_table != 0 && g_npc_table != 0 && g_magic_table != 0 && g_calc_graph_table != 0) {
        return true;
    }
    if (addrs.cs_regulation_man == 0) {
        return false;
    }

    uintptr_t reg_man = 0;
    if (!safe_read<uintptr_t>(addrs.cs_regulation_man, reg_man) || !is_valid_user_ptr(reg_man)) {
        return false;
    }

    uintptr_t begin = 0;
    uintptr_t end = 0;
    if (!safe_read<uintptr_t>(reg_man + kRegManListBegin, begin) ||
        !safe_read<uintptr_t>(reg_man + kRegManListEnd, end) ||
        !is_valid_user_ptr(begin) || end <= begin) {
        return false;
    }

    const size_t count = std::min<size_t>((end - begin) / sizeof(uintptr_t), 256);
    for (size_t i = 0; i < count; ++i) {
        uintptr_t cap = 0;
        if (!safe_read<uintptr_t>(begin + i * sizeof(uintptr_t), cap) || !is_valid_user_ptr(cap)) {
            continue;
        }
        std::wstring nm;
        if (!read_dlw_string(cap + kParamResCapName, nm)) {
            continue;
        }
        uintptr_t header = 0;
        uintptr_t table = 0;
        if (!safe_read<uintptr_t>(cap + kParamResCapHeader, header) || !is_valid_user_ptr(header) ||
            !safe_read<uintptr_t>(header + kParamHeaderTable, table) || !is_valid_user_ptr(table)) {
            continue;
        }
        if (nm == L"EquipParamAccessory") g_acc_table = table;
        else if (nm == L"EquipParamWeapon") g_wep_table = table;
        else if (nm == L"EquipParamProtector") g_prot_table = table;
        else if (nm == L"SpEffectParam") g_sp_table = table;
        else if (nm == L"NpcParam") g_npc_table = table;
        else if (nm == L"Magic") g_magic_table = table;
        else if (nm == L"CalcCorrectGraph") g_calc_graph_table = table;
    }

    if (g_acc_table != 0 && g_acc_rows.empty()) {
        uint16_t num_rows = 0;
        if (safe_read<uint16_t>(g_acc_table + kParamTableNumRows, num_rows) && num_rows <= 4000) {
            for (uint16_t i = 0; i < num_rows; ++i) {
                uint64_t row_id = 0;
                uint64_t row_off = 0;
                const uintptr_t info = g_acc_table + kParamTableRows + static_cast<uintptr_t>(i) * kRowInfoStride;
                if (safe_read<uint64_t>(info, row_id) && safe_read<uint64_t>(info + 8, row_off) && row_off > 0) {
                    g_acc_rows.emplace(row_id, g_acc_table + static_cast<uintptr_t>(row_off));
                }
            }
        }
    }

    if (g_wep_table != 0 && g_wep_rows.empty()) {
        uint16_t num_rows = 0;
        if (safe_read<uint16_t>(g_wep_table + kParamTableNumRows, num_rows) && num_rows <= 8000) {
            for (uint16_t i = 0; i < num_rows; ++i) {
                uint64_t row_id = 0;
                uint64_t row_off = 0;
                const uintptr_t info = g_wep_table + kParamTableRows + static_cast<uintptr_t>(i) * kRowInfoStride;
                if (safe_read<uint64_t>(info, row_id) && safe_read<uint64_t>(info + 8, row_off) && row_off > 0) {
                    g_wep_rows.emplace(row_id, g_wep_table + static_cast<uintptr_t>(row_off));
                }
            }
        }
    }

    if (g_prot_table != 0 && g_prot_rows.empty()) {
        uint16_t num_rows = 0;
        if (safe_read<uint16_t>(g_prot_table + kParamTableNumRows, num_rows) && num_rows <= 8000) {
            for (uint16_t i = 0; i < num_rows; ++i) {
                uint64_t row_id = 0;
                uint64_t row_off = 0;
                const uintptr_t info = g_prot_table + kParamTableRows + static_cast<uintptr_t>(i) * kRowInfoStride;
                if (safe_read<uint64_t>(info, row_id) && safe_read<uint64_t>(info + 8, row_off) && row_off > 0) {
                    g_prot_rows.emplace(row_id, g_prot_table + static_cast<uintptr_t>(row_off));
                }
            }
        }
    }

    return g_acc_table != 0 && g_wep_table != 0 && g_sp_table != 0;
}

uintptr_t find_row(uintptr_t table, uint64_t target_id) noexcept {
    if (table == 0) {
        return 0;
    }
    uint16_t num_rows = 0;
    if (!safe_read<uint16_t>(table + kParamTableNumRows, num_rows) || num_rows == 0 || num_rows > 16000) {
        return 0;
    }
    int32_t lo = 0;
    int32_t hi = static_cast<int32_t>(num_rows) - 1;
    while (lo <= hi) {
        const int32_t mid = (lo + hi) / 2;
        const uintptr_t info = table + kParamTableRows + static_cast<uintptr_t>(mid) * kRowInfoStride;
        uint64_t row_id = 0;
        if (!safe_read<uint64_t>(info, row_id)) {
            return 0;
        }
        if (row_id == target_id) {
            uint64_t off = 0;
            if (safe_read<uint64_t>(info + 8, off) && off > 0) {
                return table + static_cast<uintptr_t>(off);
            }
            return 0;
        }
        if (row_id < target_id) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}

void patch_ring_speffect(uintptr_t sp_row, lc::core::RingPatchKind kind) noexcept {
    auto boost_rate = [&](uintptr_t off, float mult, float min_v, float max_v) {
        float cur = 1.0f;
        if (safe_read<float>(sp_row + off, cur) && cur > 0.0f && cur < 5.0f) {
            backup_and_write<float>(g_gear_backups, sp_row + off, std::clamp(cur * mult, min_v, max_v));
        }
    };
    auto improve_cut = [&](uintptr_t off, float factor) {
        float cur = 1.0f;
        if (safe_read<float>(sp_row + off, cur) && cur > 0.0f && cur <= 1.25f) {
            backup_and_write<float>(g_gear_backups, sp_row + off, std::clamp(cur * factor, 0.50f, 1.05f));
        }
    };
    auto halve_penalty_cut = [&](uintptr_t off) {
        float cur = 1.0f;
        if (safe_read<float>(sp_row + off, cur) && cur > 1.0f && cur <= 1.35f) {
            const float half = 1.0f + (cur - 1.0f) * 0.5f;
            backup_and_write<float>(g_gear_backups, sp_row + off, half);
        }
    };

    switch (kind) {
        case lc::core::RingPatchKind::Life:
            boost_rate(kSpMaxHpRate, 1.08f, 1.15f, 1.30f);
            backup_and_write<int32_t>(g_gear_backups, sp_row + kSpChangeHpPoint, -2);
            backup_and_write<float>(g_gear_backups, sp_row + kSpMotionInterval, 1.0f);
            break;
        case lc::core::RingPatchKind::Chloranthy: {
            int32_t cur = 0;
            if (safe_read<int32_t>(sp_row + kSpStaminaRecover, cur)) {
                backup_and_write<int32_t>(g_gear_backups, sp_row + kSpStaminaRecover, cur + 8);
            }
            break;
        }
        case lc::core::RingPatchKind::Havel:
            boost_rate(kSpEquipWeightRate, 1.08f, 1.22f, 1.40f);
            improve_cut(kSpSlashCut, 0.96f);
            improve_cut(kSpBlowCut, 0.96f);
            improve_cut(kSpThrustCut, 0.96f);
            improve_cut(kSpNeutralCut, 0.96f);
            break;
        case lc::core::RingPatchKind::Favor: {
            boost_rate(kSpMaxHpRate, 1.07f, 1.12f, 1.25f);
            boost_rate(kSpEquipWeightRate, 1.06f, 1.12f, 1.25f);
            float stam_rate = 1.0f;
            if (safe_read<float>(sp_row + kSpMaxStaminaCutRate, stam_rate) && stam_rate > 0.0f && stam_rate < 5.0f) {
                backup_and_write<float>(g_gear_backups, sp_row + kSpMaxStaminaCutRate, lc::core::tweak_favor_stamina_rate(stam_rate));
            }
            break;
        }
        case lc::core::RingPatchKind::SteelProtection:
            improve_cut(kSpSlashCut, 0.94f);
            improve_cut(kSpBlowCut, 0.94f);
            improve_cut(kSpThrustCut, 0.94f);
            improve_cut(kSpNeutralCut, 0.94f);
            break;
        case lc::core::RingPatchKind::RedTearstone:
            backup_and_write<float>(g_gear_backups, sp_row + kSpConditionHp, 30.0f);
            boost_rate(kSpPhysAtkRate, 1.12f, 1.28f, 1.50f);
            break;
        case lc::core::RingPatchKind::BlueTearstone:
            // Low-HP regen is applied solely via DirectorRuntime (<= 8 HP/s) to avoid double-dipping.
            backup_and_write<float>(g_gear_backups, sp_row + kSpConditionHp, 30.0f);
            improve_cut(kSpSlashCut, 0.82f);
            improve_cut(kSpBlowCut, 0.82f);
            improve_cut(kSpThrustCut, 0.82f);
            improve_cut(kSpNeutralCut, 0.82f);
            break;
        case lc::core::RingPatchKind::Wolf: {
            int16_t sa = 0;
            if (safe_read<int16_t>(sp_row + kSpChangeSuperArmor, sa)) {
                backup_and_write<int16_t>(g_gear_backups, sp_row + kSpChangeSuperArmor, static_cast<int16_t>(sa + 25));
            }
            break;
        }
        case lc::core::RingPatchKind::Leo:
            boost_rate(kSpPhysAtkRate, 1.12f, 1.0f, 1.45f);
            break;
        case lc::core::RingPatchKind::Hornet:
            boost_rate(kSpPhysAtkRate, 1.12f, 1.0f, 1.40f);
            boost_rate(kSpVitalSpotChangeRate, 1.12f, 1.12f, 1.65f);
            break;
        case lc::core::RingPatchKind::GoldSerpent:
            boost_rate(kSpHaveSoulRate, 1.12f, 1.12f, 1.75f);
            break;
        case lc::core::RingPatchKind::SilverSerpent:
            boost_rate(kSpHaveSoulRate, 1.15f, 1.25f, 1.85f);
            break;
        case lc::core::RingPatchKind::SunPrincess:
            // Preserve vanilla 2 HP/s regen to prevent regen double-dipping
            backup_and_write<float>(g_gear_backups, sp_row + kSpMotionInterval, 1.0f);
            break;
        case lc::core::RingPatchKind::MagicClutch:
            backup_and_write<float>(g_gear_backups, sp_row + kSpMagicAtkRate, 1.15f);
            halve_penalty_cut(kSpNeutralCut);
            halve_penalty_cut(kSpSlashCut);
            halve_penalty_cut(kSpBlowCut);
            halve_penalty_cut(kSpThrustCut);
            break;
        case lc::core::RingPatchKind::LightningClutch:
            backup_and_write<float>(g_gear_backups, sp_row + kSpThunderAtkRate, 1.15f);
            halve_penalty_cut(kSpNeutralCut);
            halve_penalty_cut(kSpSlashCut);
            halve_penalty_cut(kSpBlowCut);
            halve_penalty_cut(kSpThrustCut);
            break;
        case lc::core::RingPatchKind::FireClutch:
            backup_and_write<float>(g_gear_backups, sp_row + kSpFireAtkRate, 1.15f);
            halve_penalty_cut(kSpNeutralCut);
            halve_penalty_cut(kSpSlashCut);
            halve_penalty_cut(kSpBlowCut);
            halve_penalty_cut(kSpThrustCut);
            break;
        case lc::core::RingPatchKind::DarkClutch:
            backup_and_write<float>(g_gear_backups, sp_row + kSpDarkAtkRate, 1.15f);
            halve_penalty_cut(kSpNeutralCut);
            halve_penalty_cut(kSpSlashCut);
            halve_penalty_cut(kSpBlowCut);
            halve_penalty_cut(kSpThrustCut);
            break;
        case lc::core::RingPatchKind::Flynns:
            boost_rate(kSpPhysAtkRate, 1.12f, 1.0f, 1.40f);
            break;
        case lc::core::RingPatchKind::LloydsSword:
            boost_rate(kSpPhysAtkRate, 1.12f, 1.16f, 1.38f);
            break;
        case lc::core::RingPatchKind::LloydsShield:
            improve_cut(kSpSlashCut, 0.92f);
            improve_cut(kSpBlowCut, 0.92f);
            improve_cut(kSpThrustCut, 0.92f);
            improve_cut(kSpNeutralCut, 0.92f);
            improve_cut(kSpMagicCut, 0.92f);
            improve_cut(kSpFireCut, 0.92f);
            improve_cut(kSpThunderCut, 0.92f);
            improve_cut(kSpDarkCut, 0.92f);
            break;
    }
}

void patch_universal_ring_speffect(uintptr_t sp_row, int32_t ring_id, lc::core::UniversalRingCategory cat) noexcept {
    auto boost_rate = [&](uintptr_t off, float mult, float min_v, float max_v) {
        float cur = 1.0f;
        if (safe_read<float>(sp_row + off, cur) && cur > 0.0f && cur < 5.0f) {
            backup_and_write<float>(g_gear_backups, sp_row + off, std::clamp(cur * mult, min_v, max_v));
        }
    };
    auto improve_cut = [&](uintptr_t off, float factor) {
        float cur = 1.0f;
        if (safe_read<float>(sp_row + off, cur) && cur > 0.0f && cur <= 1.25f) {
            backup_and_write<float>(g_gear_backups, sp_row + off, std::clamp(cur * factor, 0.50f, 1.05f));
        }
    };
    auto halve_penalty_cut = [&](uintptr_t off) {
        float cur = 1.0f;
        if (safe_read<float>(sp_row + off, cur) && cur > 1.0f && cur <= 1.35f) {
            backup_and_write<float>(g_gear_backups, sp_row + off, 1.0f + (cur - 1.0f) * 0.5f);
        }
    };
    auto add_stamina_rec = [&](int32_t delta) {
        int32_t cur = 0;
        if (safe_read<int32_t>(sp_row + kSpStaminaRecover, cur)) {
            backup_and_write<int32_t>(g_gear_backups, sp_row + kSpStaminaRecover, cur + delta);
        }
    };
    const int32_t clean_id = ring_id & 0x0FFFFFFF;

    switch (cat) {
        case lc::core::UniversalRingCategory::StatRing:
            for (uintptr_t off = kSpStatVigor; off <= kSpStatFaith; ++off) {
                int8_t sv = 0;
                if (safe_read<int8_t>(sp_row + off, sv) && sv > 0 && sv < 15) {
                    backup_and_write<int8_t>(g_gear_backups, sp_row + off, static_cast<int8_t>(sv + 3));
                }
            }
            break;
        case lc::core::UniversalRingCategory::PrisonersChain:
            for (uintptr_t off = kSpStatVigor; off <= kSpStatFaith; ++off) {
                int8_t sv = 0;
                if (safe_read<int8_t>(sp_row + off, sv) && sv > 0 && sv < 15) {
                    backup_and_write<int8_t>(g_gear_backups, sp_row + off, static_cast<int8_t>(sv + 3));
                }
            }
            for (uintptr_t off : {kSpSlashCut, kSpBlowCut, kSpThrustCut, kSpNeutralCut,
                                  kSpMagicCut, kSpFireCut, kSpThunderCut, kSpDarkCut}) {
                halve_penalty_cut(off);
            }
            break;
        case lc::core::UniversalRingCategory::SpellBoost:
            if (clean_id >= 20280 && clean_id <= 20282) {
                uint8_t fd = 0;
                if (safe_read<uint8_t>(sp_row + kSpFakeDexCastSpeed, fd)) {
                    backup_and_write<uint8_t>(g_gear_backups, sp_row + kSpFakeDexCastSpeed, static_cast<uint8_t>(std::min<int32_t>(60, fd + 10)));
                }
                boost_rate(kSpMaxMpRate, 1.06f, 1.06f, 1.30f);
            } else if (clean_id == 20300) {
                for (uintptr_t off : {kSpMagicMpRate, kSpPyroMpRate, kSpMiracleMpRate}) {
                    improve_cut(off, 0.90f);
                }
                float hp_rate = 1.0f;
                if (safe_read<float>(sp_row + kSpMaxHpRate, hp_rate) && hp_rate > 0.5f && hp_rate < 1.0f) {
                    backup_and_write<float>(g_gear_backups, sp_row + kSpMaxHpRate, 1.0f - (1.0f - hp_rate) * 0.5f);
                }
            } else if (clean_id == 20310 || clean_id == 20320 || clean_id == 20330) {
                boost_rate(kSpMaxMpRate, 1.10f, 1.10f, 1.35f);
                backup_and_write<int32_t>(g_gear_backups, sp_row + kSpChangeMpPoint, -1);
                backup_and_write<float>(g_gear_backups, sp_row + kSpMotionInterval, 1.0f);
            } else if (clean_id >= 20270 && clean_id <= 20272) {
                boost_rate(kSpMagicEffectTime, 1.15f, 1.15f, 2.0f);
            } else {
                for (uintptr_t off : {kSpMagicSpAtkRate, kSpFireSpAtkRate, kSpThunderSpAtkRate, kSpDarkSpAtkRate,
                                      kSpMagicDmgRate2, kSpFireDmgRate2, kSpThunderDmgRate2, kSpDarkDmgRate2}) {
                    float cur = 1.0f;
                    if (safe_read<float>(sp_row + off, cur) && cur > 1.01f && cur < 2.0f) {
                        backup_and_write<float>(g_gear_backups, sp_row + off, std::min(1.60f, cur * 1.06f));
                    }
                }
            }
            break;
        case lc::core::UniversalRingCategory::Stoneplate:
            boost_rate(kSpMaxHpRate, 1.03f, 1.03f, 1.25f);
            for (uintptr_t off : {kSpMagicCut, kSpFireCut, kSpThunderCut, kSpDarkCut}) {
                improve_cut(off, 0.94f);
            }
            break;
        case lc::core::UniversalRingCategory::ResistBite:
            for (uintptr_t off : {kSpRegistPoisonRate, kSpRegistToxicRate, kSpRegistBloodRate,
                                  kSpRegistCurseRate, kSpRegistFrostRate}) {
                boost_rate(off, 1.35f, 1.35f, 3.0f);
            }
            backup_and_write<int32_t>(g_gear_backups, sp_row + kSpChangeHpPoint, -1);
            backup_and_write<float>(g_gear_backups, sp_row + kSpMotionInterval, 1.0f);
            break;
        case lc::core::UniversalRingCategory::Calamity:
            boost_rate(kSpHaveSoulRate, 1.50f, 1.50f, 2.50f);
            break;
        case lc::core::UniversalRingCategory::CombatUtility:
            if (clean_id == 20370) { // Hawk
                int16_t br = 0;
                if (safe_read<int16_t>(sp_row + kSpBowDistRate, br)) {
                    backup_and_write<int16_t>(g_gear_backups, sp_row + kSpBowDistRate, static_cast<int16_t>(std::min<int32_t>(100, br + 20)));
                }
                boost_rate(kSpPhysAtkRate, 1.10f, 1.10f, 1.35f);
            } else if (clean_id == 20480) { // Knight Slayer
                boost_rate(kSpStaminaAtkRate, 1.15f, 1.15f, 2.0f);
            } else if (clean_id >= 20590 && clean_id <= 20593) { // Evil Eye
                boost_rate(kSpMaxHpRate, 1.05f, 1.05f, 1.25f);
                boost_rate(kSpHpRecoverRate, 1.25f, 1.25f, 2.50f);
            } else if (clean_id == 20610) { // Farron
                improve_cut(kSpSwordArtMpRate, 0.85f);
                boost_rate(kSpMaxMpRate, 1.06f, 1.06f, 1.25f);
            } else if (clean_id == 20620) { // Aldrich Ruby
                boost_rate(kSpMaxHpRate, 1.05f, 1.05f, 1.25f);
                boost_rate(kSpHpRecoverRate, 1.25f, 1.25f, 2.50f);
            } else if (clean_id == 20630) { // Aldrich Sapphire
                boost_rate(kSpMaxMpRate, 1.08f, 1.08f, 1.30f);
                boost_rate(kSpSubMpRestoreRate, 1.25f, 1.25f, 2.50f);
            } else if (clean_id == 20700) { // Estus Ring
                boost_rate(kSpMaxHpRate, 1.05f, 1.05f, 1.25f);
                boost_rate(kSpHpRecoverRate, 1.10f, 1.10f, 1.80f);
            } else if (clean_id == 20710) { // Ashen Estus Ring
                boost_rate(kSpMaxMpRate, 1.08f, 1.08f, 1.30f);
                boost_rate(kSpSubMpRestoreRate, 1.10f, 1.10f, 1.80f);
            } else if (clean_id == 20720) { // Horsehoof
                boost_rate(kSpStaminaAtkRate, 1.10f, 1.10f, 2.0f);
            } else if (clean_id == 20730) { // Carthus Bloodring
                for (uintptr_t off : {kSpSlashCut, kSpBlowCut, kSpThrustCut, kSpNeutralCut,
                                      kSpMagicCut, kSpFireCut, kSpThunderCut, kSpDarkCut}) {
                    halve_penalty_cut(off);
                }
                add_stamina_rec(6);
            } else if (clean_id == 20750) { // Pontiff Right Eye
                boost_rate(kSpPhysAtkRate, 1.08f, 1.08f, 1.35f);
            } else if (clean_id == 20790) { // Pontiff Left Eye
                boost_rate(kSpMaxHpRate, 1.05f, 1.05f, 1.25f);
                boost_rate(kSpHpRecoverRate, 1.20f, 1.20f, 2.20f);
            } else if (clean_id == 20830) { // Dragonscale
                improve_cut(kSpSlashCut, 0.95f);
                improve_cut(kSpBlowCut, 0.95f);
                improve_cut(kSpThrustCut, 0.95f);
                improve_cut(kSpNeutralCut, 0.95f);
            } else if (clean_id >= 20140 && clean_id <= 20142) { // Wood Grain
                boost_rate(kSpMaxHpRate, 1.06f, 1.06f, 1.25f);
                add_stamina_rec(6);
            } else if (clean_id == 20210) { // Sacrifice
                boost_rate(kSpMaxHpRate, 1.05f, 1.05f, 1.25f);
                boost_rate(kSpHaveSoulRate, 1.10f, 1.10f, 1.85f);
            } else {
                boost_rate(kSpMaxHpRate, 1.05f, 1.05f, 1.25f);
                add_stamina_rec(5);
                boost_rate(kSpHaveSoulRate, 1.10f, 1.10f, 1.85f);
            }
            break;
        case lc::core::UniversalRingCategory::Signature:
        case lc::core::UniversalRingCategory::None:
            break;
    }
}

void apply_enemy_adapt_speffects(bool is_nightmare) noexcept {
    if (g_sp_table == 0) {
        return;
    }
    const float elem_cut = lc::core::enemy_elem_resist_cut_rate(is_nightmare);
    const float ranged_cut = is_nightmare ? 0.80f : 0.85f;
    size_t patched = 0;

    auto patch_single_elem = [&](int32_t sp_id, uintptr_t cut_off) {
        const uintptr_t row = find_row(g_sp_table, static_cast<uint64_t>(sp_id));
        if (row == 0) return;
        backup_and_write<float>(g_enemy_adapt_backups, row + kSpEffectEndurance, 60.0f);
        backup_and_write<float>(g_enemy_adapt_backups, row + cut_off, elem_cut);
        ++patched;
    };
    patch_single_elem(lc::core::speffect::kEnemyAdaptedFire, kSpFireCut);
    patch_single_elem(lc::core::speffect::kEnemyAdaptedMagic, kSpMagicCut);
    patch_single_elem(lc::core::speffect::kEnemyAdaptedLightning, kSpThunderCut);
    patch_single_elem(lc::core::speffect::kEnemyAdaptedDark, kSpDarkCut);

    const uintptr_t ranged_row = find_row(g_sp_table, static_cast<uint64_t>(lc::core::speffect::kEnemyAdaptedAntiRanged));
    if (ranged_row != 0) {
        backup_and_write<float>(g_enemy_adapt_backups, ranged_row + kSpEffectEndurance, 60.0f);
        for (uintptr_t off : {kSpSlashCut, kSpBlowCut, kSpThrustCut, kSpNeutralCut,
                              kSpMagicCut, kSpFireCut, kSpThunderCut, kSpDarkCut}) {
            backup_and_write<float>(g_enemy_adapt_backups, ranged_row + off, ranged_cut);
        }
        ++patched;
    }

    // Check Bloodbite (112010000) & Chillbite (112100000) status-resist representation
    if (const uintptr_t bb = find_row(g_sp_table, 112010000ULL); bb != 0) {
        int32_t rb = 0; int16_t si = 0;
        safe_read<int32_t>(bb + kSpRegistBlood, rb);
        safe_read<int16_t>(bb + kSpStateInfo, si);
        g_bloodbite_uses_flat = (rb > 0 && si == 0);
    }
    if (const uintptr_t cb = find_row(g_sp_table, 112100000ULL); cb != 0) {
        int32_t rf = 0; int16_t si = 0;
        safe_read<int32_t>(cb + kSpRegistFrost, rf);
        safe_read<int16_t>(cb + kSpStateInfo, si);
        g_chillbite_uses_flat = (rf > 0 && si == 0);
    }
    const uintptr_t r5361 = find_row(g_sp_table, 5361ULL);
    uint8_t dmg_lv_s_5361 = 0;
    const bool has_5361_dmglv = (r5361 != 0 && safe_read<uint8_t>(r5361 + kSpDmgLvS, dmg_lv_s_5361));

    // Bloodsworn Mini-Boss Rank 1..5 dedicated SpEffects (5026..5030)
    auto patch_bloodsworn_ranks = [&](float phys_def_comp, float elem_def_comp) -> size_t {
        const float pcomp = std::clamp(phys_def_comp, 1.0f, 3.50f);
        const float ecomp = std::clamp(elem_def_comp, 1.0f, 2.50f);
        size_t count = 0;
        for (int32_t rank = 1; rank <= 5; ++rank) {
            const uintptr_t r_row = find_row(g_sp_table, static_cast<uint64_t>(lc::core::nemesis_rank_speffect_id(rank)));
            if (r_row == 0) continue;
            const float base_dmg = static_cast<float>(lc::core::nemesis_damage_multiplier(rank));
            const float abs_cut = lc::core::nemesis_absorption_cut_rate(rank);
            const int16_t poise = lc::core::nemesis_poise_bonus(rank);
            const float poise_cut = lc::core::nemesis_poise_cut_rate(rank);
            const float res_rate = lc::core::nemesis_status_resist_rate(rank);
            const int32_t res_flat = lc::core::nemesis_status_resist_bonus(rank);
            backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpEffectEndurance, 60.0f);
            backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpPhysAtkRate, base_dmg * pcomp);
            for (uintptr_t off : {kSpMagicAtkRate, kSpFireAtkRate, kSpThunderAtkRate, kSpDarkAtkRate}) {
                backup_and_write<float>(g_enemy_adapt_backups, r_row + off, base_dmg * ecomp);
            }
            for (uintptr_t off : {kSpSlashCut, kSpBlowCut, kSpThrustCut, kSpNeutralCut,
                                  kSpMagicCut, kSpFireCut, kSpThunderCut, kSpDarkCut}) {
                backup_and_write<float>(g_enemy_adapt_backups, r_row + off, abs_cut);
            }
            backup_and_write<int16_t>(g_enemy_adapt_backups, r_row + kSpChangeSuperArmor, poise);
            backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpPoiseRate, poise_cut);
            backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpRegistBloodRate, res_rate);
            backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpRegistFrostRate, res_rate);
            if (g_bloodbite_uses_flat) {
                backup_and_write<int32_t>(g_enemy_adapt_backups, r_row + kSpRegistBlood, res_flat);
            }
            if (g_chillbite_uses_flat) {
                backup_and_write<int32_t>(g_enemy_adapt_backups, r_row + kSpRegistFrost, res_flat);
            }
            if (rank >= 2 && has_5361_dmglv) {
                backup_and_write<uint8_t>(g_enemy_adapt_backups, r_row + kSpDmgLvS, dmg_lv_s_5361);
            }
            ++count;
        }
        return count;
    };
    patched += patch_bloodsworn_ranks(1.0f, 1.0f);

    // Affix SpEffects (Ironclad 5031, Siphoning debuff 236)
    const uintptr_t iron_row = find_row(g_sp_table, static_cast<uint64_t>(lc::core::affix_speffect::kIronclad));
    if (iron_row != 0) {
        backup_and_write<float>(g_enemy_adapt_backups, iron_row + kSpEffectEndurance, 60.0f);
        for (uintptr_t off : {kSpSlashCut, kSpBlowCut, kSpThrustCut, kSpNeutralCut}) {
            backup_and_write<float>(g_enemy_adapt_backups, iron_row + off, 0.75f); // +25% phys absorption
        }
        backup_and_write<int16_t>(g_enemy_adapt_backups, iron_row + kSpChangeSuperArmor, static_cast<int16_t>(45));
        ++patched;
    }
    const uintptr_t siphon_debuff = find_row(g_sp_table, static_cast<uint64_t>(lc::core::affix_speffect::kSiphoningDebuff));
    if (siphon_debuff != 0) {
        backup_and_write<float>(g_enemy_adapt_backups, siphon_debuff + kSpEffectEndurance, 4.0f);
        backup_and_write<int32_t>(g_enemy_adapt_backups, siphon_debuff + kSpStaminaRecover, -12);
        ++patched;
    }

    // Clone vanilla Bleed 2 (6401) -> 5032 and Frostbite 2 (6701) -> 5033 for native status buildup
    auto clone_status_row = [&](int32_t donor_id, int32_t target_id, uintptr_t regist_off, int32_t& out_donor_val) -> bool {
        out_donor_val = 0;
        const uintptr_t donor = find_row(g_sp_table, static_cast<uint64_t>(donor_id));
        const uintptr_t target = find_row(g_sp_table, static_cast<uint64_t>(target_id));
        if (donor == 0 || target == 0) {
            return false;
        }
        for (uintptr_t off = 0; off < kSpEffectRowSize; off += sizeof(uint32_t)) {
            uint32_t word = 0;
            if (safe_read<uint32_t>(donor + off, word)) {
                backup_and_write<uint32_t>(g_enemy_adapt_backups, target + off, word);
            }
        }
        int32_t donor_val = 0;
        safe_read<int32_t>(donor + regist_off, donor_val);
        out_donor_val = donor_val;
        const int32_t abs_val = std::abs(donor_val);
        if (abs_val < 35 || abs_val > 65) {
            const int32_t sign = (donor_val > 0) ? 1 : -1;
            backup_and_write<int32_t>(g_enemy_adapt_backups, target + regist_off, sign * 48);
        }
        backup_and_write<int32_t>(g_enemy_adapt_backups, target + kSpIconId, static_cast<int32_t>(-1));
        return true;
    };
    int32_t donor_blood_val = 0;
    int32_t donor_frost_val = 0;
    const bool bloodletter_cloned = clone_status_row(6401, lc::core::affix_speffect::kBloodletterHit, kSpRegistBlood, donor_blood_val);
    const bool frostbound_cloned = clone_status_row(6701, lc::core::affix_speffect::kFrostboundHit, kSpRegistFrost, donor_frost_val);
    if (bloodletter_cloned) ++patched;
    if (frostbound_cloned) ++patched;

    // Clone vanilla Poise Damage Level Change (5360) -> 5034 for Bloodsworn anti-stunlock Poise Surge
    bool poise_surge_cloned = false;
    {
        const uintptr_t donor = find_row(g_sp_table, 5360ULL);
        const uintptr_t target = find_row(g_sp_table, static_cast<uint64_t>(lc::core::nemesis_speffect::kPoiseSurge));
        if (donor != 0 && target != 0) {
            for (uintptr_t off = 0; off < kSpEffectRowSize; off += sizeof(uint32_t)) {
                uint32_t word = 0;
                if (safe_read<uint32_t>(donor + off, word)) {
                    backup_and_write<uint32_t>(g_enemy_adapt_backups, target + off, word);
                }
            }
            backup_and_write<int32_t>(g_enemy_adapt_backups, target + kSpIconId, static_cast<int32_t>(-1));
            backup_and_write<float>(g_enemy_adapt_backups, target + kSpEffectEndurance, 3.5f);
            backup_and_write<uint8_t>(g_enemy_adapt_backups, target + kSpMoveType, static_cast<uint8_t>(0));
            backup_and_write<int16_t>(g_enemy_adapt_backups, target + kSpChangeSuperArmor, static_cast<int16_t>(120));
            backup_and_write<float>(g_enemy_adapt_backups, target + kSpPoiseRate, 0.15f);
            for (uintptr_t off : {kSpSlashCut, kSpBlowCut, kSpThrustCut, kSpNeutralCut}) {
                backup_and_write<float>(g_enemy_adapt_backups, target + off, 0.78f);
            }
            poise_surge_cloned = true;
            ++patched;
        }
    }

    g_enemy_adapt_patched = (patched > 0);
    g_enemy_adapt_nightmare = is_nightmare;
    g_stats.enemy_speffects_patched = patched;
    JsonlLogger::instance().log("INFO", "Core", "enemy_adapt_speffects_patched", {
        {"patched", patched},
        {"nightmare", is_nightmare},
        {"elem_cut_rate", elem_cut},
        {"ranged_cut_rate", ranged_cut},
        {"bloodletter_cloned", bloodletter_cloned},
        {"frostbound_cloned", frostbound_cloned},
        {"poise_surge_cloned", poise_surge_cloned},
        {"donor_blood_val", donor_blood_val},
        {"donor_frost_val", donor_frost_val}
    });
}

void apply_estus_percentage_patch() noexcept {
    if (g_sp_table == 0 || g_estus_patched) {
        return;
    }
    // Verify DS3 heal sign convention from vanilla full-heal rows:
    //   3330 = Human Nature Recovery (changeHpRate 0x09C)
    //   3340 = Hidden Blessing (changeMpRate 0x0A4)
    float ref_hp_rate = -100.0f;
    if (const uintptr_t row_3330 = find_row(g_sp_table, 3330ULL); row_3330 != 0) {
        float val = 0.0f;
        if (safe_read<float>(row_3330 + kSpChangeHpRate, val) && std::isfinite(val) && std::abs(val) > 0.01f) {
            ref_hp_rate = val;
        }
    }
    float ref_mp_rate = -100.0f;
    if (const uintptr_t row_3340 = find_row(g_sp_table, 3340ULL); row_3340 != 0) {
        float val = 0.0f;
        if (safe_read<float>(row_3340 + kSpChangeMpRate, val) && std::isfinite(val) && std::abs(val) > 0.01f) {
            ref_mp_rate = val;
        }
    }
    if (ref_hp_rate >= 0.0f || ref_mp_rate >= 0.0f) {
        JsonlLogger::instance().log("WARN", "Core", "estus_percentage_skipped_unexpected_sign", {
            {"ref_hp_rate", ref_hp_rate},
            {"ref_mp_rate", ref_mp_rate}
        });
        g_estus_patched = true;
        return;
    }

    size_t rows_patched = 0;
    float estus_0 = 0.0f;
    float estus_10 = 0.0f;
    float ashen_0 = 0.0f;
    float ashen_10 = 0.0f;
    // Estus Flask +0..+10 = SpEffectParam rows 2000..2010 (35%..75% Max HP)
    for (int32_t i = 0; i <= 10; ++i) {
        const uintptr_t row = find_row(g_sp_table, static_cast<uint64_t>(2000 + i));
        if (row == 0) continue;
        const float rate = lc::core::compute_estus_change_rate(i, false, ref_hp_rate);
        backup_and_write<int32_t>(g_estus_backups, row + kSpChangeHpPoint, 0);
        backup_and_write<float>(g_estus_backups, row + kSpChangeHpRate, rate);
        if (i == 0) estus_0 = rate;
        if (i == 10) estus_10 = rate;
        ++rows_patched;
    }
    // Ashen Estus Flask +0..+10 = SpEffectParam rows 2020..2030 (40%..80% Max FP)
    for (int32_t i = 0; i <= 10; ++i) {
        const uintptr_t row = find_row(g_sp_table, static_cast<uint64_t>(2020 + i));
        if (row == 0) continue;
        const float rate = lc::core::compute_estus_change_rate(i, true, ref_mp_rate);
        backup_and_write<int32_t>(g_estus_backups, row + kSpChangeMpPoint, 0);
        backup_and_write<float>(g_estus_backups, row + kSpChangeMpRate, rate);
        if (i == 0) ashen_0 = rate;
        if (i == 10) ashen_10 = rate;
        ++rows_patched;
    }

    g_estus_patched = true;
    g_stats.estus_rows_patched = rows_patched;
    JsonlLogger::instance().log("INFO", "Core", "estus_percentage_patched", {
        {"estus_rows_patched", rows_patched},
        {"ref_hp_rate", ref_hp_rate},
        {"ref_mp_rate", ref_mp_rate},
        {"estus_0_rate", estus_0},
        {"estus_10_rate", estus_10},
        {"ashen_0_rate", ashen_0},
        {"ashen_10_rate", ashen_10}
    });
}

void apply_enemy_difficulty_scaling(bool is_nightmare) noexcept {
    size_t npcs_scaled = 0;
    uint64_t sample_npc_id = 0;
    int32_t sample_hp_before = 0;
    int32_t sample_hp_after = 0;

    if (g_npc_table != 0) {
        uint16_t num_rows = 0;
        if (safe_read<uint16_t>(g_npc_table + kParamTableNumRows, num_rows) && num_rows <= 16000) {
            for (uint16_t i = 0; i < num_rows; ++i) {
                const uintptr_t info = g_npc_table + kParamTableRows + static_cast<uintptr_t>(i) * kRowInfoStride;
                uint64_t row_id = 0;
                uint64_t row_off = 0;
                if (!safe_read<uint64_t>(info, row_id) || !safe_read<uint64_t>(info + 8, row_off) || row_off == 0) {
                    continue;
                }
                const uintptr_t row_ptr = g_npc_table + static_cast<uintptr_t>(row_off);
                uint8_t team_type = 0;
                if (!safe_read<uint8_t>(row_ptr + kNpcTeamType, team_type) ||
                    !lc::core::can_scale_npc_team_type(team_type)) {
                    continue;
                }
                int32_t hp = 0;
                if (!safe_read<int32_t>(row_ptr + kNpcHp, hp) || hp <= 1 || hp > 100000) {
                    continue;
                }
                g_npc_orig_hp.emplace(static_cast<int32_t>(row_id), hp);
                const bool is_boss = (team_type == 7) || lc::core::is_named_boss("", static_cast<int32_t>(row_id));
                const float mult = lc::core::enemy_hp_scale_multiplier(is_boss, is_nightmare);
                const int32_t scaled_hp = std::max(hp + 1, static_cast<int32_t>(std::lround(static_cast<double>(hp) * mult)));
                backup_and_write<int32_t>(g_enemy_scale_backups, row_ptr + kNpcHp, scaled_hp);

                // Bake 0% Heat poise floor (1.30x) into hostile NpcParam::superArmorDurability
                int16_t sa = 0;
                if (safe_read<int16_t>(row_ptr + kNpcSuperArmorDurability, sa) && sa > 0) {
                    const int16_t scaled_sa = static_cast<int16_t>(
                        std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(sa) * 1.30)), static_cast<int32_t>(sa), 9999));
                    backup_and_write<int16_t>(g_enemy_scale_backups, row_ptr + kNpcSuperArmorDurability, scaled_sa);
                }

                if (sample_npc_id == 0 && hp >= 100) {
                    sample_npc_id = row_id;
                    sample_hp_before = hp;
                    safe_read<int32_t>(row_ptr + kNpcHp, sample_hp_after);
                }
                ++npcs_scaled;
            }
        }
    }

    const float mob_dmg = lc::core::enemy_damage_scale_multiplier(is_nightmare, false);
    const float boss_dmg = lc::core::enemy_damage_scale_multiplier(is_nightmare, true);
    auto patch_dmg_row = [&](int32_t sp_id, float mult) {
        const uintptr_t dmg_row = find_row(g_sp_table, static_cast<uint64_t>(sp_id));
        if (dmg_row == 0) return;
        backup_and_write<float>(g_enemy_scale_backups, dmg_row + kSpEffectEndurance, 60.0f);
        for (uintptr_t off : {kSpPhysAtkRate, kSpMagicAtkRate, kSpFireAtkRate, kSpThunderAtkRate, kSpDarkAtkRate}) {
            backup_and_write<float>(g_enemy_scale_backups, dmg_row + off, mult);
        }
    };
    patch_dmg_row(lc::core::speffect::kEnemyDifficultyDamage, mob_dmg);
    patch_dmg_row(lc::core::speffect::kBossDifficultyDamage, boss_dmg);

    g_enemy_scale_patched = (npcs_scaled > 0 || !g_enemy_scale_backups.empty());
    g_enemy_scale_nightmare = is_nightmare;
    g_stats.enemy_scaling_applied = g_enemy_scale_patched;
    g_stats.npcs_scaled = npcs_scaled;
    g_stats.last_nightmare = is_nightmare;
    g_stats.director_speffects_ok = (find_row(g_sp_table, lc::core::speffect::kEnemyDifficultyDamage) != 0 &&
                                     find_row(g_sp_table, lc::core::speffect::kBossDifficultyDamage) != 0);
    JsonlLogger::instance().log("INFO", "Core", "enemy_difficulty_scaling_applied", {
        {"npcs_scaled", npcs_scaled},
        {"nightmare", is_nightmare},
        {"mob_dmg_mult", mob_dmg},
        {"boss_dmg_mult", boss_dmg},
        {"director_speffects_ok", g_stats.director_speffects_ok},
        {"sample_npc_id", sample_npc_id},
        {"sample_hp_before", sample_hp_before},
        {"sample_hp_after", sample_hp_after}
    });
}

void apply_calc_correct_graph_overhaul() noexcept {
    if (g_calc_graph_table == 0) {
        return;
    }
    auto patch_curve = [&](uint64_t row_id, lc::core::CalcGraphKind kind) -> bool {
        const uintptr_t row = find_row(g_calc_graph_table, row_id);
        if (row == 0) return false;
        lc::core::CalcCorrectCurve orig{};
        for (int i = 0; i < 5; ++i) {
            if (!safe_read<float>(row + kCalcStageMaxVal0 + static_cast<uintptr_t>(i) * 4, orig.stage_max_val[i]) ||
                !safe_read<float>(row + kCalcStageMaxGrowVal0 + static_cast<uintptr_t>(i) * 4, orig.stage_max_grow[i])) {
                return false;
            }
        }
        // Validate curve signature before patching (never corrupt an unexpected row)
        if (kind == lc::core::CalcGraphKind::EndStamina) {
            if (orig.stage_max_val[0] > 1.5f || orig.stage_max_val[4] < 98.0f ||
                orig.stage_max_grow[0] < 60.0f || orig.stage_max_grow[0] > 120.0f ||
                orig.stage_max_grow[4] < 140.0f || orig.stage_max_grow[4] > 220.0f) {
                return false;
            }
        } else if (kind == lc::core::CalcGraphKind::WeaponSpellScaling) {
            if (orig.stage_max_grow[4] < 80.0f || orig.stage_max_grow[4] > 150.0f) {
                return false;
            }
        }
        const auto boosted = lc::core::boost_calc_correct_curve(orig, kind);
        for (int i = 0; i < 5; ++i) {
            if (boosted.stage_max_val[i] != orig.stage_max_val[i]) {
                backup_and_write<float>(g_stat_curve_backups, row + kCalcStageMaxVal0 + static_cast<uintptr_t>(i) * 4, boosted.stage_max_val[i]);
            }
            if (boosted.stage_max_grow[i] != orig.stage_max_grow[i]) {
                backup_and_write<float>(g_stat_curve_backups, row + kCalcStageMaxGrowVal0 + static_cast<uintptr_t>(i) * 4, boosted.stage_max_grow[i]);
            }
        }
        return true;
    };

    size_t count = 0;
    if (patch_curve(100, lc::core::CalcGraphKind::VigHp)) ++count;
    if (patch_curve(101, lc::core::CalcGraphKind::AttFp)) ++count;
    for (uint64_t wid = 0; wid <= 16; ++wid) {
        if (wid == 3 || wid == 7) continue; // skip Poison / Bleed aux graphs
        if (patch_curve(wid, lc::core::CalcGraphKind::WeaponSpellScaling)) {
            ++count;
        }
    }

    g_stat_curves_patched = (count > 0);
    g_stats.calc_graphs_patched = count;
    JsonlLogger::instance().log("INFO", "Core", "calc_correct_graph_patched", {
        {"rows_patched", count},
        {"backup_fields", g_stat_curve_backups.size()}
    });
}

void restore_calc_correct_graphs() noexcept {
    restore_backup_pool(g_stat_curve_backups);
    g_stat_curves_patched = false;
    g_stats.calc_graphs_patched = 0;
}

} // namespace

ParamPatcher& ParamPatcher::instance() noexcept {
    static ParamPatcher s;
    return s;
}

bool ParamPatcher::apply_or_restore(
    const ResolvedAddresses& addrs,
    bool enable_gear_rework,
    bool enable_enemy_scaling,
    bool is_nightmare,
    bool enable_stat_scaling_overhaul,
    bool enable_player_buffs) {
    std::lock_guard<std::mutex> lock(g_mutex);

    const bool tables_ready = resolve_param_tables(addrs);

    if (!enable_player_buffs && !g_player_buff_backups.empty()) {
        restore_backup_pool(g_player_buff_backups);
        JsonlLogger::instance().log("INFO", "Core", "player_buff_speffects_restored");
    }

    if (tables_ready) {
        if (!g_enemy_adapt_patched || g_enemy_adapt_nightmare != is_nightmare) {
            if (g_enemy_adapt_patched) {
                restore_enemy_adapt_backups();
            }
            apply_enemy_adapt_speffects(is_nightmare);
        }
        if ((enable_gear_rework || enable_stat_scaling_overhaul) && !g_estus_patched) {
            apply_estus_percentage_patch();
        }
    }

    if (!enable_stat_scaling_overhaul) {
        if (g_stat_curves_patched) {
            restore_calc_correct_graphs();
            JsonlLogger::instance().log("INFO", "Core", "calc_correct_graph_restored");
        }
    } else if (tables_ready && !g_stat_curves_patched) {
        apply_calc_correct_graph_overhaul();
    }

    if (!enable_enemy_scaling) {
        if (g_enemy_scale_patched) {
            restore_enemy_scale_backups();
            g_stats.director_speffects_ok = false;
            JsonlLogger::instance().log("INFO", "Core", "enemy_difficulty_scaling_restored");
        }
    } else if (tables_ready && (!g_enemy_scale_patched || g_enemy_scale_nightmare != is_nightmare)) {
        if (g_enemy_scale_patched) {
            restore_enemy_scale_backups();
        }
        apply_enemy_difficulty_scaling(is_nightmare);
    }

    if (tables_ready && !g_logged_scaling_summary && g_enemy_scale_patched) {
        g_logged_scaling_summary = true;
        JsonlLogger::instance().log("INFO", "Core", "scaling_verified", {
            {"npcs_scaled", g_stats.npcs_scaled},
            {"calc_graphs_patched", g_stats.calc_graphs_patched},
            {"director_speffects_ok", g_stats.director_speffects_ok},
            {"nightmare", is_nightmare}
        });
    }

    if (!enable_gear_rework && !enable_stat_scaling_overhaul && g_estus_patched) {
        restore_backup_pool(g_estus_backups);
        g_estus_patched = false;
        g_stats.estus_rows_patched = 0;
        JsonlLogger::instance().log("INFO", "Core", "estus_percentage_restored");
    }

    if (!enable_gear_rework) {
        if (g_gear_patched) {
            restore_gear_backups();
            JsonlLogger::instance().log("INFO", "Core", "param_patch_restored");
        }
        return tables_ready;
    }

    if (g_gear_patched) {
        return true;
    }
    if (!tables_ready) {
        return false;
    }

    // 1. ALL Equippable Rings (20 signature families + universal category rework across 20000..29999)
    size_t rings_patched = 0;
    for (const auto& [row_id, acc_row] : g_acc_rows) {
        const int32_t rid = static_cast<int32_t>(row_id);
        if (!lc::core::is_equippable_ring_id(rid)) {
            continue;
        }
        int32_t sp_id = 0;
        if (!safe_read<int32_t>(acc_row + kAccRefId0, sp_id) || sp_id <= 0) {
            continue;
        }
        const uintptr_t sp_row = find_row(g_sp_table, static_cast<uint64_t>(sp_id));
        if (sp_row == 0) {
            continue;
        }
        if (const auto* sig = lc::core::lookup_reworked_ring(rid); sig != nullptr) {
            patch_ring_speffect(sp_row, sig->kind);
        } else {
            const auto ucat = lc::core::classify_universal_ring(rid);
            if (ucat != lc::core::UniversalRingCategory::None && ucat != lc::core::UniversalRingCategory::Signature) {
                patch_universal_ring_speffect(sp_row, rid, ucat);
            } else {
                continue;
            }
        }
        ++rings_patched;
    }

    // 2. ALL Equippable Weapons, Ranged & Shields
    size_t weapons_patched = 0;
    size_t shields_patched = 0;
    size_t ranged_patched = 0;
    auto boost_weapon_ar = [&](uintptr_t row_ptr, float mult) {
        for (uintptr_t off : {kWepAtkPhys, kWepAtkMagic, kWepAtkFire, kWepAtkThunder, kWepAtkDark}) {
            int16_t atk = 0;
            if (safe_read<int16_t>(row_ptr + off, atk) && atk > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + off, lc::core::tweak_weapon_base_ar(atk, mult));
            }
        }
    };
    auto patch_shield_guards = [&](uintptr_t row_ptr, lc::core::WeaponClassTweak tier) {
        int16_t stab = 0;
        if (safe_read<int16_t>(row_ptr + kWepStaminaGuardDef, stab) && stab > 0) {
            backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepStaminaGuardDef, lc::core::tweak_shield_stability(stab, tier));
        }
        float phys_g = 0.0f;
        if (safe_read<float>(row_ptr + kWepPhysGuard, phys_g) && phys_g >= 0.0f && phys_g <= 100.0f) {
            backup_and_write<float>(g_gear_backups, row_ptr + kWepPhysGuard, lc::core::tweak_shield_phys_guard(phys_g, tier));
        }
        for (uintptr_t off : {kWepMagGuard, kWepFireGuard, kWepThunGuard, kWepDarkGuard}) {
            float eg = 0.0f;
            if (safe_read<float>(row_ptr + off, eg) && eg >= 0.0f && eg <= 100.0f) {
                backup_and_write<float>(g_gear_backups, row_ptr + off, lc::core::tweak_shield_elem_guard(eg, tier));
            }
        }
    };
    for (const auto& [row_id, row_ptr] : g_wep_rows) {
        if (!lc::core::is_equippable_weapon_id(static_cast<int32_t>(row_id))) {
            continue;
        }
        uint8_t cat = 0, mot = 0, gmot = 0, b101 = 0, b102 = 0;
        if (!safe_read<uint8_t>(row_ptr + kWepCategory, cat) ||
            !safe_read<uint8_t>(row_ptr + kWepMotionCategory, mot)) {
            continue;
        }
        safe_read<uint8_t>(row_ptr + kWepGuardMotionCategory, gmot);
        safe_read<uint8_t>(row_ptr + kWepFlags101, b101);
        safe_read<uint8_t>(row_ptr + kWepFlags102, b102);
        const bool is_cat = ((b101 & 0x80u) != 0) || ((b102 & 0x03u) != 0);

        const auto tw = lc::core::classify_weapon_tweak(cat, mot, is_cat, gmot);
        if (tw == lc::core::WeaponClassTweak::None) {
            continue;
        }
        const float ar_mult = lc::core::weapon_base_ar_multiplier(tw);
        if (ar_mult > 1.001f) {
            boost_weapon_ar(row_ptr, ar_mult);
        }
        if (tw == lc::core::WeaponClassTweak::UltraHeavy) {
            int16_t stam = 0, sa = 0;
            if (safe_read<int16_t>(row_ptr + kWepAtkStamina, stam) && stam > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepAtkStamina, lc::core::tweak_ultra_stamina_dmg(stam));
            }
            if (safe_read<int16_t>(row_ptr + kWepSaDamage, sa) && sa > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepSaDamage, lc::core::tweak_weapon_poise_or_stamina(sa));
            }
            ++weapons_patched;
        } else if (tw == lc::core::WeaponClassTweak::Dagger) {
            int16_t thr = 0;
            if (safe_read<int16_t>(row_ptr + kWepThrowAtk, thr) && thr >= 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepThrowAtk, lc::core::tweak_dagger_critical(thr));
            }
            float sc = 1.0f;
            if (safe_read<float>(row_ptr + kWepStaminaConsumeRate, sc) && sc > 0.2f && sc <= 2.0f) {
                backup_and_write<float>(g_gear_backups, row_ptr + kWepStaminaConsumeRate, std::max(0.70f, sc * 0.85f));
            }
            ++weapons_patched;
        } else if (tw == lc::core::WeaponClassTweak::ShieldPierce) {
            uint8_t gcc = 0;
            if (safe_read<uint8_t>(row_ptr + kWepGuardCutCancel, gcc)) {
                backup_and_write<uint8_t>(g_gear_backups, row_ptr + kWepGuardCutCancel, lc::core::tweak_shield_pierce(gcc));
            }
            ++weapons_patched;
        } else if (tw == lc::core::WeaponClassTweak::KatanaOrCurved) {
            float sc = 1.0f;
            if (safe_read<float>(row_ptr + kWepStaminaConsumeRate, sc) && sc > 0.2f && sc <= 2.0f) {
                backup_and_write<float>(g_gear_backups, row_ptr + kWepStaminaConsumeRate, std::max(0.70f, sc * 0.85f));
            }
            ++weapons_patched;
        } else if (tw == lc::core::WeaponClassTweak::HammerOrMace) {
            int16_t stam = 0, sa = 0;
            if (safe_read<int16_t>(row_ptr + kWepAtkStamina, stam) && stam > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepAtkStamina, lc::core::tweak_hammer_guard_poise(stam));
            }
            if (safe_read<int16_t>(row_ptr + kWepSaDamage, sa) && sa > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepSaDamage, lc::core::tweak_hammer_guard_poise(sa));
            }
            ++weapons_patched;
        } else if (tw == lc::core::WeaponClassTweak::Catalyst) {
            float cm = 0.0f, cf = 0.0f;
            if (safe_read<float>(row_ptr + kWepCorrectMagic, cm) && cm > 0.0f) {
                backup_and_write<float>(g_gear_backups, row_ptr + kWepCorrectMagic, lc::core::tweak_catalyst_scaling(cm));
            }
            if (safe_read<float>(row_ptr + kWepCorrectFaith, cf) && cf > 0.0f) {
                backup_and_write<float>(g_gear_backups, row_ptr + kWepCorrectFaith, lc::core::tweak_catalyst_scaling(cf));
            }
            int32_t ar_sum = 0;
            for (uintptr_t off : {kWepAtkPhys, kWepAtkMagic, kWepAtkFire, kWepAtkThunder, kWepAtkDark}) {
                int16_t atk = 0;
                if (safe_read<int16_t>(row_ptr + off, atk) && atk > 0) ar_sum += atk;
            }
            if (ar_sum >= 40) {
                boost_weapon_ar(row_ptr, 1.15f);
            }
            ++weapons_patched;
        } else if (tw == lc::core::WeaponClassTweak::Ranged) {
            int16_t stam = 0, sa = 0;
            if (safe_read<int16_t>(row_ptr + kWepAtkStamina, stam) && stam > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepAtkStamina, lc::core::tweak_ranged_guard_poise(stam));
            }
            if (safe_read<int16_t>(row_ptr + kWepSaDamage, sa) && sa > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepSaDamage, lc::core::tweak_ranged_guard_poise(sa));
            }
            float sc = 1.0f;
            if (safe_read<float>(row_ptr + kWepStaminaConsumeRate, sc) && sc > 0.2f && sc <= 2.0f) {
                backup_and_write<float>(g_gear_backups, row_ptr + kWepStaminaConsumeRate, std::max(0.70f, sc * 0.85f));
            }
            ++ranged_patched;
            ++weapons_patched;
        } else if (tw == lc::core::WeaponClassTweak::SmallShield) {
            patch_shield_guards(row_ptr, tw);
            float sc = 1.0f;
            if (safe_read<float>(row_ptr + kWepStaminaConsumeRate, sc) && sc > 0.2f && sc <= 2.0f) {
                backup_and_write<float>(g_gear_backups, row_ptr + kWepStaminaConsumeRate, std::max(0.70f, sc * 0.85f));
            }
            ++shields_patched;
        } else if (tw == lc::core::WeaponClassTweak::MediumShield) {
            patch_shield_guards(row_ptr, tw);
            ++shields_patched;
        } else if (tw == lc::core::WeaponClassTweak::Greatshield) {
            patch_shield_guards(row_ptr, tw);
            int16_t sa = 0;
            if (safe_read<int16_t>(row_ptr + kWepSaDamage, sa) && sa > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepSaDamage, lc::core::tweak_greatshield_poise_dmg(sa));
            }
            ++shields_patched;
        } else if (tw == lc::core::WeaponClassTweak::Standard) {
            int16_t stam = 0, sa = 0;
            if (safe_read<int16_t>(row_ptr + kWepAtkStamina, stam) && stam > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepAtkStamina, lc::core::tweak_standard_guard_poise(stam));
            }
            if (safe_read<int16_t>(row_ptr + kWepSaDamage, sa) && sa > 0) {
                backup_and_write<int16_t>(g_gear_backups, row_ptr + kWepSaDamage, lc::core::tweak_standard_guard_poise(sa));
            }
            ++weapons_patched;
        }
    }

    // 3. ALL Equippable Armor (Heavy / Medium / Light incl. 0-weight hoods; excludes naked slots 900000..959999)
    size_t armors_patched = 0;
    for (const auto& [row_id, row_ptr] : g_prot_rows) {
        if (!lc::core::is_equippable_protector_id(static_cast<int32_t>(row_id))) {
            continue;
        }
        uint8_t cat = 0;
        float w = 0.0f;
        if (!safe_read<uint8_t>(row_ptr + kProtCategory, cat) ||
            !safe_read<float>(row_ptr + kProtWeight, w)) {
            continue;
        }
        const auto tier = lc::core::classify_armor_tier(cat, w);
        if (tier == lc::core::ArmorWeightClass::None) {
            continue;
        }
        auto boost_cut = [&](uintptr_t off, float frac) {
            float cur = 1.0f;
            if (safe_read<float>(row_ptr + off, cur) && cur > 0.0f && cur <= 1.2f) {
                backup_and_write<float>(g_gear_backups, row_ptr + off, lc::core::tweak_armor_absorption(cur, frac));
            }
        };
        if (tier == lc::core::ArmorWeightClass::Heavy) {
            float p = 0.0f;
            if (safe_read<float>(row_ptr + kProtPoise, p) && p > 0.0f) {
                backup_and_write<float>(g_gear_backups, row_ptr + kProtPoise, lc::core::tweak_heavy_poise(p));
            }
            for (uintptr_t off : {kProtPhysCut, kProtSlashCut, kProtStrikeCut, kProtThrustCut}) {
                boost_cut(off, 0.35f);
            }
            ++armors_patched;
        } else if (tier == lc::core::ArmorWeightClass::Medium) {
            for (uintptr_t off : {kProtPhysCut, kProtSlashCut, kProtStrikeCut, kProtThrustCut,
                                  kProtMagicCut, kProtFireCut, kProtThunderCut, kProtDarkCut}) {
                boost_cut(off, 0.30f);
            }
            for (uintptr_t off : {kProtResistPoison, kProtResistToxic, kProtResistBlood, kProtResistFrost}) {
                int16_t res = 0;
                if (safe_read<int16_t>(row_ptr + off, res) && res > 0) {
                    backup_and_write<int16_t>(g_gear_backups, row_ptr + off, lc::core::tweak_medium_resist(res));
                }
            }
            ++armors_patched;
        } else if (tier == lc::core::ArmorWeightClass::Light) {
            for (uintptr_t off : {kProtMagicCut, kProtFireCut, kProtThunderCut, kProtDarkCut}) {
                boost_cut(off, 0.40f);
            }
            ++armors_patched;
        }
    }

    g_gear_patched = true;
    g_stats.applied = true;
    g_stats.rings_patched = rings_patched;
    g_stats.weapons_patched = weapons_patched;
    g_stats.shields_patched = shields_patched;
    g_stats.ranged_patched = ranged_patched;
    g_stats.armors_patched = armors_patched;

    JsonlLogger::instance().log("INFO", "Core", "param_patch_applied", {
        {"rings_patched", rings_patched},
        {"weapons_patched", weapons_patched},
        {"shields_patched", shields_patched},
        {"ranged_patched", ranged_patched},
        {"armors_patched", armors_patched},
        {"backup_fields", g_gear_backups.size()},
        {"npc_table_ready", g_npc_table != 0}
    });
    return true;
}

bool ParamPatcher::configure_player_kill_buff_speffect(const lc::core::ActiveKillBuff& buff) noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sp_table == 0) {
        return false;
    }
    const uintptr_t row = find_row(g_sp_table, static_cast<uint64_t>(buff.sp_effect_id));
    if (row == 0) {
        return false;
    }

    // Copy native DS3 iconId from verified vanilla ring donor row so status icon renders below stamina bar
    const uintptr_t donor = find_row(g_sp_table, static_cast<uint64_t>(lc::core::kill_buff_donor_icon_speffect_id(buff.id)));
    if (donor != 0) {
        int32_t icon_id = -1;
        if (safe_read<int32_t>(donor + kSpIconId, icon_id) && icon_id > 0) {
            backup_and_write<int32_t>(g_player_buff_backups, row + kSpIconId, icon_id);
        }
    }

    backup_and_write<float>(g_player_buff_backups, row + kSpEffectEndurance, buff.duration_sec);
    backup_and_write<float>(g_player_buff_backups, row + kSpMotionInterval, 1.0f);

    const int32_t t = std::clamp(buff.tier, 1, 3);
    switch (buff.id) {
        case lc::core::KillBuffId::Bloodlust: {
            const float atk = (t == 1) ? 1.15f : (t == 2 ? 1.25f : 1.35f);
            for (uintptr_t off : {kSpPhysAtkRate, kSpMagicAtkRate, kSpFireAtkRate, kSpThunderAtkRate, kSpDarkAtkRate}) {
                backup_and_write<float>(g_player_buff_backups, row + off, atk);
            }
            break;
        }
        case lc::core::KillBuffId::SecondWind: {
            const int32_t rec = (t == 1) ? 14 : (t == 2 ? 22 : 34);
            backup_and_write<int32_t>(g_player_buff_backups, row + kSpStaminaRecover, rec);
            break;
        }
        case lc::core::KillBuffId::CrimsonLeech: {
            // Heal strictly on kill (35/60/95 HP/kill) in DirectorRuntime to match banner text.
            break;
        }
        case lc::core::KillBuffId::IronWill: {
            const float cut = (t == 1) ? 0.85f : (t == 2 ? 0.78f : 0.70f);
            for (uintptr_t off : {kSpSlashCut, kSpBlowCut, kSpThrustCut, kSpNeutralCut,
                                  kSpMagicCut, kSpFireCut, kSpThunderCut, kSpDarkCut}) {
                backup_and_write<float>(g_player_buff_backups, row + off, cut);
            }
            backup_and_write<int16_t>(g_player_buff_backups, row + kSpChangeSuperArmor, static_cast<int16_t>(t * 15));
            break;
        }
        case lc::core::KillBuffId::Executioner: {
            const float atk = (t == 1) ? 1.15f : (t == 2 ? 1.25f : 1.35f);
            backup_and_write<float>(g_player_buff_backups, row + kSpPhysAtkRate, atk);
            break;
        }
        case lc::core::KillBuffId::SoulHarvest: {
            const float souls = (t == 1) ? 1.40f : (t == 2 ? 1.70f : 2.10f);
            backup_and_write<float>(g_player_buff_backups, row + kSpHaveSoulRate, souls);
            break;
        }
        case lc::core::KillBuffId::Unbreakable: {
            const float gcut = (t == 1) ? 0.82f : (t == 2 ? 0.72f : 0.60f);
            backup_and_write<float>(g_player_buff_backups, row + kSpGuardStaminaCutRate, gcut);
            backup_and_write<int16_t>(g_player_buff_backups, row + kSpChangeSuperArmor, static_cast<int16_t>(t * 12));
            break;
        }
        case lc::core::KillBuffId::SagesHaste: {
            const float satk = (t == 1) ? 1.15f : (t == 2 ? 1.25f : 1.35f);
            const int32_t fp_regen = (t == 1) ? -4 : (t == 2 ? -7 : -11);
            backup_and_write<uint8_t>(g_player_buff_backups, row + kSpFakeDexCastSpeed, static_cast<uint8_t>(t == 1 ? 25 : (t == 2 ? 35 : 45)));
            for (uintptr_t off : {kSpMagicAtkRate, kSpFireAtkRate, kSpThunderAtkRate, kSpDarkAtkRate}) {
                backup_and_write<float>(g_player_buff_backups, row + off, satk);
            }
            backup_and_write<int32_t>(g_player_buff_backups, row + kSpChangeMpPoint, fp_regen);
            break;
        }
        case lc::core::KillBuffId::AshenWell: {
            const int32_t fp_regen = (t == 1) ? -6 : (t == 2 ? -10 : -15);
            const float mp_cost = (t == 1) ? 0.80f : (t == 2 ? 0.70f : 0.60f);
            backup_and_write<int32_t>(g_player_buff_backups, row + kSpChangeMpPoint, fp_regen);
            for (uintptr_t off : {kSpMagicMpRate, kSpPyroMpRate, kSpMiracleMpRate, kSpSwordArtMpRate}) {
                backup_and_write<float>(g_player_buff_backups, row + off, mp_cost);
            }
            break;
        }
    }
    return true;
}

void ParamPatcher::restore_player_buff_backups() noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    restore_backup_pool(g_player_buff_backups);
}

bool ParamPatcher::configure_eclipse_icon_speffect(lc::core::EclipseType type, float duration_sec) noexcept {
    const int32_t sp_id = lc::core::eclipse_speffect_id(type);
    const int32_t donor_id = lc::core::eclipse_donor_icon_speffect_id(type);
    if (sp_id <= 0 || donor_id <= 0) {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sp_table == 0) {
        return false;
    }
    const uintptr_t row = find_row(g_sp_table, static_cast<uint64_t>(sp_id));
    if (row == 0) {
        return false;
    }
    const uintptr_t donor = find_row(g_sp_table, static_cast<uint64_t>(donor_id));
    if (donor != 0) {
        int32_t icon_id = -1;
        if (safe_read<int32_t>(donor + kSpIconId, icon_id) && icon_id > 0) {
            backup_and_write<int32_t>(g_player_buff_backups, row + kSpIconId, icon_id);
        }
    }
    backup_and_write<float>(g_player_buff_backups, row + kSpEffectEndurance, std::max(1.0f, duration_sec));
    return true;
}

bool ParamPatcher::configure_light_armor_perk_speffect() noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sp_table == 0) {
        return false;
    }
    const uintptr_t row = find_row(g_sp_table, static_cast<uint64_t>(lc::core::director_speffect::kLightArmorPerk));
    if (row == 0) {
        return false;
    }
    backup_and_write<float>(g_gear_backups, row + kSpEffectEndurance, 10.0f);
    backup_and_write<int32_t>(g_gear_backups, row + kSpStaminaRecover, 8);
    backup_and_write<uint8_t>(g_gear_backups, row + kSpFakeDexCastSpeed, static_cast<uint8_t>(15));
    return true;
}

bool ParamPatcher::configure_gear_stat_scaling_speffect(const lc::core::ComputedGearScaling& gs) noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sp_table == 0) {
        return false;
    }
    const uintptr_t row = find_row(g_sp_table, static_cast<uint64_t>(lc::core::director_speffect::kGearStatScalingBuff));
    if (row == 0) {
        return false;
    }
    auto write_or_restore = [&](uintptr_t off, auto val) {
        backup_and_write<decltype(val)>(g_gear_backups, row + off, val);
    };
    write_or_restore(kSpIconId, static_cast<int32_t>(-1)); // Silent passive scaling row (no icon clutter)
    write_or_restore(kSpEffectEndurance, 12.0f);
    write_or_restore(kSpMotionInterval, 1.0f);
    write_or_restore(kSpMaxHpRate, gs.max_hp_mult);
    write_or_restore(kSpPhysAtkRate, gs.phys_atk_mult);
    write_or_restore(kSpMagicAtkRate, gs.magic_atk_mult);
    write_or_restore(kSpFireAtkRate, gs.fire_atk_mult);
    write_or_restore(kSpThunderAtkRate, gs.thunder_atk_mult);
    write_or_restore(kSpDarkAtkRate, gs.dark_atk_mult);
    write_or_restore(kSpNeutralCut, gs.phys_cut_mult);
    write_or_restore(kSpSlashCut, gs.phys_cut_mult);
    write_or_restore(kSpBlowCut, gs.phys_cut_mult);
    write_or_restore(kSpThrustCut, gs.phys_cut_mult);
    write_or_restore(kSpMagicCut, gs.elem_cut_mult);
    write_or_restore(kSpFireCut, gs.elem_cut_mult);
    write_or_restore(kSpThunderCut, gs.elem_cut_mult);
    write_or_restore(kSpDarkCut, gs.elem_cut_mult);
    write_or_restore(kSpStaminaRecover, gs.stamina_recover_bonus);
    write_or_restore(kSpChangeSuperArmor, gs.poise_bonus);
    write_or_restore(kSpFakeDexCastSpeed, gs.virtual_dex_cast_speed);
    write_or_restore(kSpChangeHpPoint, -gs.hp_regen_per_sec);
    return true;
}

bool ParamPatcher::configure_stat_mastery_speffect(const lc::core::StatMasteryBonuses& m) noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sp_table == 0) {
        return false;
    }
    const uintptr_t row = find_row(g_sp_table, static_cast<uint64_t>(lc::core::director_speffect::kStatMasteryBuff));
    if (row == 0) {
        return false;
    }
    backup_and_write<int32_t>(g_stat_curve_backups, row + kSpIconId, static_cast<int32_t>(-1)); // Silent passive mastery row
    backup_and_write<float>(g_stat_curve_backups, row + kSpEffectEndurance, 12.0f);
    backup_and_write<float>(g_stat_curve_backups, row + kSpMotionInterval, 1.0f);
    backup_and_write<int32_t>(g_stat_curve_backups, row + kSpChangeHpPoint, -m.hp_regen_per_sec);
    backup_and_write<int32_t>(g_stat_curve_backups, row + kSpChangeMpPoint, -m.fp_regen_per_sec);
    backup_and_write<float>(g_stat_curve_backups, row + kSpMaxStaminaCutRate, m.max_stamina_mult);
    backup_and_write<int32_t>(g_stat_curve_backups, row + kSpStaminaRecover, m.stamina_recover_bonus);
    backup_and_write<float>(g_stat_curve_backups, row + kSpEquipWeightRate, m.equip_weight_mult);
    for (uintptr_t off : {kSpNeutralCut, kSpSlashCut, kSpBlowCut, kSpThrustCut}) {
        backup_and_write<float>(g_stat_curve_backups, row + off, m.phys_cut_mult);
    }
    for (uintptr_t off : {kSpMagicCut, kSpFireCut, kSpThunderCut, kSpDarkCut}) {
        backup_and_write<float>(g_stat_curve_backups, row + off, m.elem_cut_mult);
    }
    backup_and_write<int16_t>(g_stat_curve_backups, row + kSpChangeSuperArmor, m.poise_bonus);
    backup_and_write<float>(g_stat_curve_backups, row + kSpStaminaAtkRate, m.guard_stamina_atk_mult);
    backup_and_write<float>(g_stat_curve_backups, row + kSpVitalSpotChangeRate, m.crit_dmg_mult);
    backup_and_write<uint8_t>(g_stat_curve_backups, row + kSpFakeDexCastSpeed, m.cast_speed_dex);
    backup_and_write<float>(g_stat_curve_backups, row + kSpPhysAtkRate, m.phys_atk_mult * m.luck_dmg_mult);
    const float spell_total = m.spell_atk_mult * m.luck_dmg_mult;
    for (uintptr_t off : {kSpMagicAtkRate, kSpFireAtkRate, kSpThunderAtkRate, kSpDarkAtkRate}) {
        backup_and_write<float>(g_stat_curve_backups, row + off, spell_total);
    }
    backup_and_write<float>(g_stat_curve_backups, row + kSpPoisonAtkRate, m.luck_aux_mult);
    backup_and_write<float>(g_stat_curve_backups, row + kSpBleedAtkRate, m.luck_aux_mult);
    return true;
}

bool ParamPatcher::configure_director_enemy_speffects(
    const lc::core::AscendedEnemyScale& mob_scale,
    const lc::core::AscendedEnemyScale& boss_scale) noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sp_table == 0) {
        g_stats.director_speffects_ok = false;
        return false;
    }
    auto apply_row = [&](int32_t sp_id, const lc::core::AscendedEnemyScale& s) -> bool {
        const uintptr_t row = find_row(g_sp_table, static_cast<uint64_t>(sp_id));
        if (row == 0) return false;
        backup_and_write<int32_t>(g_enemy_scale_backups, row + kSpIconId, static_cast<int32_t>(-1));
        backup_and_write<float>(g_enemy_scale_backups, row + kSpEffectEndurance, 60.0f);
        // Outgoing damage (> 1.0f), split physical vs elemental
        backup_and_write<float>(g_enemy_scale_backups, row + kSpPhysAtkRate, s.total_dmg_mult);
        for (uintptr_t off : {kSpMagicAtkRate, kSpFireAtkRate, kSpThunderAtkRate, kSpDarkAtkRate}) {
            backup_and_write<float>(g_enemy_scale_backups, row + off, s.total_elem_dmg_mult);
        }
        // Incoming damage multiplier (<= 1.0f reduces damage taken -> raises effective HP; NEVER inverted)
        for (uintptr_t off : {kSpSlashCut, kSpBlowCut, kSpThrustCut, kSpNeutralCut,
                              kSpMagicCut, kSpFireCut, kSpThunderCut, kSpDarkCut}) {
            backup_and_write<float>(g_enemy_scale_backups, row + off, s.sp_incoming_cut_rate);
        }
        backup_and_write<float>(g_enemy_scale_backups, row + kSpPoiseRate, s.sp_poise_rate);
        backup_and_write<float>(g_enemy_scale_backups, row + kSpStaminaAtkRate, s.guard_stamina_dmg_mult);
        return true;
    };
    const bool mob_ok = apply_row(lc::core::speffect::kEnemyDifficultyDamage, mob_scale);
    const bool boss_ok = apply_row(lc::core::speffect::kBossDifficultyDamage, boss_scale);
    g_stats.director_speffects_ok = (mob_ok && boss_ok);
    return g_stats.director_speffects_ok;
}

bool ParamPatcher::configure_bloodsworn_rank_speffects(
    float phys_def_comp,
    float elem_def_comp,
    double heat_pct) noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sp_table == 0) {
        return false;
    }
    const float pcomp = std::clamp(phys_def_comp, 1.0f, 3.50f);
    const float ecomp = std::clamp(elem_def_comp, 1.0f, 2.50f);
    const float heat_dmg = 1.0f + 0.55f * static_cast<float>(std::clamp(heat_pct / 100.0, 0.0, 1.0));
    size_t updated = 0;
    for (int32_t rank = 1; rank <= 5; ++rank) {
        const uintptr_t r_row = find_row(g_sp_table, static_cast<uint64_t>(lc::core::nemesis_rank_speffect_id(rank)));
        if (r_row == 0) continue;
        const float base_dmg = static_cast<float>(lc::core::nemesis_damage_multiplier(rank));
        const float abs_cut = lc::core::nemesis_absorption_cut_rate(rank);
        const int16_t poise = lc::core::nemesis_poise_bonus(rank);
        const float poise_cut = lc::core::nemesis_poise_cut_rate(rank);
        const float res_rate = lc::core::nemesis_status_resist_rate(rank);
        const int32_t res_flat = lc::core::nemesis_status_resist_bonus(rank);
        backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpEffectEndurance, 60.0f);
        backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpPhysAtkRate, base_dmg * pcomp * heat_dmg);
        for (uintptr_t off : {kSpMagicAtkRate, kSpFireAtkRate, kSpThunderAtkRate, kSpDarkAtkRate}) {
            backup_and_write<float>(g_enemy_adapt_backups, r_row + off, base_dmg * ecomp * heat_dmg);
        }
        for (uintptr_t off : {kSpSlashCut, kSpBlowCut, kSpThrustCut, kSpNeutralCut,
                              kSpMagicCut, kSpFireCut, kSpThunderCut, kSpDarkCut}) {
            backup_and_write<float>(g_enemy_adapt_backups, r_row + off, abs_cut);
        }
        backup_and_write<int16_t>(g_enemy_adapt_backups, r_row + kSpChangeSuperArmor, poise);
        backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpPoiseRate, poise_cut);
        backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpRegistBloodRate, res_rate);
        backup_and_write<float>(g_enemy_adapt_backups, r_row + kSpRegistFrostRate, res_rate);
        if (g_bloodbite_uses_flat) {
            backup_and_write<int32_t>(g_enemy_adapt_backups, r_row + kSpRegistBlood, res_flat);
        }
        if (g_chillbite_uses_flat) {
            backup_and_write<int32_t>(g_enemy_adapt_backups, r_row + kSpRegistFrost, res_flat);
        }
        ++updated;
    }
    return updated > 0;
}

float ParamPatcher::compute_player_equip_load_ratio(const lc::core::PlayerSnapshot& player) const noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    float total_w = 0.0f;
    auto add_wep_weight = [&](int32_t raw_id) {
        if (raw_id <= 0) return;
        const uint64_t clean = static_cast<uint64_t>((raw_id / 100) * 100);
        auto it = g_wep_rows.find(clean);
        if (it == g_wep_rows.end()) it = g_wep_rows.find(static_cast<uint64_t>(raw_id));
        if (it == g_wep_rows.end()) return;
        float w = 0.0f;
        if (safe_read<float>(it->second + kWepWeight, w) && w > 0.0f && w < 80.0f) {
            total_w += w;
        }
    };
    for (int i = 0; i < 3; ++i) {
        add_wep_weight(player.left_weapons[i]);
        add_wep_weight(player.right_weapons[i]);
    }
    for (int i = 0; i < 4; ++i) {
        const int32_t aid = player.armor_ids[i];
        if (aid <= 0) continue;
        auto it = g_prot_rows.find(static_cast<uint64_t>(aid & 0x0FFFFFFF));
        if (it == g_prot_rows.end()) continue;
        float w = 0.0f;
        if (safe_read<float>(it->second + kProtWeight, w) && w > 0.0f && w < 80.0f) {
            total_w += w;
        }
    }
    for (int i = 0; i < 4; ++i) {
        const int32_t rid = player.rings[i];
        if (rid <= 0 || g_acc_table == 0) continue;
        const uintptr_t rrow = find_row(g_acc_table, static_cast<uint64_t>(rid & 0x0FFFFFFF));
        if (rrow == 0) continue;
        float w = 0.0f;
        if (safe_read<float>(rrow + kAccWeight, w) && w > 0.0f && w < 40.0f) {
            total_w += w;
        }
    }
    float max_load = static_cast<float>(40 + std::clamp(player.attrs.vitality, 1, 99));
    max_load *= lc::core::evaluate_stat_mastery(player.attrs).equip_weight_mult;
    if (lc::core::player_has_ring(player.rings, lc::core::RingPatchKind::Havel)) max_load *= 1.22f;
    if (lc::core::player_has_ring(player.rings, lc::core::RingPatchKind::Favor)) max_load *= 1.12f;
    if (max_load <= 1.0f || total_w <= 0.0f) {
        return 0.50f;
    }
    return std::clamp(total_w / max_load, 0.0f, 1.50f);
}

std::unordered_map<int32_t, std::u16string> ParamPatcher::build_ring_fmg_appends() const {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::unordered_map<int32_t, std::u16string> out;
    out.reserve(g_acc_rows.size());
    for (const auto& [row_id, _] : g_acc_rows) {
        const int32_t rid = static_cast<int32_t>(row_id);
        if (!lc::core::is_equippable_ring_id(rid)) {
            continue;
        }
        const std::string desc = lc::core::localized_universal_ring_desc(rid);
        if (desc.empty()) {
            continue;
        }
        out.emplace(rid, lc::core::utf8_to_u16_fmg(desc));
    }
    return out;
}

std::unordered_map<int32_t, std::u16string> ParamPatcher::build_weapon_fmg_appends() const {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::unordered_map<int32_t, std::u16string> out;
    out.reserve(g_wep_rows.size());
    for (const auto& [row_id, row_ptr] : g_wep_rows) {
        if (!lc::core::is_equippable_weapon_id(static_cast<int32_t>(row_id))) {
            continue;
        }
        uint8_t cat = 0, mot = 0, gmot = 0, b101 = 0, b102 = 0;
        if (!safe_read<uint8_t>(row_ptr + kWepCategory, cat) ||
            !safe_read<uint8_t>(row_ptr + kWepMotionCategory, mot)) {
            continue;
        }
        safe_read<uint8_t>(row_ptr + kWepGuardMotionCategory, gmot);
        safe_read<uint8_t>(row_ptr + kWepFlags101, b101);
        safe_read<uint8_t>(row_ptr + kWepFlags102, b102);
        const bool is_cat = ((b101 & 0x80u) != 0) || ((b102 & 0x03u) != 0);
        const auto tw = lc::core::classify_weapon_tweak(cat, mot, is_cat, gmot);
        if (tw == lc::core::WeaponClassTweak::None) {
            continue;
        }
        const std::u16string desc = lc::core::utf8_to_u16_fmg(lc::core::localized_weapon_tweak_desc(tw, "en"));
        const int32_t id = static_cast<int32_t>(row_id);
        out.emplace(id, desc);
        // Weapon FMGs key infused variants by base ID (multiple of 10000) or exact uninfused ID
        const int32_t base_100 = (id / 100) * 100;
        if (base_100 > 0) out.emplace(base_100, desc);
        const int32_t base_10000 = (id / 10000) * 10000;
        if (base_10000 > 0) out.emplace(base_10000, desc);
    }
    return out;
}

std::unordered_map<int32_t, std::u16string> ParamPatcher::build_armor_fmg_appends() const {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::unordered_map<int32_t, std::u16string> out;
    out.reserve(g_prot_rows.size());
    for (const auto& [row_id, row_ptr] : g_prot_rows) {
        if (!lc::core::is_equippable_protector_id(static_cast<int32_t>(row_id))) {
            continue;
        }
        uint8_t cat = 0;
        float w = 0.0f;
        if (!safe_read<uint8_t>(row_ptr + kProtCategory, cat) ||
            !safe_read<float>(row_ptr + kProtWeight, w)) {
            continue;
        }
        const auto tier = lc::core::classify_armor_tier(cat, w);
        if (tier == lc::core::ArmorWeightClass::None) {
            continue;
        }
        const std::u16string desc = lc::core::utf8_to_u16_fmg(lc::core::localized_armor_tier_desc(tier));
        out.emplace(static_cast<int32_t>(row_id), desc);
    }
    return out;
}

lc::core::DamageType ParamPatcher::query_weapon_element(int32_t raw_weapon_id) const noexcept {
    if (raw_weapon_id <= 0) return lc::core::DamageType::Physical;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uint64_t clean = static_cast<uint64_t>((raw_weapon_id / 100) * 100);
    auto it = g_wep_rows.find(clean);
    if (it == g_wep_rows.end()) it = g_wep_rows.find(static_cast<uint64_t>(raw_weapon_id));
    if (it == g_wep_rows.end()) return lc::core::DamageType::Physical;
    int16_t phys = 0, mag = 0, fire = 0, thun = 0, dark = 0;
    safe_read<int16_t>(it->second + kWepAtkPhys, phys);
    safe_read<int16_t>(it->second + kWepAtkMagic, mag);
    safe_read<int16_t>(it->second + kWepAtkFire, fire);
    safe_read<int16_t>(it->second + kWepAtkThunder, thun);
    safe_read<int16_t>(it->second + kWepAtkDark, dark);

    int16_t best_elem = 0;
    lc::core::DamageType best_type = lc::core::DamageType::Physical;
    auto check = [&](int16_t v, lc::core::DamageType t) {
        if (v > best_elem) { best_elem = v; best_type = t; }
    };
    check(fire, lc::core::DamageType::Fire);
    check(thun, lc::core::DamageType::Lightning);
    check(mag, lc::core::DamageType::Magic);
    check(dark, lc::core::DamageType::Dark);
    if (best_elem > 0 && best_elem * 10 >= phys * 4) return best_type;
    return lc::core::DamageType::Physical;
}

lc::core::CatalystKind ParamPatcher::query_weapon_catalyst(int32_t raw_weapon_id) const noexcept {
    if (raw_weapon_id <= 0) return lc::core::CatalystKind::None;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uint64_t clean = static_cast<uint64_t>((raw_weapon_id / 100) * 100);
    auto it = g_wep_rows.find(clean);
    if (it == g_wep_rows.end()) it = g_wep_rows.find(static_cast<uint64_t>(raw_weapon_id));
    if (it == g_wep_rows.end()) return lc::core::CatalystKind::None;
    uint8_t b101 = 0, b102 = 0;
    safe_read<uint8_t>(it->second + kWepFlags101, b101);
    safe_read<uint8_t>(it->second + kWepFlags102, b102);
    if ((b102 & 0x01u) != 0) return lc::core::CatalystKind::Pyromancy;
    if ((b101 & 0x80u) != 0) return lc::core::CatalystKind::Sorcery;
    if ((b102 & 0x02u) != 0) return lc::core::CatalystKind::Miracle;
    return lc::core::CatalystKind::None;
}

bool ParamPatcher::query_is_shield(int32_t raw_weapon_id) const noexcept {
    if (raw_weapon_id <= 0) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uint64_t clean = static_cast<uint64_t>((raw_weapon_id / 100) * 100);
    auto it = g_wep_rows.find(clean);
    if (it == g_wep_rows.end()) it = g_wep_rows.find(static_cast<uint64_t>(raw_weapon_id));
    if (it == g_wep_rows.end()) return false;
    uint8_t cat = 0, gmot = 0;
    int16_t stab = 0, phys = 0;
    safe_read<uint8_t>(it->second + kWepCategory, cat);
    safe_read<uint8_t>(it->second + kWepGuardMotionCategory, gmot);
    safe_read<int16_t>(it->second + kWepStaminaGuardDef, stab);
    safe_read<int16_t>(it->second + kWepAtkPhys, phys);
    return (cat == 12) || (gmot > 0 && stab >= 35 && phys < 120);
}

int8_t ParamPatcher::query_magic_behavior_type(int32_t magic_id) const noexcept {
    if (magic_id <= 0) return -1;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uintptr_t row = find_row(g_magic_table, static_cast<uint64_t>(magic_id));
    if (row == 0) return -1;
    uint8_t val = 0;
    return safe_read<uint8_t>(row + kMagicEzBehaviorType, val) ? static_cast<int8_t>(val) : -1;
}

lc::core::WeaponClassTweak ParamPatcher::query_weapon_tweak(int32_t raw_weapon_id) const noexcept {
    if (raw_weapon_id <= 0) return lc::core::WeaponClassTweak::None;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uint64_t clean = static_cast<uint64_t>((raw_weapon_id / 100) * 100);
    auto it = g_wep_rows.find(clean);
    if (it == g_wep_rows.end()) it = g_wep_rows.find(static_cast<uint64_t>(raw_weapon_id));
    if (it == g_wep_rows.end()) return lc::core::WeaponClassTweak::None;
    uint8_t cat = 0, mot = 0, gmot = 0, b101 = 0, b102 = 0;
    safe_read<uint8_t>(it->second + kWepCategory, cat);
    safe_read<uint8_t>(it->second + kWepMotionCategory, mot);
    safe_read<uint8_t>(it->second + kWepGuardMotionCategory, gmot);
    safe_read<uint8_t>(it->second + kWepFlags101, b101);
    safe_read<uint8_t>(it->second + kWepFlags102, b102);
    const bool is_cat = ((b101 & 0x80u) != 0) || ((b102 & 0x03u) != 0);
    return lc::core::classify_weapon_tweak(cat, mot, is_cat, gmot);
}

bool ParamPatcher::query_weapon_is_special_plus5(int32_t raw_weapon_id) const noexcept {
    if (raw_weapon_id <= 0) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uint64_t clean = static_cast<uint64_t>((raw_weapon_id / 100) * 100);
    auto it = g_wep_rows.find(clean);
    if (it == g_wep_rows.end()) it = g_wep_rows.find(static_cast<uint64_t>(raw_weapon_id));
    if (it == g_wep_rows.end()) return false;
    int32_t o5 = -1, o6 = -1;
    int16_t reinf = 0;
    safe_read<int32_t>(it->second + kWepOriginEquip5, o5);
    safe_read<int32_t>(it->second + kWepOriginEquip6, o6);
    safe_read<int16_t>(it->second + kWepReinforceTypeId, reinf);
    // Boss/Twinkling weapons stop at +5 (originEquipWep5 >= 0 && originEquipWep6 <= 0)
    if (o5 >= 0 && o6 <= 0) return true;
    return (reinf >= 1000 && reinf < 3000) || (reinf >= 5000 && reinf < 6000);
}

int32_t ParamPatcher::query_npc_base_hp(int32_t npc_param_id) const noexcept {
    if (npc_param_id <= 0) return -1;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uintptr_t row = find_row(g_npc_table, static_cast<uint64_t>(npc_param_id));
    if (row == 0) return -1;
    int32_t hp = -1;
    return (safe_read<int32_t>(row + kNpcHp, hp) && hp > 0) ? hp : -1;
}

int32_t ParamPatcher::query_npc_unscaled_hp(int32_t npc_param_id) const noexcept {
    if (npc_param_id <= 0) return -1;
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_npc_orig_hp.find(npc_param_id);
    if (it != g_npc_orig_hp.end() && it->second > 0) {
        return it->second;
    }
    const uintptr_t row = find_row(g_npc_table, static_cast<uint64_t>(npc_param_id));
    if (row == 0) return -1;
    int32_t hp = -1;
    return (safe_read<int32_t>(row + kNpcHp, hp) && hp > 0) ? hp : -1;
}

lc::core::ArmorWeightClass ParamPatcher::query_armor_class(int32_t raw_armor_id) const noexcept {
    if (raw_armor_id <= 0) return lc::core::ArmorWeightClass::None;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uint64_t clean = static_cast<uint64_t>(raw_armor_id & 0x0FFFFFFF);
    if (!lc::core::is_equippable_protector_id(static_cast<int32_t>(clean))) {
        return lc::core::ArmorWeightClass::None;
    }
    auto it = g_prot_rows.find(clean);
    if (it == g_prot_rows.end()) return lc::core::ArmorWeightClass::None;
    uint8_t cat = 0;
    float w = 0.0f;
    if (!safe_read<uint8_t>(it->second + kProtCategory, cat) ||
        !safe_read<float>(it->second + kProtWeight, w)) {
        return lc::core::ArmorWeightClass::None;
    }
    return lc::core::classify_armor_tier(cat, w);
}

ParamPatchStats ParamPatcher::stats() const noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_stats;
}

int32_t ParamPatcher::query_npc_get_soul(int32_t npc_param_id) const noexcept {
    if (npc_param_id <= 0) return -1;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uintptr_t row = find_row(g_npc_table, static_cast<uint64_t>(npc_param_id));
    if (row == 0) return -1;
    int32_t souls = -1;
    return (safe_read<int32_t>(row + kNpcGetSoul, souls) && souls > 0) ? souls : -1;
}

float ParamPatcher::query_npc_head_height(int32_t npc_param_id) const noexcept {
    constexpr float kFallbackHeight = 1.95f;
    if (npc_param_id <= 0) return kFallbackHeight;
    std::lock_guard<std::mutex> lock(g_mutex);
    const uintptr_t row = find_row(g_npc_table, static_cast<uint64_t>(npc_param_id));
    if (row == 0) return kFallbackHeight;
    float hit_h = 0.0f;
    if (!safe_read<float>(row + kNpcHitHeight, hit_h) || hit_h <= 0.2f || hit_h >= 8.0f) {
        return kFallbackHeight;
    }
    return std::clamp(hit_h + 0.05f, 1.75f, 3.80f);
}

} // namespace lc::hook
