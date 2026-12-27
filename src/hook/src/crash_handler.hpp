#pragma once

#include <filesystem>

namespace lc::hook {

void install_crash_handler(const std::filesystem::path& logs_dir);

} // namespace lc::hook
