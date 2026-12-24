#include "engine/MakerDraftCodec.hpp"
#include "engine/JsonValues.hpp"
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
    if (const auto number = wholeNumber<Integer>(value)) return *number;
    throw std::runtime_error(std::string(tr(MakerText::TheOverworldDraftContainsAnInvalid)));
}

// The reverse of utf8FromLatin1. Anything else is left as it is, for the
// puzzle parser to refuse.
std::string latin1FromUtf8(std::string_view text)
{
    std::string bytes;
    bytes.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto lead = static_cast<unsigned char>(text[i]);
        if ((lead == 0xc2 || lead == 0xc3) && i + 1 < text.size()) {
            const auto next = static_cast<unsigned char>(text[++i]);
            bytes.push_back(static_cast<char>((lead << 6) | (next & 0x3f)));
        } else {
            bytes.push_back(text[i]);
        }
    }
    return bytes;
}

// Every line that is not part of the grid is a record, whose text is UTF-8.
bool isRecord(std::string_view line)
{
    return line.starts_with('@');
}

nlohmann::json encodeScreen(const OverworldDefinitionOverride& component)
{
    nlohmann::json screen = {
        { "id", component.screen },
        { "screen", encodeDefinition(component.definition) },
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
        .definition = decodeDefinition(screen.at("screen"), name),
    };
    if (const auto fingerprint = screen.find("sourceFingerprint");
        fingerprint != screen.end())
        component.sourceFingerprint = fingerprint->get<std::string>();
    return component;
}

} // namespace

std::string utf8FromLatin1(std::string_view text)
{
    std::string encoded;
    encoded.reserve(text.size() * 2);
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x80) {
            encoded.push_back(c);
        } else {
            encoded.push_back(static_cast<char>(0xc0 | (byte >> 6)));
            encoded.push_back(static_cast<char>(0x80 | (byte & 0x3f)));
        }
    }
    return encoded;
}

nlohmann::json encodeDefinition(const Puzzle::Definition& definition)
{
    auto lines = Puzzle::serializeDefinition(definition);
    for (std::string& line : lines) {
        if (!isRecord(line)) line = utf8FromLatin1(line);
    }
    return lines;
}

Puzzle::Definition decodeDefinition(
    const nlohmann::json& encoded,
    std::string_view name)
{
    auto lines = encoded.get<std::vector<std::string>>();
    for (std::string& line : lines) {
        if (!isRecord(line)) line = latin1FromUtf8(line);
    }
    return Puzzle::parseDefinition(lines, name);
}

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
            .file = overworldScreenFilename(component.screen),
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
