#include "engine/MakerDraftCodec.hpp"
#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace sokoban::makerDraftCodec {
namespace {

template <typename Integer> Integer draftInteger(const nlohmann::json& value)
{
    if (value.is_number_unsigned()) {
        const auto number = value.get<uint64_t>();
        if (std::in_range<Integer>(number)) return static_cast<Integer>(number);
    } else if (value.is_number_integer()) {
        const auto number = value.get<int64_t>();
        if (std::in_range<Integer>(number)) return static_cast<Integer>(number);
    }
    throw std::runtime_error(
        std::string(tr(MakerText::TheOverworldDraftContainsAnInvalid)));
}

nlohmann::json encodeScreen(const OverworldDefinitionOverride& component)
{
    nlohmann::json screen = {
        { "id", component.screen },
        { "screen", Puzzle::serializeDefinition(component.definition) },
    };
    if (component.sourceFingerprint)
        screen["sourceFingerprint"] = *component.sourceFingerprint;
    return screen;
}

OverworldDefinitionOverride decodeScreen(
    const nlohmann::json& screen,
    std::string_view name)
{
    OverworldDefinitionOverride component {
        .screen = draftInteger<OverworldScreenId>(screen.at("id")),
        .definition = Puzzle::parseDefinition(
            screen.at("screen").get<std::vector<std::string>>(), name),
    };
    if (const auto fingerprint = screen.find("sourceFingerprint");
        fingerprint != screen.end())
        component.sourceFingerprint = fingerprint->get<std::string>();
    return component;
}

} // namespace

void validateDraftGrid(const Puzzle::Definition& definition)
{
    if (definition.layers.empty())
        throw std::runtime_error("The draft has no board.");
    for (const auto& layer : definition.layers) {
        if (layer.empty())
            throw std::runtime_error("The draft contains an empty layer.");
        for (const auto& row : layer) {
            if (row.empty())
                throw std::runtime_error("The draft contains an empty row.");
            if (std::ranges::any_of(
                    row, [](char tile) { return !charToTileType(tile); })) {
                throw std::runtime_error(std::string(
                    tr(MakerText::TheDraftContainsAnUnrecognizedTile)));
            }
        }
    }
}

nlohmann::json encodeOverworld(const OverworldDraftOverride& draft)
{
    OverworldMap::validateDraft(draft);
    std::unordered_map<OverworldScreenId, OverworldSlot> slots;
    slots.reserve(draft.layout->screens.size());
    for (const auto& screen : draft.layout->screens)
        slots.emplace(screen.id, screen.slot);

    nlohmann::json screens = nlohmann::json::array();
    for (const auto& component : draft.definitions) {
        const auto slot = slots.at(component.screen);
        auto screen = encodeScreen(component);
        screen["slot"] = { slot.x, slot.y };
        screens.push_back(std::move(screen));
    }
    auto archived = nlohmann::json::array();
    for (const auto& component : draft.archivedScreens)
        archived.push_back(encodeScreen(component));
    return {
        { "format", 2 },
        { "width", draft.layout->screenWidth },
        { "height", draft.layout->screenHeight },
        { "screens", std::move(screens) },
        { "archivedScreens", std::move(archived) },
    };
}

OverworldDraftOverride decodeOverworld(
    const nlohmann::json& encoded,
    std::string_view name)
{
    const auto format = draftInteger<int>(encoded.at("format"));
    if (format != 1 && format != 2) {
        throw std::runtime_error("Unsupported overworld draft format.");
    }
    OverworldDraftOverride draft;
    auto& layout = draft.layout.emplace();
    layout.screenWidth = draftInteger<uint32_t>(encoded.at("width"));
    layout.screenHeight = draftInteger<uint32_t>(encoded.at("height"));
    const auto& screens = encoded.at("screens");
    if (!screens.is_array() ||
        screens.size() >
            static_cast<std::size_t>(
                OverworldLayout::maxSlotSpan * OverworldLayout::maxSlotSpan)) {
        throw std::runtime_error(
            std::string(tr(MakerText::TheOverworldDraftHasAnInvalid)));
    }
    for (const auto& screen : screens) {
        auto component = decodeScreen(screen, name);
        const auto& slot = screen.at("slot");
        if (!slot.is_array() || slot.size() != 2) {
            throw std::runtime_error(std::string(
                tr(MakerText::TheOverworldDraftHasAnInvalidScreenSlot)));
        }
        layout.screens.push_back({
            .id = component.screen,
            .file = "screen" + std::to_string(component.screen) + ".scr",
            .slot = { draftInteger<int>(slot[0]), draftInteger<int>(slot[1]) },
        });
        draft.definitions.push_back(std::move(component));
    }
    if (format == 2) {
        const auto& archived = encoded.at("archivedScreens");
        if (!archived.is_array())
            throw std::runtime_error(std::string(
                tr(MakerText::TheOverworldDraftHasAnInvalidScreenArchive)));
        for (const auto& screen : archived)
            draft.archivedScreens.push_back(decodeScreen(screen, name));
    }
    OverworldMap::validateDraft(draft);
    return draft;
}

} // namespace sokoban::makerDraftCodec
