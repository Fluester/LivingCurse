#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace lc::core {

enum class CoreBannerStyle : uint8_t {
    Standard = 0,
    BloodswornInvader = 1,
    BuffGained = 2
};

struct BannerEntry {
    std::string text;
    std::string subtext;
    uint64_t start_ms = 0;
    uint64_t duration_ms = 0;
    CoreBannerStyle style = CoreBannerStyle::Standard;
};

std::string ellipsize_text(const std::string& s, size_t max_chars);

// FIFO banner queue (capacity 4) so simultaneous events never overwrite each other.
class BannerQueue {
public:
    static constexpr size_t kMaxCapacity = 4u;

    void push(BannerEntry entry, uint64_t now_ms);
    BannerEntry active(uint64_t now_ms);
    void clear();
    size_t size() const noexcept { return queue_.size(); }

private:
    std::deque<BannerEntry> queue_;
};

enum class NemesisTrait : int32_t;
struct NemesisRecord;
enum class EclipseType : int32_t;

enum class AdaptationTag {
    RollCatch,
    AntiParry,
    AntiShield,
    AntiBackstab,
    EstusPunish,
    RangedGapClose,
    AntiCaster,
    AntiThrowables,
    ResistPhysical,
    ResistFire,
    ResistLightning,
    ResistDark,
    ResistMagic,
    ResistBleed,
    ResistFrost
};

bool is_named_boss(const std::string& model_id, int32_t character_id) noexcept;
std::string localized_boss_name(const std::string& model_id, int32_t character_id, const std::string& lang);
std::string localized_tag_name(AdaptationTag tag, const std::string& lang);
std::string format_boss_adaptation_banner(
    const std::string& boss_name,
    const std::vector<AdaptationTag>& tags,
    const std::string& lang);

std::string localized_trait_name(NemesisTrait trait, const std::string& lang);
std::string format_nemesis_risen_banner(const NemesisRecord& rec, const std::string& lang);
std::string format_nemesis_revenge_banner(const NemesisRecord& rec, int32_t bonus_souls, const std::string& lang);

std::string localized_eclipse_name(EclipseType type, const std::string& lang);
std::string format_eclipse_banner(EclipseType type, const std::string& lang);

std::string localized_cursed_surge_name(const std::string& lang);

std::string format_bloodsworn_hunt_banner(const NemesisRecord& rec);
std::string format_bloodsworn_invaded_title(const NemesisRecord& rec);
std::string format_bloodsworn_banner_subtext(const NemesisRecord& rec);
std::string format_bloodsworn_vanquished_title(int32_t rank);
std::string format_bloodsworn_buffs_toast(int32_t rank, const std::vector<std::string>& buff_names);

} // namespace lc::core
