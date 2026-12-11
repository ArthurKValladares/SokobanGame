#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace sokoban {

inline constexpr std::string_view defaultCampaignName = "Official Campaign";

void validateCampaignName(std::string_view name);
// Older packages without campaign.json use the original display name.
[[nodiscard]] std::string shippedCampaignName(const std::filesystem::path& campaignRoot);

} // namespace sokoban
