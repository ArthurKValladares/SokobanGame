#include "engine/CampaignMetadata.hpp"

#include "engine/CampaignJson.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/PathText.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace sokoban {
namespace fs = std::filesystem;
using Json = nlohmann::json;

Json readCampaignJson(const fs::path& path, int maxFormat)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open " + pathText(path));
    auto result = Json::parse(file);
    const auto format = result.at("format").get<int>();
    if (format < 1 || format > maxFormat)
        throw std::runtime_error("Unsupported format in " + pathText(path));
    return result;
}

void validateCampaignName(std::string_view name)
{
    if (name.empty() || name.size() > MakerDraftStore::maxNameBytes ||
        name.front() == ' ' || name.back() == ' ' ||
        std::ranges::any_of(
            name, [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::runtime_error(
            "Enter a campaign name of 1 to 64 bytes without surrounding spaces "
            "or controls.");
    (void)Json(std::string(name))
        .dump(); // Reject malformed UTF-8 before creating any files.
}

std::string shippedCampaignName(const fs::path& campaignRoot)
{
    const auto metadata = campaignRoot / "campaign.json";
    if (campaignRoot.empty() || !fs::exists(metadata)) return std::string(defaultCampaignName);
    auto name = readCampaignJson(metadata).at("name").get<std::string>();
    validateCampaignName(name);
    return name;
}

} // namespace sokoban
