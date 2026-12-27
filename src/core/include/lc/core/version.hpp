#pragma once

#include <string_view>

namespace lc::core {

inline constexpr std::string_view kModName = "LivingCurse";

std::string_view version_string() noexcept;

} // namespace lc::core
