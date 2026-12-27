#include "lc/core/localization.hpp"
#include "lc/core/director.hpp"
#include "lc/core/nemesis.hpp"

namespace lc::core {

namespace {

// Strict lookup of the 28 real DS3 Base + Ashes of Ariandel + The Ringed City bosses.
// Checks exact NpcParamID first so non-boss actors sharing a model ID (e.g. Grand Archives
// Crystal Sage 132100, High Wall/Lothric Wyverns 314110..314130, Ringed City Dragonslayer
// Armour 316010, Demon Prince dummy/orbs, Ravenous Crystal Lizards 310xxx) are excluded.
const char* lookup_named_boss(const std::string& model_id, int32_t character_id) noexcept {
    if (character_id > 0) {
        switch (character_id) {
            case 21300: return "Champion's Gravetender";
            case 21800: return "Halflight, Spear of the Church";
            case 132000:
            case 132010: return "Crystal Sage";
            case 209000:
            case 209010: return "Oceiros, the Consumed King";
            case 224000:
            case 224001: return "Vordt of the Boreal Valley";
            case 304000:
            case 304001:
            case 304002:
            case 304005:
            case 304010: return "Abyss Watchers";
            case 305000: return "Old Demon King";
            case 314000:
            case 314010:
            case 314100: return "Ancient Wyvern";
            case 316000: return "Dragonslayer Armour";
            case 501000: return "Nameless King";
            case 502001: return "Demon in Pain";
            case 502002: return "Demon from Below";
            case 503000: return "King of the Storm";
            case 511000:
            case 512000: return "Iudex Gundyr";
            case 511100: return "Champion Gundyr";
            case 514000:
            case 514010: return "Pontiff Sulyvahn";
            case 515000: return "Aldrich, Devourer of Gods";
            case 516000: return "High Lord Wolnir";
            case 518000:
            case 518001: return "Curse-Rotted Greatwood";
            case 522000: return "Deacons of the Deep";
            case 525000:
            case 525001: return "Lorian, Elder Prince";
            case 525100: return "Lothric, Younger Prince";
            case 526000: return "Yhorm the Giant";
            case 527000: return "Dancer of the Boreal Valley";
            case 528000: return "Soul of Cinder";
            // Ashes of Ariandel
            case 601000:
            case 601001: return "Father Ariandel";
            case 602000:
            case 602001: return "Sister Friede";
            case 603000:
            case 603001: return "Champion's Gravetender & Greatwolf";
            // The Ringed City
            case 620000:
            case 620001:
            case 620100: return "Slave Knight Gael";
            case 621100: return "Darkeater Midir";
            default: break;
        }
        return nullptr;
    }

    // Fallback by model_id only when character_id is unavailable (<= 0)
    if (model_id == "5110" || model_id == "5120") return "Iudex Gundyr";
    if (model_id == "2240") return "Vordt of the Boreal Valley";
    if (model_id == "5180") return "Curse-Rotted Greatwood";
    if (model_id == "1320") return "Crystal Sage";
    if (model_id == "5220") return "Deacons of the Deep";
    if (model_id == "3040") return "Abyss Watchers";
    if (model_id == "5160") return "High Lord Wolnir";
    if (model_id == "3050") return "Old Demon King";
    if (model_id == "5140") return "Pontiff Sulyvahn";
    if (model_id == "5260") return "Yhorm the Giant";
    if (model_id == "5150") return "Aldrich, Devourer of Gods";
    if (model_id == "5270") return "Dancer of the Boreal Valley";
    if (model_id == "3160") return "Dragonslayer Armour";
    if (model_id == "2090") return "Oceiros, the Consumed King";
    if (model_id == "3140") return "Ancient Wyvern";
    if (model_id == "5030") return "King of the Storm";
    if (model_id == "5010") return "Nameless King";
    if (model_id == "5250") return "Lorian, Elder Prince";
    if (model_id == "5280") return "Soul of Cinder";
    if (model_id == "6030") return "Champion's Gravetender & Greatwolf";
    if (model_id == "6020") return "Sister Friede";
    if (model_id == "6010") return "Father Ariandel";
    if (model_id == "5020") return "Demon Prince";
    if (model_id == "6211") return "Darkeater Midir";
    if (model_id == "6200" || model_id == "6201") return "Slave Knight Gael";
    return nullptr;
}

} // namespace

bool is_named_boss(const std::string& model_id, int32_t character_id) noexcept {
    return lookup_named_boss(model_id, character_id) != nullptr;
}

std::string localized_boss_name(const std::string& model_id, int32_t character_id, const std::string& /*lang*/) {
    const char* name = lookup_named_boss(model_id, character_id);
    return name ? std::string(name) : std::string("Boss");
}

std::string localized_tag_name(AdaptationTag tag, const std::string& /*lang*/) {
    switch (tag) {
        case AdaptationTag::RollCatch: return "Roll-Catching";
        case AdaptationTag::AntiParry: return "Anti-Parry";
        case AdaptationTag::AntiShield: return "Guard Break";
        case AdaptationTag::AntiBackstab: return "Anti-Backstab";
        case AdaptationTag::EstusPunish: return "Estus Punish";
        case AdaptationTag::RangedGapClose: return "Gap Closing";
        case AdaptationTag::AntiCaster: return "Anti-Caster";
        case AdaptationTag::AntiThrowables: return "Anti-Throwables";
        case AdaptationTag::ResistPhysical: return "Physical Resistance";
        case AdaptationTag::ResistFire: return "Fire Resistance";
        case AdaptationTag::ResistLightning: return "Lightning Resistance";
        case AdaptationTag::ResistDark: return "Dark Resistance";
        case AdaptationTag::ResistMagic: return "Magic Resistance";
        case AdaptationTag::ResistBleed: return "Bleed Resistance";
        case AdaptationTag::ResistFrost: return "Frost Resistance";
    }
    return "Adaptation";
}

std::string format_boss_adaptation_banner(
    const std::string& boss_name,
    const std::vector<AdaptationTag>& tags,
    const std::string& lang) {
    if (tags.empty()) {
        return {};
    }
    std::string out = boss_name + " adapted: ";
    const size_t limit = tags.size() < 4 ? tags.size() : 4;
    for (size_t i = 0; i < limit; ++i) {
        if (i > 0) {
            out += " \xC2\xB7 "; // UTF-8 middle dot '·'
        }
        out += localized_tag_name(tags[i], lang);
    }
    return out;
}

std::string localized_trait_name(NemesisTrait trait, const std::string& /*lang*/) {
    switch (trait) {
        case NemesisTrait::Unbreakable: return "Unbreakable";
        case NemesisTrait::Hunter: return "Hunter";
        case NemesisTrait::Bloodthirsty: return "Bloodthirsty";
        case NemesisTrait::Elemental: return "Elemental";
        case NemesisTrait::Relentless: return "Relentless";
    }
    return "Cursed";
}

std::string format_nemesis_risen_banner(const NemesisRecord& rec, const std::string& /*lang*/) {
    return "BLOODSWORN RISEN: " + rec.display_name + " \xE2\x80\x94 " + rec.title +
           " [Rank " + std::to_string(rec.rank) + "]";
}

std::string format_nemesis_revenge_banner(const NemesisRecord& rec, int32_t bonus_souls, const std::string& /*lang*/) {
    return "VENGEANCE CLAIMED: " + rec.display_name + " (+" + std::to_string(bonus_souls) + " souls)";
}

std::string localized_eclipse_name(EclipseType type, const std::string& /*lang*/) {
    switch (type) {
        case EclipseType::BloodMoon: return "Blood Moon";
        case EclipseType::UnstableAsh: return "Unstable Ash";
        case EclipseType::ShadowHunt: return "Shadow Hunt";
        case EclipseType::None:
        default: return "None";
    }
}

std::string format_eclipse_banner(EclipseType type, const std::string& lang) {
    if (type == EclipseType::None) {
        return {};
    }
    const std::string name = localized_eclipse_name(type, lang);
    switch (type) {
        case EclipseType::BloodMoon:
            return "ECLIPSE: " + name + " \xE2\x80\x94 Enemies +12% speed, melee lifesteal active";
        case EclipseType::UnstableAsh:
            return "ECLIPSE: " + name + " \xE2\x80\x94 Fallen foes detonate after 2.0s";
        case EclipseType::ShadowHunt:
            return "ECLIPSE: " + name + " \xE2\x80\x94 2x souls and stamina surge on kills";
        case EclipseType::None:
        default:
            return {};
    }
}

std::string localized_cursed_surge_name(const std::string& /*lang*/) {
    return "Cursed Surge";
}

std::string format_bloodsworn_hunt_banner(const NemesisRecord& rec) {
    return "INVADED BY BLOODSWORN " + rec.display_name + " [R" + std::to_string(rec.rank) + "]";
}

std::string format_bloodsworn_invaded_title(const NemesisRecord& rec) {
    return "INVADED BY BLOODSWORN " + rec.display_name + " [R" + std::to_string(rec.rank) + "]";
}

std::string format_bloodsworn_banner_subtext(const NemesisRecord& rec) {
    std::string out;
    if (rec.is_spellblade) {
        const char* el = "Fire";
        switch (rec.spellblade_element) {
            case DamageType::Magic:     el = "Magic"; break;
            case DamageType::Lightning: el = "Lightning"; break;
            case DamageType::Dark:      el = "Dark"; break;
            case DamageType::Fire:
            default:                    el = "Fire"; break;
        }
        out = std::string("Spellblade (") + el + ")";
    } else if (!rec.traits.empty()) {
        out = localized_trait_name(rec.traits.front(), "en");
    } else {
        out = "Vanguard";
    }
    if (!rec.affixes.empty()) {
        out += " \xC2\xB7 ";
        out += format_affix_list(rec.affixes, "en");
    }
    return out;
}

std::string format_bloodsworn_vanquished_title(int32_t rank) {
    return "BLOODSWORN VANQUISHED [R" + std::to_string(rank) + "]";
}

std::string format_bloodsworn_buffs_toast(int32_t rank, const std::vector<std::string>& buff_names) {
    std::string out = "Bloodsworn Slain [R" + std::to_string(rank) + "] \xE2\x80\x94 Gained: ";
    for (size_t i = 0; i < buff_names.size(); ++i) {
        if (i > 0) out += " + ";
        out += buff_names[i];
    }
    return out;
}

std::string ellipsize_text(const std::string& s, size_t max_chars) {
    if (max_chars < 4u) {
        return s;
    }
    size_t codepoints = 0;
    size_t keep_byte_end = 0;
    const size_t keep_limit = max_chars - 3u;
    for (size_t i = 0; i < s.size(); ++i) {
        const auto b = static_cast<unsigned char>(s[i]);
        if ((b & 0xC0u) != 0x80u) {
            if (codepoints == keep_limit) {
                keep_byte_end = i;
            }
            ++codepoints;
        }
    }
    if (codepoints <= max_chars) {
        return s;
    }
    return s.substr(0, keep_byte_end) + "...";
}

void BannerQueue::push(BannerEntry entry, uint64_t now_ms) {
    if (entry.text.empty() || entry.duration_ms == 0) {
        return;
    }
    // Prune already-expired front entry before appending
    (void)active(now_ms);
    if (queue_.empty()) {
        entry.start_ms = now_ms;
    } else {
        entry.start_ms = 0; // Stamped when promoted to front
    }
    if (queue_.size() >= kMaxCapacity) {
        queue_.pop_back();
    }
    queue_.push_back(std::move(entry));
}

BannerEntry BannerQueue::active(uint64_t now_ms) {
    while (!queue_.empty()) {
        auto& front = queue_.front();
        if (front.start_ms == 0) {
            front.start_ms = now_ms;
        }
        if (now_ms >= front.start_ms && (now_ms - front.start_ms) >= front.duration_ms) {
            queue_.pop_front();
            continue;
        }
        return front;
    }
    return {};
}

void BannerQueue::clear() {
    queue_.clear();
}

} // namespace lc::core
