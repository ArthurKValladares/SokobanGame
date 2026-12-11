#pragma once

#include <nlohmann/json.hpp>

#include <filesystem>

namespace sokoban {

[[nodiscard]] nlohmann::json readCampaignJson(const std::filesystem::path& path, int maxFormat = 1);

} // namespace sokoban
