#include "engine/LightingMoodJson.hpp"
#include "engine/MoodLibrary.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sokoban {
namespace {

using Json = nlohmann::json;

float readNumber(const Json& value)
{
    if (!value.is_number()) throw std::runtime_error("Expected a number in lighting palette.");
    return value.get<float>();
}

Vec3 readColor(const Json& color)
{
    if (!color.is_array() || color.size() != 3)
        throw std::runtime_error("Expected three RGB components in lighting palette.");
    return { readNumber(color[0]), readNumber(color[1]), readNumber(color[2]) };
}

void validateMood(const NamedLightingMood& mood)
{
    if (!NamedLightingMood::validName(mood.name))
        throw std::runtime_error("Invalid custom lighting mood name.");
    if (!mood.palette.valid())
        throw std::runtime_error("Custom lighting palette values are outside their allowed ranges.");
}

} // namespace

bool LightingPalette::valid() const noexcept
{
    const auto inRange = [](float value, float maximum) {
        return value >= 0.0f && value <= maximum;
    };
    const auto colorInRange = [&](Vec3 color, float maximum) {
        return inRange(color.x, maximum) && inRange(color.y, maximum) && inRange(color.z, maximum);
    };
    return colorInRange(sunColor, 1.0f) && inRange(sunIntensity, config::maximumSunIntensity) &&
        colorInRange(ambientColor, 1.0f) && inRange(ambientIntensity, config::maximumAmbientLightIntensity) &&
        colorInRange(atmosphereColor, 1.0f) && colorInRange(skyTint, maximumSkyTint) &&
        inRange(groundFog, 1.0f) && colorInRange(groundFogColor, 1.0f);
}

bool sameLightingMoodName(std::string_view left, std::string_view right)
{
    const auto lowerAscii = [](char ch) {
        return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
    };
    return std::ranges::equal(left, right, {}, lowerAscii, lowerAscii);
}

bool refreshBoardMood(std::optional<BoardLighting>& lighting, const MoodLibrary* library)
{
    if (!library || !lighting || !lighting->customMood) return false;
    auto& fallback = *lighting->customMood;
    const auto& current = library->resolve(fallback);
    if (current == fallback) return false;
    fallback = current;
    return true;
}

bool NamedLightingMood::validName(std::string_view name)
{
    if (name.empty() || name.size() > maxNameBytes || name.front() == ' ' || name.back() == ' ' ||
        std::ranges::any_of(name, [](unsigned char byte) { return byte < 32 || byte == 127; }) ||
        name.find("\xc2\x85") != std::string_view::npos ||
        name.find("\xe2\x80\xa8") != std::string_view::npos ||
        name.find("\xe2\x80\xa9") != std::string_view::npos ||
        std::ranges::any_of(lightingMoods, [&](LightingMood mood) {
            return sameLightingMoodName(name, lightingMoodName(mood));
        })) return false;
    try {
        // Match the UTF-8 requirement of both screen and personal library files.
        (void)Json(name).dump();
    } catch (const Json::type_error&) {
        return false;
    }
    return true;
}

void to_json(Json& object, const NamedLightingMood& mood)
{
    validateMood(mood);
    const auto color = [](Vec3 value) { return std::array { value.x, value.y, value.z }; };
    object = {
        { "name", mood.name.view() },
        { "palette", {
            { "sunColor", color(mood.palette.sunColor) },
            { "sunIntensity", mood.palette.sunIntensity },
            { "ambientColor", color(mood.palette.ambientColor) },
            { "ambientIntensity", mood.palette.ambientIntensity },
            { "atmosphereColor", color(mood.palette.atmosphereColor) },
            { "skyTint", color(mood.palette.skyTint) },
            { "groundFog", mood.palette.groundFog },
            { "groundFogColor", color(mood.palette.groundFogColor) },
        } },
    };
}

void from_json(const Json& object, NamedLightingMood& mood)
{
    const auto& palette = object.at("palette");
    const auto groundFog = palette.find("groundFog");
    NamedLightingMood parsed {
        .name = object.at("name").get<std::string>(),
        .palette = {
            .sunColor = readColor(palette.at("sunColor")),
            .sunIntensity = readNumber(palette.at("sunIntensity")),
            .ambientColor = readColor(palette.at("ambientColor")),
            .ambientIntensity = readNumber(palette.at("ambientIntensity")),
            .atmosphereColor = readColor(palette.at("atmosphereColor")),
            .skyTint = readColor(palette.at("skyTint")),
            .groundFog = groundFog == palette.end() ? 0.0f : readNumber(*groundFog),
        },
    };
    if (const auto fogColor = palette.find("groundFogColor"); fogColor != palette.end())
        parsed.palette.groundFogColor = readColor(*fogColor);
    validateMood(parsed);
    mood = std::move(parsed);
}

} // namespace sokoban
