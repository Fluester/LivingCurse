#include "game_reader.hpp"
#include "safe_memory.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>
#include <windows.h>

namespace lc::hook {

namespace {

// Verified DS3 1.15.2.0 offsets from refs/TGA-DS3
constexpr uintptr_t kWcmPlayerIns = 0x80;
constexpr uintptr_t kWcmChrSet1 = 0x1D0;
constexpr uintptr_t kWcmChrSet2 = 0x1E8;
constexpr uintptr_t kChrSetEntryStride = 0x38;

constexpr uintptr_t kChrHandle = 0x08;
constexpr uintptr_t kChrCharacterId = 0x68;
constexpr uintptr_t kChrTeamType = 0x74;
constexpr uintptr_t kChrMapId = 0x1FE0;
constexpr uintptr_t kChrModules = 0x1F90;
constexpr uintptr_t kChrPhysicsWrapper = 0x18;

constexpr uintptr_t kModActionFlag = 0x00;
constexpr uintptr_t kModAnimTime = 0x10;
constexpr uintptr_t kModData = 0x18;
constexpr uintptr_t kModBehavior = 0x28;
constexpr uintptr_t kModSuperArmor = 0x40;
constexpr uintptr_t kModActionReq = 0x80;

constexpr uintptr_t kActionFlagByte = 0x58; // bit 1: iFrames, bit 2: Parry

constexpr uintptr_t kDataHp = 0xD8;
constexpr uintptr_t kDataMaxHp = 0xDC;
constexpr uintptr_t kDataBaseMaxHp = 0xE0;
constexpr uintptr_t kDataFp = 0xE4;
constexpr uintptr_t kDataMaxFp = 0xE8;
constexpr uintptr_t kDataStamina = 0xF0;
constexpr uintptr_t kDataMaxStamina = 0xF4;
constexpr uintptr_t kDataModelIdWStr = 0x132;
constexpr uintptr_t kDataBleed = 0x1E8;
constexpr uintptr_t kDataFrost = 0x1F0;
constexpr uintptr_t kDataBleedMax = 0x1FC;
constexpr uintptr_t kDataFrostMax = 0x204;

constexpr uintptr_t kAnimTimeCur = 0x24;
constexpr uintptr_t kAnimTimeMax = 0x2C;
constexpr uintptr_t kBehaviorAnimName = 0x898;
constexpr uintptr_t kBehaviorPlaySpeed = 0xA58;
constexpr uintptr_t kSuperArmorPoise = 0x28;
constexpr uintptr_t kSuperArmorMaxPoise = 0x2C;
constexpr uintptr_t kActionReqCurrentAnim = 0xC8;

constexpr uintptr_t kGdmPlayerGameData = 0x10;
constexpr uintptr_t kGdmClearCount = 0x78; // GameDataMan -> ClearCount (uint32_t, 0 = Journey 1 .. 7 = Journey 8)
constexpr uintptr_t kPgdVigor = 0x44;
constexpr uintptr_t kPgdAtt = 0x48;
constexpr uintptr_t kPgdEnd = 0x4C;
constexpr uintptr_t kPgdStr = 0x50;
constexpr uintptr_t kPgdDex = 0x54;
constexpr uintptr_t kPgdInt = 0x58;
constexpr uintptr_t kPgdFth = 0x5C;
constexpr uintptr_t kPgdLck = 0x60;
constexpr uintptr_t kPgdVit = 0x6C;
constexpr uintptr_t kPgdSoulLevel = 0x70;
constexpr uintptr_t kPgdSouls = 0x74;
constexpr uintptr_t kPgdCharacterName = 0x88;     // UTF-16LE max 16 chars (refs/TGA-DS3:1867, 144945)
constexpr uintptr_t kPgdEstusMax = 0x102;
constexpr uintptr_t kPgdAshenEstusMax = 0x103;
constexpr uintptr_t kPgdLeftWepSlot = 0x2BC;
constexpr uintptr_t kPgdRightWepSlot = 0x2C0;
// Verified inline ChrAsm & Ring 1..4 inside PlayerGameData (refs/TGA-DS3:11212-11463, 18829-18844)
constexpr uintptr_t kPgdPrimaryLeftWep = 0x32C;  // stride 8: 0x32C, 0x334, 0x33C
constexpr uintptr_t kPgdPrimaryRightWep = 0x330; // stride 8: 0x330, 0x338, 0x340
constexpr uintptr_t kPgdArmorHead = 0x35C;       // stride 4: 0x35C..0x368 (Head, Body, Gauntlet, Leggings)
constexpr uintptr_t kPgdRing0 = 0x370;           // stride 4: 0x370..0x37C
// Verified active spell & quick-item offsets inside PlayerGameData (refs/TGA-DS3:11572, 19738-19960)
constexpr uintptr_t kPgdEquipInventoryListPtr = 0x3E8; // EquipInventoryData (0x3D0 + 0x18), stride 0x10
constexpr uintptr_t kPgdEquipInventoryTailIdx = 0x3F4; // EquipInventoryData (0x3D0 + 0x24) base index (refs/TGA-DS3:38397)
constexpr uintptr_t kPgdEquipMagicDataPtr = 0x470;
constexpr uintptr_t kEquipMagicSlotsBase = 0x18;       // int32_t magic_id, stride 0x08 (slots 0..13)
constexpr uintptr_t kEquipMagicSelectedSlot = 0x88;    // int32_t (0..13)
constexpr uintptr_t kPgdEquipItemInvenIdxBase = 0x494; // int32_t inven_idx, stride 0x08 (slots 0..9)
constexpr uintptr_t kPgdSelectedQuickItemSlot = 0x4E0; // int32_t (0..9)
constexpr uintptr_t kPgdQuickItemBase = 0x5AC;         // int32_t (0x40000000 | goods_id), stride 0x04 (slots 0..9)

constexpr uintptr_t kSprjRemoId = 0x28;

// Binary-verified DS3 1.15.2.0 MenuMan / NewMenuSystem / TalkID / LockTgtMan / SprjFade offsets
constexpr uintptr_t kMenuManOpenPtr = 0x1D50;    // RVA 0x7634F0
constexpr uintptr_t kNewMenuOpenByte = 0x140;    // RVA 0xB3D6C0
constexpr uintptr_t kChrTalkModule = 0x08;       // PlayerIns -> +0x1F90 -> +0x08 -> +0x94 (refs/TGA-DS3:26288)
constexpr uintptr_t kTalkModuleId = 0x94;

constexpr uintptr_t kLtmIsLocked = 0x2820;       // RVA 0x8651B0
constexpr uintptr_t kLtmHeadNode = 0x08;
constexpr uintptr_t kLtmNodeNext = 0x80;
constexpr uintptr_t kLtmNodeTgtObj = 0x88;
constexpr uintptr_t kLtmNodeFlags = 0x90;        // bit 0x20 SET == actively locked target node per RVA 0x8651B0
constexpr uintptr_t kLtmTgtObjHandle = 0x64;     // RVA 0x862920 / 0x976AD0

constexpr uintptr_t kFadeLayerStride = 0xC0;     // refs/TGA-DS3:117640-118284
constexpr int kFadeLayerCount = 7;
constexpr uintptr_t kFadeCurrentAlpha = 0x1C;    // CurrentColor (+0x10) + A (+0x0C)
constexpr uintptr_t kFadeRemainTime = 0x38;

// Binary-verified DS3 1.15.2.0 camera pointer chains (0x1406076F0 / 0x1404095F0 / 0x14062D4F0)
constexpr uintptr_t kFaGameRend = 0x18;
constexpr uintptr_t kGameRendPersCam = 0x10;
constexpr uintptr_t kFaGameCamera = 0x28;
constexpr uintptr_t kGameCamChrCam = 0x60;
constexpr uintptr_t kCamRowRight = 0x10;
constexpr uintptr_t kCamRowUp = 0x20;
constexpr uintptr_t kCamRowForward = 0x30;
constexpr uintptr_t kCamRowPos = 0x40;
constexpr uintptr_t kCamFovY = 0x50;
constexpr uintptr_t kCamAspect = 0x54;
constexpr uintptr_t kCamNearClip = 0x58;

constexpr uint32_t kMaxChrSetScan = 512;
constexpr float kNearbyHostileRadius = 40.0f;
constexpr size_t kMaxNearbyHostiles = 24;

bool read_chr_transform(uintptr_t chr_ptr, lc::core::Vec3& out_pos, float& out_yaw) noexcept {
    uintptr_t p1 = 0;
    uintptr_t p2 = 0;
    if (!safe_read<uintptr_t>(chr_ptr + kChrPhysicsWrapper, p1) || !is_valid_user_ptr(p1) ||
        !safe_read<uintptr_t>(p1 + 0x28, p2) || !is_valid_user_ptr(p2)) {
        return false;
    }
    float xyz[3]{};
    if (!safe_read_bytes(p2 + 0x80, xyz, sizeof(xyz))) {
        return false;
    }
    out_pos.x = xyz[0];
    out_pos.y = xyz[1];
    out_pos.z = xyz[2];
    safe_read<float>(p2 + 0x74, out_yaw);
    return true;
}

std::string read_utf16_ascii(uintptr_t addr, size_t max_chars) {
    wchar_t wbuf[32]{};
    const size_t n = std::min(max_chars, static_cast<size_t>(31));
    if (!safe_read_bytes(addr, wbuf, n * sizeof(wchar_t))) {
        return {};
    }
    std::string out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const wchar_t ch = wbuf[i];
        if (ch == L'\0') {
            break;
        }
        if (ch >= 32 && ch < 127) {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

bool read_actor_snapshot(
    uintptr_t chr_ptr,
    const lc::core::Vec3& player_pos,
    lc::core::ActorSnapshot& out) {
    out = {};
    out.chr_ptr = chr_ptr;

    uintptr_t modules = 0;
    if (!safe_read<uintptr_t>(chr_ptr + kChrModules, modules) || !is_valid_user_ptr(modules)) {
        return false;
    }

    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }

    int32_t hp = 0;
    int32_t max_hp = 0;
    if (!safe_read<int32_t>(data_mod + kDataHp, hp) || !safe_read<int32_t>(data_mod + kDataMaxHp, max_hp)) {
        return false;
    }
    if (max_hp <= 0 || hp <= 0) {
        return false;
    }

    int32_t team_type = 0;
    if (!safe_read<int32_t>(chr_ptr + kChrTeamType, team_type)) {
        return false;
    }

    out.hp = hp;
    out.max_hp = max_hp;
    out.team_type = team_type;
    safe_read<uint32_t>(chr_ptr + kChrHandle, out.handle);
    safe_read<int32_t>(chr_ptr + kChrCharacterId, out.character_id);
    out.model_id = read_utf16_ascii(data_mod + kDataModelIdWStr, 4);

    int32_t bleed_raw = 0;
    int32_t frost_raw = 0;
    if (safe_read<int32_t>(data_mod + kDataBleed, bleed_raw)) {
        out.bleed_buildup = static_cast<float>(bleed_raw);
    }
    if (safe_read<int32_t>(data_mod + kDataFrost, frost_raw)) {
        out.frost_buildup = static_cast<float>(frost_raw);
    }

    if (read_chr_transform(chr_ptr, out.pos, out.yaw)) {
        out.distance = player_pos.distance_to(out.pos);
    }

    uintptr_t anim_time_mod = 0;
    if (safe_read<uintptr_t>(modules + kModAnimTime, anim_time_mod) && is_valid_user_ptr(anim_time_mod)) {
        safe_read<float>(anim_time_mod + kAnimTimeCur, out.anim_time);
        safe_read<float>(anim_time_mod + kAnimTimeMax, out.anim_max_time);
    }

    uintptr_t beh_mod = 0;
    if (safe_read<uintptr_t>(modules + kModBehavior, beh_mod) && is_valid_user_ptr(beh_mod)) {
        safe_read<float>(beh_mod + kBehaviorPlaySpeed, out.anim_speed);
        out.anim_name = read_utf16_ascii(beh_mod + kBehaviorAnimName, 20);
    }

    uintptr_t sa_mod = 0;
    if (safe_read<uintptr_t>(modules + kModSuperArmor, sa_mod) && is_valid_user_ptr(sa_mod)) {
        safe_read<float>(sa_mod + kSuperArmorPoise, out.poise);
        safe_read<float>(sa_mod + kSuperArmorMaxPoise, out.max_poise);
    }

    uintptr_t act_mod = 0;
    if (safe_read<uintptr_t>(modules + kModActionReq, act_mod) && is_valid_user_ptr(act_mod)) {
        safe_read<int32_t>(act_mod + kActionReqCurrentAnim, out.anim_id);
    }

    return true;
}

void scan_chr_set(
    uintptr_t chr_set_holder,
    uintptr_t player_ptr,
    uint32_t locked_handle,
    const lc::core::Vec3& player_pos,
    std::vector<uintptr_t>& seen,
    std::vector<lc::core::ActorSnapshot>& candidates,
    lc::core::WorldStateSnapshot& snap) {
    if (!is_valid_user_ptr(chr_set_holder)) {
        return;
    }

    uint32_t count = 0;
    uintptr_t array_base = 0;
    if (!safe_read<uint32_t>(chr_set_holder, count) ||
        !safe_read<uintptr_t>(chr_set_holder + 0x8, array_base)) {
        return;
    }
    if (!is_valid_user_ptr(array_base) || count == 0) {
        return;
    }

    const uint32_t safe_count = std::min(count, kMaxChrSetScan);
    for (uint32_t i = 0; i < safe_count; ++i) {
        uintptr_t chr_ptr = 0;
        if (!safe_read<uintptr_t>(array_base + static_cast<uintptr_t>(i) * kChrSetEntryStride, chr_ptr)) {
            continue;
        }
        if (!is_valid_user_ptr(chr_ptr) || chr_ptr == player_ptr) {
            continue;
        }
        if (std::find(seen.begin(), seen.end(), chr_ptr) != seen.end()) {
            continue;
        }
        seen.push_back(chr_ptr);
        ++snap.total_actors_scanned;

        lc::core::ActorSnapshot actor;
        if (!read_actor_snapshot(chr_ptr, player_pos, actor)) {
            continue;
        }
        if (!lc::core::is_hostile_team_type(actor.team_type)) {
            continue;
        }

        ++snap.hostile_count;
        actor.is_locked = (locked_handle != 0 && actor.handle == locked_handle);
        if (actor.is_locked) {
            snap.locked_target_ptr = actor.chr_ptr;
        }
        if (!snap.nearest_hostile.has_value() || actor.distance < snap.nearest_hostile->distance) {
            snap.nearest_hostile = actor;
        }
        if (actor.distance <= kNearbyHostileRadius || actor.team_type == 7 || actor.is_locked) {
            candidates.push_back(std::move(actor));
        }
    }
}

using ApplySpEffectFn = void(__fastcall*)(void* target_chr, int32_t sp_effect_id, void* source_chr);
using AddSoulsFn = int32_t(__fastcall*)(void* player_game_data, int32_t amount);

bool seh_call_apply_sp_effect(uintptr_t fn_addr, uintptr_t target_chr, int32_t sp_effect_id, uintptr_t source_chr) noexcept {
    __try {
        auto fn = reinterpret_cast<ApplySpEffectFn>(fn_addr);
        void* src = is_valid_user_ptr(source_chr) ? reinterpret_cast<void*>(source_chr) : reinterpret_cast<void*>(target_chr);
        fn(reinterpret_cast<void*>(target_chr), sp_effect_id, src);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_call_add_souls(uintptr_t fn_addr, uintptr_t pgd, int32_t amount) noexcept {
    __try {
        auto fn = reinterpret_cast<AddSoulsFn>(fn_addr);
        fn(reinterpret_cast<void*>(pgd), amount);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool str_contains_ci_local(const std::string& hay, const char* needle) noexcept {
    const size_t nlen = std::strlen(needle);
    if (nlen == 0 || hay.size() < nlen) return false;
    for (size_t i = 0; i + nlen <= hay.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < nlen; ++j) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) { ok = false; break; }
        }
        if (ok) return true;
    }
    return false;
}

bool chr_set_contains(uintptr_t chr_set_holder, uintptr_t target_chr) noexcept {
    if (!is_valid_user_ptr(chr_set_holder)) return false;
    uint32_t count = 0;
    uintptr_t array_base = 0;
    if (!safe_read<uint32_t>(chr_set_holder, count) ||
        !safe_read<uintptr_t>(chr_set_holder + 0x8, array_base) ||
        !is_valid_user_ptr(array_base) || count == 0) {
        return false;
    }
    const uint32_t safe_count = std::min(count, kMaxChrSetScan);
    for (uint32_t i = 0; i < safe_count; ++i) {
        uintptr_t p = 0;
        if (safe_read<uintptr_t>(array_base + static_cast<uintptr_t>(i) * kChrSetEntryStride, p) && p == target_chr) {
            return true;
        }
    }
    return false;
}

} // namespace

lc::core::WorldStateSnapshot read_world_state(const ResolvedAddresses& addrs) {
    lc::core::WorldStateSnapshot snap{};

    if (addrs.sprj_remo != 0) {
        uintptr_t sprj_remo = 0;
        if (safe_read<uintptr_t>(addrs.sprj_remo, sprj_remo) && is_valid_user_ptr(sprj_remo)) {
            int32_t remo_id = 0;
            if (safe_read<int32_t>(sprj_remo + kSprjRemoId, remo_id)) {
                snap.sprj_remo_id = remo_id;
                snap.is_cutscene = (remo_id > 0);
            }
        }
    }

    if (addrs.world_chr_man == 0) {
        return snap;
    }

    uintptr_t wcm = 0;
    if (!safe_read<uintptr_t>(addrs.world_chr_man, wcm) || !is_valid_user_ptr(wcm)) {
        return snap;
    }

    uintptr_t player_ptr = 0;
    if (!safe_read<uintptr_t>(wcm + kWcmPlayerIns, player_ptr) || !is_valid_user_ptr(player_ptr)) {
        return snap;
    }

    snap.in_world = true;
    snap.player.chr_ptr = player_ptr;

    uint32_t map_raw = 0;
    if (safe_read<uint32_t>(player_ptr + kChrMapId, map_raw)) {
        snap.map_id = lc::core::MapId::from_u32(map_raw);
    }
    safe_read<int32_t>(player_ptr + kChrTeamType, snap.player.team_type);
    read_chr_transform(player_ptr, snap.player.pos, snap.player.yaw);

    uintptr_t modules = 0;
    if (safe_read<uintptr_t>(player_ptr + kChrModules, modules) && is_valid_user_ptr(modules)) {
        uintptr_t flag_mod = 0;
        if (safe_read<uintptr_t>(modules + kModActionFlag, flag_mod) && is_valid_user_ptr(flag_mod)) {
            uint8_t flags = 0;
            if (safe_read<uint8_t>(flag_mod + kActionFlagByte, flags)) {
                snap.player.is_iframes = (flags & 0x02u) != 0;
                snap.player.is_parry = (flags & 0x04u) != 0;
            }
        }

        uintptr_t data_mod = 0;
        if (safe_read<uintptr_t>(modules + kModData, data_mod) && is_valid_user_ptr(data_mod)) {
            safe_read<int32_t>(data_mod + kDataHp, snap.player.hp);
            safe_read<int32_t>(data_mod + kDataMaxHp, snap.player.max_hp);
            safe_read<int32_t>(data_mod + kDataFp, snap.player.fp);
            safe_read<int32_t>(data_mod + kDataMaxFp, snap.player.max_fp);
            safe_read<int32_t>(data_mod + kDataStamina, snap.player.stamina);
            safe_read<int32_t>(data_mod + kDataMaxStamina, snap.player.max_stamina);
        }

        uintptr_t anim_time_mod = 0;
        if (safe_read<uintptr_t>(modules + kModAnimTime, anim_time_mod) && is_valid_user_ptr(anim_time_mod)) {
            safe_read<float>(anim_time_mod + kAnimTimeCur, snap.player.anim_time);
            safe_read<float>(anim_time_mod + kAnimTimeMax, snap.player.anim_max_time);
        }

        uintptr_t beh_mod = 0;
        if (safe_read<uintptr_t>(modules + kModBehavior, beh_mod) && is_valid_user_ptr(beh_mod)) {
            snap.player.anim_name = read_utf16_ascii(beh_mod + kBehaviorAnimName, 20);
        }

        uintptr_t act_mod = 0;
        if (safe_read<uintptr_t>(modules + kModActionReq, act_mod) && is_valid_user_ptr(act_mod)) {
            safe_read<int32_t>(act_mod + kActionReqCurrentAnim, snap.player.anim_id);
        }
    }

    // Player guard state (verified W_Guard / W_GuardDamage in refs/TGA-DS3)
    snap.player.is_guarding = str_contains_ci_local(snap.player.anim_name, "Guard");

    // Walk active SpEffect linked list on PlayerIns (+0x18 -> +0x18 -> +0x8, next +0x78, id +0x60)
    {
        uintptr_t p1 = 0;
        uintptr_t sp_mgr = 0;
        uintptr_t node = 0;
        if (safe_read<uintptr_t>(player_ptr + 0x18, p1) && is_valid_user_ptr(p1) &&
            safe_read<uintptr_t>(p1 + 0x18, sp_mgr) && is_valid_user_ptr(sp_mgr) &&
            safe_read<uintptr_t>(sp_mgr + 0x08, node)) {
            for (int n = 0; n < 48 && is_valid_user_ptr(node); ++n) {
                int32_t sid = 0;
                if (safe_read<int32_t>(node + 0x60, sid) && sid > 0) {
                    snap.player.active_speffects.push_back(sid);
                }
                uintptr_t next = 0;
                if (!safe_read<uintptr_t>(node + 0x78, next) || next == node) {
                    break;
                }
                node = next;
            }
        }
    }

    if (addrs.game_data_man != 0) {
        uintptr_t gdm = 0;
        if (safe_read<uintptr_t>(addrs.game_data_man, gdm) && is_valid_user_ptr(gdm)) {
            uint32_t cc = 0;
            if (safe_read<uint32_t>(gdm + kGdmClearCount, cc) && cc <= 99u) {
                snap.clear_count = static_cast<int32_t>(cc);
            }
            uintptr_t pgd = 0;
            if (safe_read<uintptr_t>(gdm + kGdmPlayerGameData, pgd) && is_valid_user_ptr(pgd)) {
                safe_read<int32_t>(pgd + kPgdSouls, snap.player.souls);
                safe_read<uint8_t>(pgd + kPgdEstusMax, snap.player.estus_max);
                safe_read<uint8_t>(pgd + kPgdAshenEstusMax, snap.player.ashen_estus_max);

                // Read character UTF-16LE name from PlayerGameData+0x88 (refs/TGA-DS3:1867, 144945)
                uint16_t name_w[17]{};
                if (safe_read_bytes(pgd + kPgdCharacterName, name_w, 16u * sizeof(uint16_t))) {
                    name_w[16] = 0;
                    int wlen = 0;
                    bool printable = true;
                    while (wlen < 16 && name_w[wlen] != 0) {
                        if (name_w[wlen] < 0x20u) {
                            printable = false;
                            break;
                        }
                        ++wlen;
                    }
                    if (printable && wlen > 0) {
                        char utf8_buf[96]{};
                        const int n = WideCharToMultiByte(
                            CP_UTF8, 0, reinterpret_cast<const wchar_t*>(name_w), wlen,
                            utf8_buf, static_cast<int>(sizeof(utf8_buf) - 1), nullptr, nullptr);
                        if (n > 0) {
                            utf8_buf[n] = '\0';
                            snap.player.character_name.assign(utf8_buf, static_cast<size_t>(n));
                        }
                    }
                }

                auto read_attr = [&](uintptr_t off, int32_t min_v, int32_t max_v, int32_t& dst) {
                    int32_t v = 0;
                    if (safe_read<int32_t>(pgd + off, v) && v >= min_v && v <= max_v) {
                        dst = v;
                    }
                };
                read_attr(kPgdSoulLevel, 1, 802, snap.player.attrs.soul_level);
                read_attr(kPgdVigor, 1, 99, snap.player.attrs.vigor);
                read_attr(kPgdAtt, 1, 99, snap.player.attrs.attunement);
                read_attr(kPgdEnd, 1, 99, snap.player.attrs.endurance);
                read_attr(kPgdVit, 1, 99, snap.player.attrs.vitality);
                read_attr(kPgdStr, 1, 99, snap.player.attrs.strength);
                read_attr(kPgdDex, 1, 99, snap.player.attrs.dexterity);
                read_attr(kPgdInt, 1, 99, snap.player.attrs.intelligence);
                read_attr(kPgdFth, 1, 99, snap.player.attrs.faith);
                read_attr(kPgdLck, 1, 99, snap.player.attrs.luck);

                // Equipped Right/Left weapon IDs & Ring 1..4 inline inside PlayerGameData (GameDataMan -> +0x10)
                int32_t left_slot = 0;
                int32_t right_slot = 0;
                safe_read<int32_t>(pgd + kPgdLeftWepSlot, left_slot);
                safe_read<int32_t>(pgd + kPgdRightWepSlot, right_slot);
                left_slot = std::clamp(left_slot, 0, 2);
                right_slot = std::clamp(right_slot, 0, 2);

                for (int s = 0; s < 3; ++s) {
                    safe_read<int32_t>(pgd + kPgdPrimaryLeftWep + static_cast<uintptr_t>(s) * 8, snap.player.left_weapons[s]);
                    safe_read<int32_t>(pgd + kPgdPrimaryRightWep + static_cast<uintptr_t>(s) * 8, snap.player.right_weapons[s]);
                }
                snap.player.right_hand_weapon_id = snap.player.right_weapons[right_slot];
                snap.player.left_hand_weapon_id = snap.player.left_weapons[left_slot];

                for (int r = 0; r < 4; ++r) {
                    safe_read<int32_t>(pgd + kPgdRing0 + static_cast<uintptr_t>(r) * 4, snap.player.rings[r]);
                }
                for (int a = 0; a < 4; ++a) {
                    safe_read<int32_t>(pgd + kPgdArmorHead + static_cast<uintptr_t>(a) * 4, snap.player.armor_ids[a]);
                }

                // Active attuned spell ID ([[GameDataMan]+0x10]+0x470 -> +0x88 slot idx -> +0x18 + idx*8)
                uintptr_t magic_data = 0;
                if (safe_read<uintptr_t>(pgd + kPgdEquipMagicDataPtr, magic_data) && is_valid_user_ptr(magic_data)) {
                    int32_t magic_slot = -1;
                    if (safe_read<int32_t>(magic_data + kEquipMagicSelectedSlot, magic_slot) &&
                        magic_slot >= 0 && magic_slot < 14) {
                        int32_t spell_id = -1;
                        if (safe_read<int32_t>(magic_data + kEquipMagicSlotsBase + static_cast<uintptr_t>(magic_slot) * 8, spell_id) &&
                            spell_id > 0) {
                            snap.player.active_spell_id = spell_id;
                        }
                    }
                }

                // Active quick-bar item ID & cross-checked inventory quantity
                int32_t q_slot = -1;
                if (safe_read<int32_t>(pgd + kPgdSelectedQuickItemSlot, q_slot) && q_slot >= 0 && q_slot < 10) {
                    int32_t raw_q = -1;
                    if (safe_read<int32_t>(pgd + kPgdQuickItemBase + static_cast<uintptr_t>(q_slot) * 4, raw_q) && raw_q > 0) {
                        snap.player.active_quick_item_id = raw_q & 0x0FFFFFFF;
                        int32_t inv_idx = -1;
                        int32_t tail_idx = 0;
                        uintptr_t inv_list = 0;
                        if (safe_read<int32_t>(pgd + kPgdEquipItemInvenIdxBase + static_cast<uintptr_t>(q_slot) * 8, inv_idx) &&
                            inv_idx >= 0 &&
                            safe_read<uintptr_t>(pgd + kPgdEquipInventoryListPtr, inv_list) &&
                            is_valid_user_ptr(inv_list)) {
                            safe_read<int32_t>(pgd + kPgdEquipInventoryTailIdx, tail_idx);
                            auto try_read_qty = [&](int32_t slot_idx) -> bool {
                                if (slot_idx < 0 || slot_idx >= 2048) return false;
                                const uintptr_t entry = inv_list + static_cast<uintptr_t>(slot_idx) * 0x10;
                                uint32_t entry_item_id = 0;
                                if (safe_read<uint32_t>(entry + 0x04, entry_item_id) &&
                                    entry_item_id == static_cast<uint32_t>(raw_q)) {
                                    int32_t qty = -1;
                                    if (safe_read<int32_t>(entry + 0x08, qty) && qty >= 0 && qty <= 999) {
                                        snap.player.active_quick_item_count = qty;
                                        return true;
                                    }
                                }
                                return false;
                            };
                            if (!try_read_qty(inv_idx - tail_idx)) {
                                (void)try_read_qty(inv_idx);
                            }
                        }
                    }
                }
            }
        }
    }

    // Player TalkID (PlayerIns -> +0x1F90 -> +0x08 -> +0x94, verified refs/TGA-DS3:26288)
    {
        uintptr_t talk_modules = 0;
        uintptr_t talk_mod = 0;
        if (safe_read<uintptr_t>(player_ptr + kChrModules, talk_modules) && is_valid_user_ptr(talk_modules) &&
            safe_read<uintptr_t>(talk_modules + kChrTalkModule, talk_mod) && is_valid_user_ptr(talk_mod)) {
            int32_t talk_id = 0;
            if (safe_read<int32_t>(talk_mod + kTalkModuleId, talk_id) && talk_id > 0) {
                snap.talk_id = talk_id;
            }
        }
    }

    // MenuMan (+0x1D50) and NewMenuSystem (+0x140) - binary-verified RVA 0x7634F0 / 0xB3D6C0
    if (addrs.menu_man != 0) {
        uintptr_t mm = 0;
        uint64_t val = 0;
        if (safe_read<uintptr_t>(addrs.menu_man, mm) && is_valid_user_ptr(mm) &&
            safe_read<uint64_t>(mm + kMenuManOpenPtr, val)) {
            snap.menu_man_open = (val != 0);
        }
    }
    if (addrs.new_menu_system != 0) {
        uintptr_t nms = 0;
        uint8_t val = 0;
        if (safe_read<uintptr_t>(addrs.new_menu_system, nms) && is_valid_user_ptr(nms) &&
            safe_read<uint8_t>(nms + kNewMenuOpenByte, val)) {
            snap.new_menu_open = (val != 0);
        }
    }
    snap.is_dialogue_open = (snap.talk_id > 0);
    snap.is_bonfire_resting = lc::core::is_bonfire_anim_id(snap.player.anim_id);

    // SprjFade real alpha / remain_time check (no anim_id == -1 gate)
    // Chain from refs/TGA-DS3:117640: SprjFade -> +0x8 -> +0x8 -> +0x0 -> +0x28 (layers stride 0xC0)
    if (addrs.sprj_fade != 0) {
        uintptr_t fade_mgr = 0;
        uintptr_t p1 = 0, p2 = 0, p3 = 0, layer_base = 0;
        if (safe_read<uintptr_t>(addrs.sprj_fade, fade_mgr) && is_valid_user_ptr(fade_mgr) &&
            safe_read<uintptr_t>(fade_mgr + 0x08, p1) && is_valid_user_ptr(p1) &&
            safe_read<uintptr_t>(p1 + 0x08, p2) && is_valid_user_ptr(p2) &&
            safe_read<uintptr_t>(p2 + 0x00, p3) && is_valid_user_ptr(p3) &&
            safe_read<uintptr_t>(p3 + 0x28, layer_base) && is_valid_user_ptr(layer_base)) {
            for (int l = 0; l < kFadeLayerCount; ++l) {
                const uintptr_t layer = layer_base + static_cast<uintptr_t>(l) * kFadeLayerStride;
                float alpha = 0.0f;
                float remain = 0.0f;
                safe_read<float>(layer + kFadeCurrentAlpha, alpha);
                safe_read<float>(layer + kFadeRemainTime, remain);
                if ((alpha > 0.15f && alpha <= 1.01f) || (remain > 0.01f && remain <= 30.0f)) {
                    snap.is_fading = true;
                    break;
                }
            }
        }
    }

    // LockTgtMan live target handle resolution (binary-verified RVA 0x8651B0 / 0x976AD0)
    const uint32_t locked_handle = read_locked_handle_live(addrs);

    snap.is_loading = (snap.player.max_hp <= 0 || !snap.map_id.is_valid());
    if (snap.is_loading) {
        return snap;
    }

    std::vector<uintptr_t> seen;
    seen.reserve(128);
    std::vector<lc::core::ActorSnapshot> candidates;
    candidates.reserve(32);

    uintptr_t chr_set_1 = 0;
    uintptr_t chr_set_2 = 0;
    if (safe_read<uintptr_t>(wcm + kWcmChrSet1, chr_set_1)) {
        scan_chr_set(chr_set_1, player_ptr, locked_handle, snap.player.pos, seen, candidates, snap);
    }
    if (safe_read<uintptr_t>(wcm + kWcmChrSet2, chr_set_2)) {
        scan_chr_set(chr_set_2, player_ptr, locked_handle, snap.player.pos, seen, candidates, snap);
    }

    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        if (a.team_type == 7 && b.team_type != 7) return true;
        if (b.team_type == 7 && a.team_type != 7) return false;
        return a.distance < b.distance;
    });
    if (candidates.size() > kMaxNearbyHostiles) {
        candidates.resize(kMaxNearbyHostiles);
    }
    snap.nearby_hostiles = std::move(candidates);

    return snap;
}

bool read_camera_object(uintptr_t cam_ptr, lc::core::CameraFrame& out_cam) noexcept {
    if (!is_valid_user_ptr(cam_ptr)) {
        return false;
    }
    float row0[4]{}, row1[4]{}, row2[4]{}, row3[4]{};
    float fov_y = 0.0f;
    float aspect = 0.0f;
    float near_clip = 0.1f;
    if (!safe_read_bytes(cam_ptr + kCamRowRight, row0, sizeof(row0)) ||
        !safe_read_bytes(cam_ptr + kCamRowUp, row1, sizeof(row1)) ||
        !safe_read_bytes(cam_ptr + kCamRowForward, row2, sizeof(row2)) ||
        !safe_read_bytes(cam_ptr + kCamRowPos, row3, sizeof(row3)) ||
        !safe_read<float>(cam_ptr + kCamFovY, fov_y) ||
        !safe_read<float>(cam_ptr + kCamAspect, aspect) ||
        !safe_read<float>(cam_ptr + kCamNearClip, near_clip)) {
        return false;
    }
    auto finite3 = [](const float v[4]) noexcept {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
    };
    auto len_sq3 = [](const float v[4]) noexcept {
        return v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    };
    if (!finite3(row0) || !finite3(row1) || !finite3(row2) || !finite3(row3) ||
        !std::isfinite(fov_y) || fov_y < 0.15f || fov_y > 2.6f) {
        return false;
    }
    const float l0 = len_sq3(row0);
    const float l1 = len_sq3(row1);
    const float l2 = len_sq3(row2);
    if (l0 < 0.5f || l0 > 1.5f || l1 < 0.5f || l1 > 1.5f || l2 < 0.5f || l2 > 1.5f) {
        return false;
    }
    out_cam.right = {row0[0], row0[1], row0[2]};
    out_cam.up = {row1[0], row1[1], row1[2]};
    out_cam.forward = {row2[0], row2[1], row2[2]};
    out_cam.pos = {row3[0], row3[1], row3[2]};
    out_cam.fov_y_rad = fov_y;
    out_cam.aspect = (std::isfinite(aspect) && aspect > 0.25f && aspect < 4.5f) ? aspect : (16.0f / 9.0f);
    out_cam.near_clip = (std::isfinite(near_clip) && near_clip > 0.001f && near_clip < 10.0f) ? near_clip : 0.1f;
    out_cam.valid = true;
    return true;
}

bool read_active_camera(const ResolvedAddresses& addrs, lc::core::CameraFrame& out_cam) noexcept {
    out_cam = {};
    if (addrs.field_area == 0) {
        return false;
    }
    uintptr_t fa = 0;
    if (!safe_read<uintptr_t>(addrs.field_area, fa) || !is_valid_user_ptr(fa)) {
        return false;
    }
    // Primary: [[FieldArea]+0x18]+0x10 (GameRend -> SprjPersCam*)
    uintptr_t game_rend = 0;
    uintptr_t pers_cam = 0;
    if (safe_read<uintptr_t>(fa + kFaGameRend, game_rend) && is_valid_user_ptr(game_rend) &&
        safe_read<uintptr_t>(game_rend + kGameRendPersCam, pers_cam) &&
        read_camera_object(pers_cam, out_cam)) {
        return true;
    }
    // Fallback: [[FieldArea]+0x28]+0x60 (CSGameCamera -> ChrCam*)
    uintptr_t game_cam = 0;
    uintptr_t chr_cam = 0;
    if (safe_read<uintptr_t>(fa + kFaGameCamera, game_cam) && is_valid_user_ptr(game_cam) &&
        safe_read<uintptr_t>(game_cam + kGameCamChrCam, chr_cam) &&
        read_camera_object(chr_cam, out_cam)) {
        return true;
    }
    return false;
}

bool read_player_world_pos_live(const ResolvedAddresses& addrs, lc::core::Vec3& out_pos) noexcept {
    if (addrs.world_chr_man == 0) {
        return false;
    }
    uintptr_t wcm = 0;
    uintptr_t player_ptr = 0;
    if (!safe_read<uintptr_t>(addrs.world_chr_man, wcm) || !is_valid_user_ptr(wcm) ||
        !safe_read<uintptr_t>(wcm + kWcmPlayerIns, player_ptr) || !is_valid_user_ptr(player_ptr)) {
        return false;
    }
    float yaw = 0.0f;
    return read_chr_transform(player_ptr, out_pos, yaw);
}

uint32_t read_locked_handle_live(const ResolvedAddresses& addrs) noexcept {
    if (addrs.lock_tgt_man == 0) {
        return 0;
    }
    uintptr_t ltm = 0;
    uint8_t lock_flag = 0;
    if (!safe_read<uintptr_t>(addrs.lock_tgt_man, ltm) || !is_valid_user_ptr(ltm) ||
        !safe_read<uint8_t>(ltm + kLtmIsLocked, lock_flag) || lock_flag == 0) {
        return 0;
    }
    uintptr_t node = 0;
    if (!safe_read<uintptr_t>(ltm + kLtmHeadNode, node)) {
        return 0;
    }
    for (int n = 0; n < 64 && is_valid_user_ptr(node); ++n) {
        uint8_t nflags = 0;
        if (safe_read<uint8_t>(node + kLtmNodeFlags, nflags) && (nflags & 0x20u) != 0) {
            uintptr_t tgt_obj = 0;
            if (safe_read<uintptr_t>(node + kLtmNodeTgtObj, tgt_obj) && is_valid_user_ptr(tgt_obj)) {
                uint32_t h = 0;
                if (safe_read<uint32_t>(tgt_obj + kLtmTgtObjHandle, h) && h != 0) {
                    return h;
                }
            }
        }
        uintptr_t next = 0;
        if (!safe_read<uintptr_t>(node + kLtmNodeNext, next) || next == node) {
            break;
        }
        node = next;
    }
    return 0;
}

void read_live_actor_states(
    const ResolvedAddresses& addrs,
    const std::vector<uintptr_t>& requested_ptrs,
    std::unordered_map<uintptr_t, LiveActorState>& out_states,
    bool allow_zero_hp) noexcept {
    out_states.clear();
    if (addrs.world_chr_man == 0 || requested_ptrs.empty()) {
        return;
    }
    uintptr_t wcm = 0;
    if (!safe_read<uintptr_t>(addrs.world_chr_man, wcm) || !is_valid_user_ptr(wcm)) {
        return;
    }

    // Collect live ChrSet1 / ChrSet2 pointers in one single pass (UAF-safe on Present thread)
    thread_local std::unordered_set<uintptr_t> live_set;
    if (live_set.bucket_count() < 128) {
        live_set.reserve(128);
    }
    live_set.clear();
    auto collect_set = [&](uintptr_t chr_set_holder) {
        if (!is_valid_user_ptr(chr_set_holder)) return;
        uint32_t count = 0;
        uintptr_t array_base = 0;
        if (!safe_read<uint32_t>(chr_set_holder, count) ||
            !safe_read<uintptr_t>(chr_set_holder + 0x8, array_base) ||
            !is_valid_user_ptr(array_base) || count == 0) {
            return;
        }
        const uint32_t safe_count = std::min(count, kMaxChrSetScan);
        for (uint32_t i = 0; i < safe_count; ++i) {
            uintptr_t p = 0;
            if (safe_read<uintptr_t>(array_base + static_cast<uintptr_t>(i) * kChrSetEntryStride, p) &&
                is_valid_user_ptr(p)) {
                live_set.insert(p);
            }
        }
    };

    uintptr_t set1 = 0;
    uintptr_t set2 = 0;
    if (safe_read<uintptr_t>(wcm + kWcmChrSet1, set1)) collect_set(set1);
    if (safe_read<uintptr_t>(wcm + kWcmChrSet2, set2)) collect_set(set2);

    for (uintptr_t chr_ptr : requested_ptrs) {
        if (live_set.find(chr_ptr) == live_set.end()) {
            continue;
        }
        uintptr_t vtbl = 0;
        int32_t hp = 0;
        int32_t max_hp = 0;
        if (!safe_read<uintptr_t>(chr_ptr, vtbl) || !is_valid_user_ptr(vtbl) ||
            !read_enemy_hp(chr_ptr, hp, max_hp) || max_hp <= 0) {
            continue;
        }
        if (allow_zero_hp ? (hp < 0) : (hp <= 0)) {
            continue;
        }
        lc::core::Vec3 pos{};
        float yaw = 0.0f;
        if (read_chr_transform(chr_ptr, pos, yaw) &&
            std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z)) {
            out_states.emplace(chr_ptr, LiveActorState{pos, hp, max_hp});
        }
    }
}

bool is_actor_alive_in_world(const ResolvedAddresses& addrs, uintptr_t chr_ptr, bool allow_zero_hp) noexcept {
    if (addrs.world_chr_man == 0 || !is_valid_user_ptr(chr_ptr)) {
        return false;
    }
    uintptr_t wcm = 0;
    if (!safe_read<uintptr_t>(addrs.world_chr_man, wcm) || !is_valid_user_ptr(wcm)) {
        return false;
    }
    uintptr_t player_ptr = 0;
    if (!safe_read<uintptr_t>(wcm + kWcmPlayerIns, player_ptr) || !is_valid_user_ptr(player_ptr)) {
        return false;
    }
    bool in_set = (chr_ptr == player_ptr);
    if (!in_set) {
        uintptr_t set1 = 0;
        uintptr_t set2 = 0;
        if (safe_read<uintptr_t>(wcm + kWcmChrSet1, set1) && chr_set_contains(set1, chr_ptr)) {
            in_set = true;
        } else if (safe_read<uintptr_t>(wcm + kWcmChrSet2, set2) && chr_set_contains(set2, chr_ptr)) {
            in_set = true;
        }
    }
    if (!in_set) {
        return false;
    }
    // Validate vtable + readable HP (allow hp == 0 only for dying telegraph VFX such as Ember 3290)
    uintptr_t vtbl = 0;
    int32_t hp = 0;
    int32_t max_hp = 0;
    if (!safe_read<uintptr_t>(chr_ptr, vtbl) || !is_valid_user_ptr(vtbl) ||
        !read_enemy_hp(chr_ptr, hp, max_hp) || max_hp <= 0) {
        return false;
    }
    return allow_zero_hp ? (hp >= 0) : (hp > 0);
}

bool invoke_apply_sp_effect(
    const ResolvedAddresses& addrs,
    uintptr_t target_chr,
    int32_t sp_effect_id,
    uintptr_t source_chr) {
    if (addrs.apply_sp_effect == 0 || !is_valid_user_ptr(target_chr) || sp_effect_id <= 0) {
        return false;
    }
    const bool allow_zero_hp = (sp_effect_id == 3290); // Volatile / Unstable Ash telegraph ember on dying actors
    if (!is_actor_alive_in_world(addrs, target_chr, allow_zero_hp)) {
        return false;
    }
    const uintptr_t safe_src = is_actor_alive_in_world(addrs, source_chr, false) ? source_chr : target_chr;
    return seh_call_apply_sp_effect(addrs.apply_sp_effect, target_chr, sp_effect_id, safe_src);
}

bool invoke_add_souls(const ResolvedAddresses& addrs, int32_t amount) {
    if (addrs.add_souls == 0 || addrs.game_data_man == 0 || amount <= 0) {
        return false;
    }
    uintptr_t gdm = 0;
    uintptr_t pgd = 0;
    if (!safe_read<uintptr_t>(addrs.game_data_man, gdm) || !is_valid_user_ptr(gdm) ||
        !safe_read<uintptr_t>(gdm + kGdmPlayerGameData, pgd) || !is_valid_user_ptr(pgd)) {
        return false;
    }
    return seh_call_add_souls(addrs.add_souls, pgd, amount);
}

bool read_enemy_hp(uintptr_t chr_ptr, int32_t& out_hp, int32_t& out_max_hp) noexcept {
    if (!is_valid_user_ptr(chr_ptr)) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(chr_ptr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    return safe_read<int32_t>(data_mod + kDataHp, out_hp) &&
           safe_read<int32_t>(data_mod + kDataMaxHp, out_max_hp);
}

bool write_enemy_hp_boost(uintptr_t chr_ptr, int32_t new_max_hp, int32_t new_hp) noexcept {
    if (!is_valid_user_ptr(chr_ptr) || new_max_hp <= 0) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(chr_ptr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    return safe_write<int32_t>(data_mod + kDataBaseMaxHp, new_max_hp) &&
           safe_write<int32_t>(data_mod + kDataMaxHp, new_max_hp) &&
           safe_write<int32_t>(data_mod + kDataHp, new_hp);
}

bool write_enemy_hp_only(uintptr_t chr_ptr, int32_t new_hp) noexcept {
    if (!is_valid_user_ptr(chr_ptr)) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(chr_ptr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    int32_t max_hp = 0;
    if (!safe_read<int32_t>(data_mod + kDataMaxHp, max_hp) || max_hp <= 0) {
        return false;
    }
    const int32_t clamped = std::clamp(new_hp, 1, max_hp);
    return safe_write<int32_t>(data_mod + kDataHp, clamped);
}

bool kill_enemy_for_test(uintptr_t chr_ptr) noexcept {
    if (!is_valid_user_ptr(chr_ptr)) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(chr_ptr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    const int32_t zero = 0;
    return safe_write<int32_t>(data_mod + kDataHp, zero);
}

bool write_enemy_anim_speed(uintptr_t chr_ptr, float speed) noexcept {
    if (!is_valid_user_ptr(chr_ptr)) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t beh_mod = 0;
    if (!safe_read<uintptr_t>(chr_ptr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModBehavior, beh_mod) || !is_valid_user_ptr(beh_mod)) {
        return false;
    }
    const float clamped = std::clamp(speed, 0.58f, 1.65f);
    return safe_write<float>(beh_mod + kBehaviorPlaySpeed, clamped);
}

bool write_enemy_team_type(uintptr_t chr_ptr, int32_t new_team_type) noexcept {
    if (!is_valid_user_ptr(chr_ptr)) {
        return false;
    }
    int32_t cur_team = 0;
    if (!safe_read<int32_t>(chr_ptr + kChrTeamType, cur_team) ||
        !lc::core::is_hostile_team_type(cur_team) || cur_team == 7) {
        return false; // Never alter friendly/neutral NPCs or bosses
    }
    return safe_write<int32_t>(chr_ptr + kChrTeamType, new_team_type);
}

bool write_player_fp_drain(uintptr_t player_chr, int32_t amount) noexcept {
    if (!is_valid_user_ptr(player_chr) || amount <= 0) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(player_chr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    int32_t cur = 0;
    if (!safe_read<int32_t>(data_mod + kDataFp, cur)) {
        return false;
    }
    const int32_t next = std::max(0, cur - amount);
    return safe_write<int32_t>(data_mod + kDataFp, next);
}

bool write_player_fp_restore(uintptr_t player_chr, int32_t amount) noexcept {
    if (!is_valid_user_ptr(player_chr) || amount <= 0) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(player_chr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    int32_t cur = 0;
    int32_t max_fp = 0;
    if (!safe_read<int32_t>(data_mod + kDataFp, cur) ||
        !safe_read<int32_t>(data_mod + kDataMaxFp, max_fp) || max_fp <= 0) {
        return false;
    }
    const int32_t next = std::clamp(cur + amount, 0, max_fp);
    return safe_write<int32_t>(data_mod + kDataFp, next);
}

bool read_player_status_gauge(uintptr_t player_chr, bool is_frost, int32_t& out_cur, int32_t& out_max) noexcept {
    out_cur = 0;
    out_max = 0;
    if (!is_valid_user_ptr(player_chr)) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(player_chr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    const uintptr_t cur_off = is_frost ? kDataFrost : kDataBleed;
    const uintptr_t max_off = is_frost ? kDataFrostMax : kDataBleedMax;
    int32_t cur = 0;
    int32_t max_res = 0;
    if (!safe_read<int32_t>(data_mod + cur_off, cur) ||
        !safe_read<int32_t>(data_mod + max_off, max_res) ||
        max_res <= 0 || max_res > 2000) {
        return false;
    }
    out_cur = cur;
    out_max = max_res;
    return true;
}

bool write_player_status_buildup(uintptr_t player_chr, bool is_frost, float delta) noexcept {
    if (!is_valid_user_ptr(player_chr) || delta <= 0.0f) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(player_chr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    const uintptr_t off = is_frost ? kDataFrost : kDataBleed;
    const uintptr_t max_off = is_frost ? kDataFrostMax : kDataBleedMax;
    // DS3 Bleed/Frost gauges (0x1E8/0x1F0 cur, 0x1FC/0x204 max) decrement from max toward 0 on buildup.
    int32_t cur = 0;
    int32_t max_res = 0;
    if (!safe_read<int32_t>(data_mod + off, cur) ||
        !safe_read<int32_t>(data_mod + max_off, max_res) ||
        max_res <= 0 || max_res > 2000 || cur < 0 || cur > max_res) {
        return false;
    }
    const int32_t sub = static_cast<int32_t>(std::lround(delta));
    const int32_t next = std::clamp(cur - sub, 0, max_res);
    return safe_write<int32_t>(data_mod + off, next);
}

bool write_enemy_yaw(uintptr_t chr_ptr, float yaw) noexcept {
    if (!is_valid_user_ptr(chr_ptr)) {
        return false;
    }
    uintptr_t p1 = 0;
    uintptr_t p2 = 0;
    if (!safe_read<uintptr_t>(chr_ptr + kChrPhysicsWrapper, p1) || !is_valid_user_ptr(p1) ||
        !safe_read<uintptr_t>(p1 + 0x28, p2) || !is_valid_user_ptr(p2)) {
        return false;
    }
    return safe_write<float>(p2 + 0x74, yaw);
}

bool write_player_stamina_burst(uintptr_t player_chr, int32_t amount) noexcept {
    if (!is_valid_user_ptr(player_chr) || amount <= 0) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(player_chr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    int32_t cur = 0;
    int32_t max_st = 0;
    if (!safe_read<int32_t>(data_mod + kDataStamina, cur) ||
        !safe_read<int32_t>(data_mod + kDataMaxStamina, max_st) || max_st <= 0) {
        return false;
    }
    const int32_t next = std::clamp(cur + amount, 0, max_st);
    return safe_write<int32_t>(data_mod + kDataStamina, next);
}

bool write_player_stamina_drain(uintptr_t player_chr, int32_t amount) noexcept {
    if (!is_valid_user_ptr(player_chr) || amount <= 0) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(player_chr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    int32_t cur = 0;
    if (!safe_read<int32_t>(data_mod + kDataStamina, cur)) {
        return false;
    }
    const int32_t next = std::max(0, cur - amount);
    return safe_write<int32_t>(data_mod + kDataStamina, next);
}

bool write_player_hp_heal(uintptr_t player_chr, int32_t amount) noexcept {
    if (!is_valid_user_ptr(player_chr) || amount <= 0) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(player_chr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    int32_t cur = 0;
    int32_t max_hp = 0;
    if (!safe_read<int32_t>(data_mod + kDataHp, cur) ||
        !safe_read<int32_t>(data_mod + kDataMaxHp, max_hp) || cur <= 0 || max_hp <= 0) {
        return false;
    }
    const int32_t next = std::clamp(cur + amount, 1, max_hp);
    return safe_write<int32_t>(data_mod + kDataHp, next);
}

bool apply_blast_damage_safe(
    uintptr_t chr_ptr,
    int32_t team_type,
    bool is_player,
    int32_t damage,
    int32_t& out_actual_damage,
    int32_t min_hp) noexcept {
    out_actual_damage = 0;
    if (!is_valid_user_ptr(chr_ptr) || damage <= 0) {
        return false;
    }
    // Zero-tolerance friendly/neutral NPC protection
    if (!is_player && !lc::core::is_hostile_team_type(team_type)) {
        return false;
    }
    uintptr_t modules = 0;
    uintptr_t data_mod = 0;
    if (!safe_read<uintptr_t>(chr_ptr + kChrModules, modules) || !is_valid_user_ptr(modules) ||
        !safe_read<uintptr_t>(modules + kModData, data_mod) || !is_valid_user_ptr(data_mod)) {
        return false;
    }
    int32_t cur_hp = 0;
    if (!safe_read<int32_t>(data_mod + kDataHp, cur_hp) || cur_hp <= 0) {
        return false;
    }
    // Verify live team_type from memory as well for non-player targets
    if (!is_player) {
        int32_t live_team = 0;
        if (!safe_read<int32_t>(chr_ptr + kChrTeamType, live_team) ||
            !lc::core::is_hostile_team_type(live_team)) {
            return false;
        }
    }
    const int32_t floor_hp = std::clamp(min_hp, 0, cur_hp);
    const int32_t next_hp = std::max(floor_hp, cur_hp - damage);
    if (!safe_write<int32_t>(data_mod + kDataHp, next_hp)) {
        return false;
    }
    out_actual_damage = cur_hp - next_hp;
    return true;
}

} // namespace lc::hook
