#include "engine/OverworldMap.hpp"

#include "engine/PuzzleCatalog.hpp"
#include "engine/PathText.hpp"
#include "engine/TileTypes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace sokoban {
namespace {

using Json = nlohmann::json;
using OrderedJson = nlohmann::ordered_json;

[[noreturn]] void fail(
    std::string_view context,
    const std::string& message)
{
    throw std::runtime_error(
        "invalid overworld layout " + std::string(context) + ": " + message);
}

void requireObject(const Json& value, std::string_view context)
{
    if (!value.is_object()) {
        fail(context, "must be an object");
    }
}

void rejectUnknownProperties(
    const Json& value,
    std::initializer_list<std::string_view> allowed,
    std::string_view context)
{
    requireObject(value, context);
    for (const auto& [key, ignored] : value.items()) {
        (void)ignored;
        if (std::ranges::find(allowed, key) == allowed.end()) {
            fail(context, "unknown property '" + key + "'");
        }
    }
}

const Json& required(
    const Json& object,
    std::string_view key,
    std::string_view context)
{
    const auto found = object.find(key);
    if (found == object.end()) {
        fail(context, "missing required property '" + std::string(key) + "'");
    }
    return *found;
}

int integer(
    const Json& value,
    std::string_view context)
{
    if (!value.is_number_integer()) {
        fail(context, "must be an integer");
    }
    try {
        return value.get<int>();
    } catch (const Json::exception&) {
        fail(context, "is out of range");
    }
}

uint32_t positiveUint32(
    const Json& value,
    std::string_view context)
{
    if (!value.is_number_integer() && !value.is_number_unsigned()) {
        fail(context, "must be an integer");
    }
    try {
        const int64_t decoded = value.get<int64_t>();
        if (decoded <= 0 ||
            decoded > static_cast<int64_t>(
                std::numeric_limits<uint32_t>::max())) {
            fail(context, "must be a positive 32-bit integer");
        }
        return static_cast<uint32_t>(decoded);
    } catch (const Json::exception&) {
        fail(context, "is out of range");
    }
}

OverworldSlot slotFromJson(
    const Json& value,
    std::string_view context)
{
    if (!value.is_array() || value.size() != 2) {
        fail(context, "must be an array of two integers");
    }
    return {
        integer(value[0], std::string(context) + "[0]"),
        integer(value[1], std::string(context) + "[1]"),
    };
}

std::filesystem::path screenFileFromJson(
    const Json& value,
    std::string_view context)
{
    if (!value.is_string()) {
        fail(context, "must be a string");
    }
    const std::string decoded = value.get<std::string>();
    if (decoded.empty()) {
        fail(context, "must not be empty");
    }
    const std::filesystem::path path(decoded);
    if (path.is_absolute() || path.has_root_path() ||
        !path.parent_path().empty() || path.filename() != path ||
        decoded == "." || decoded == "..") {
        fail(context, "must name one file directly inside the overworld directory");
    }
    return path;
}

void normalizeLayout(OverworldLayout& layout)
{
    std::ranges::sort(layout.screens, {}, &OverworldScreenSpec::id);
}

OrderedJson layoutToJson(OverworldLayout layout)
{
    normalizeLayout(layout);
    OrderedJson screens = OrderedJson::array();
    for (const OverworldScreenSpec& screen : layout.screens) {
        screens.push_back({
            { "id", screen.id },
            { "file", screen.file.generic_string() },
            { "slot", { screen.slot.x, screen.slot.y } },
        });
    }
    OrderedJson result {
        { "format", layout.format },
        { "screenSize", { layout.screenWidth, layout.screenHeight } },
        { "screens", std::move(screens) },
    };
    return result;
}

void validateBasicLayout(const OverworldLayout& layout)
{
    if (layout.format != 3) {
        throw std::runtime_error("unsupported overworld layout format " +
            std::to_string(layout.format));
    }
    if (layout.screenWidth == 0 || layout.screenHeight == 0 ||
        layout.screenWidth > OverworldLayout::maxScreenDimension ||
        layout.screenHeight > OverworldLayout::maxScreenDimension) {
        throw std::runtime_error(
            "overworld screenSize must be between 1 and " +
            std::to_string(OverworldLayout::maxScreenDimension));
    }
    if (layout.screens.empty()) {
        throw std::runtime_error("overworld layout must contain at least one screen");
    }

    std::set<OverworldScreenId> ids;
    std::set<std::pair<int, int>> slots;
    std::set<std::string> files;
    for (const OverworldScreenSpec& screen : layout.screens) {
        if (screen.id == 0) {
            throw std::runtime_error("overworld screen IDs must be positive");
        }
        const std::string expected =
            "screen" + std::to_string(screen.id) + ".scr";
        if (screen.file.generic_string() != expected) {
            throw std::runtime_error(
                "overworld screen " + std::to_string(screen.id) +
                " must use stable-ID filename " + expected);
        }
        if (!ids.insert(screen.id).second) {
            throw std::runtime_error(
                "overworld layout contains duplicate screen ID " +
                std::to_string(screen.id));
        }
        if (!slots.emplace(screen.slot.x, screen.slot.y).second) {
            throw std::runtime_error(
                "overworld layout contains duplicate slot " +
                std::to_string(screen.slot.x) + "," +
                std::to_string(screen.slot.y));
        }
        if (!files.insert(screen.file.generic_string()).second) {
            throw std::runtime_error(
                "overworld layout contains duplicate screen file " +
                screen.file.generic_string());
        }
    }
}

const OverworldScreenRuntime* findRuntimeScreen(
    const std::vector<OverworldScreenRuntime>& screens,
    OverworldScreenId id)
{
    const auto found = std::ranges::find(screens, id, &OverworldScreenRuntime::id);
    return found == screens.end() ? nullptr : &*found;
}

void validateComponentDefinition(
    const Puzzle::Definition& definition,
    const OverworldScreenSpec& spec,
    uint32_t width,
    uint32_t height,
    std::optional<uint32_t> expectedWaterLayer)
{
    const std::string name = spec.file.generic_string();
    if (definition.lighting && !definition.lighting->valid()) {
        throw std::runtime_error("overworld screen " + name + " has invalid lighting");
    }
    if (definition.waterLook && !definition.waterLook->valid()) {
        throw std::runtime_error("overworld screen " + name + " has an invalid water look");
    }
    if (definition.layers.empty()) {
        throw std::runtime_error("overworld screen " + name + " has no layers");
    }
    if (definition.waterLayer != expectedWaterLayer) {
        throw std::runtime_error(
            "all overworld screens must use the same optional water layer; " +
            name + " differs");
    }
    const CharacterType authoredCharacter = definition.character.value_or(
        CharacterType::Lorekeeper);
    if (authoredCharacter != CharacterType::Lorekeeper &&
        authoredCharacter != CharacterType::Rogue) {
        throw std::runtime_error(
            "overworld screen " + name +
            " must use character lorekeeper (paladin or legacy rogue is also accepted)");
    }
    for (std::size_t z = 0; z < definition.layers.size(); ++z) {
        const auto& layer = definition.layers[z];
        if (layer.size() != height) {
            throw std::runtime_error(
                "overworld screen " + name + " layer " +
                std::to_string(z) + " must have exactly " +
                std::to_string(height) + " rows");
        }
        for (std::size_t y = 0; y < layer.size(); ++y) {
            if (layer[y].size() != width) {
                throw std::runtime_error(
                    "overworld screen " + name + " layer " +
                    std::to_string(z) + " row " + std::to_string(y) +
                    " must have exactly " + std::to_string(width) +
                    " columns");
            }
            for (char character : layer[y]) {
                const std::optional<TileType> tile = charToTileType(character);
                if (!tile) {
                    throw std::runtime_error(
                        "overworld screen " + name +
                        " contains an unknown tile character");
                }
                if (*tile == TileType::End) {
                    throw std::runtime_error(
                        "overworld component screens may not contain '" +
                        std::string(1, character) + "' tiles: " + name);
                }
            }
        }
    }
}

bool localCellInScreen(
    const OverworldScreenRuntime& screen,
    GridPosition3 cell,
    uint32_t width,
    uint32_t height)
{
    return cell.x >= 0 && cell.y >= 0 && cell.z >= 0 &&
        cell.x < static_cast<int>(width) &&
        cell.y < static_cast<int>(height) &&
        cell.z < static_cast<int>(screen.depth);
}

void validateComposedSize(uint64_t width, uint64_t height, uint64_t maximumDepth)
{
    if (width > static_cast<uint64_t>(std::numeric_limits<int>::max()) ||
        height > static_cast<uint64_t>(std::numeric_limits<int>::max()) ||
        width * height > OverworldLayout::maxComposedCells / maximumDepth) {
        throw std::runtime_error(
            "composed overworld exceeds the " +
            std::to_string(OverworldLayout::maxComposedCells) + "-cell safety limit");
    }
}

struct AuthoredSelector {
    OverworldScreenId screen;
    const Puzzle::PuzzleSelector& selector;
};

// Runtime selectors have dense one-based IDs in composition order. Resolve
// the authored screen-local IDs and validate the dependency graph before play.
std::vector<std::vector<uint32_t>> resolveSelectorPrerequisites(
    const std::vector<AuthoredSelector>& selectors)
{
    if (selectors.size() > std::numeric_limits<uint32_t>::max()) {
        throw std::runtime_error("Overworld contains too many puzzle selectors.");
    }
    std::map<std::pair<OverworldScreenId, uint32_t>, std::size_t> indices;
    for (std::size_t i = 0; i < selectors.size(); ++i) {
        const auto& [screen, selector] = selectors[i];
        if (selector.id == 0 || !indices.try_emplace({ screen, selector.id }, i).second) {
            throw std::runtime_error("Overworld contains an invalid or duplicate puzzle selector ID.");
        }
    }

    std::vector<std::vector<uint32_t>> prerequisites(selectors.size());
    std::vector<std::vector<std::size_t>> dependents(selectors.size());
    std::vector<std::size_t> remainingPrerequisites(selectors.size());
    std::vector<std::size_t> ready;
    for (std::size_t destination = 0; destination < selectors.size(); ++destination) {
        for (const auto& prerequisite : selectors[destination].selector.prerequisites) {
            const auto found = indices.find({ prerequisite.screen, prerequisite.id });
            if (found == indices.end()) {
                throw std::runtime_error("A puzzle selector connection references a missing selector.");
            }
            prerequisites[destination].push_back(static_cast<uint32_t>(found->second + 1));
            dependents[found->second].push_back(destination);
        }
        remainingPrerequisites[destination] = prerequisites[destination].size();
        if (remainingPrerequisites[destination] == 0) ready.push_back(destination);
    }
    for (std::size_t i = 0; i < ready.size(); ++i) {
        for (const std::size_t dependent : dependents[ready[i]]) {
            if (--remainingPrerequisites[dependent] == 0) ready.push_back(dependent);
        }
    }
    if (ready.size() != selectors.size()) {
        throw std::runtime_error("Puzzle selector connections contain a cycle.");
    }
    return prerequisites;
}

GridPosition3 translate(
    const OverworldScreenRuntime& screen,
    GridPosition3 local)
{
    return {
        screen.origin.x + local.x,
        screen.origin.y + local.y,
        local.z,
    };
}

uint64_t fnvAppend(uint64_t hash, std::string_view text)
{
    constexpr uint64_t prime = 1099511628211ULL;
    for (unsigned char byte : text) {
        hash ^= byte;
        hash *= prime;
    }
    return hash;
}

// Use the original on-disk representation for checkpoint and discovery keys.
// In a single-layer screen the zoom, lighting and water look records can
// also introduce @layer 0. What the islands look like moves nobody either.
std::vector<std::string> topologyLines(const Puzzle::Definition& definition)
{
    auto topology = definition;
    topology.lighting.reset();
    topology.zoom.reset();
    topology.waterLook.reset();
    topology.islandBiome = IslandBiome::Woodland;
    // Unlock conditions do not affect geometry or saved positions.
    for (auto& flag : topology.selectors) flag.prerequisites.clear();
    auto lines = Puzzle::serializeDefinition(topology);
    // Preserve checkpoint fingerprints across the puzzle-address format change.
    for (auto& line : lines) {
        constexpr std::string_view prefix = "@selector ";
        if (!line.starts_with(prefix)) continue;
        auto record = Json::parse(line.substr(prefix.size()));
        auto& target = record.at("target");
        if (target.is_null()) continue;
        const auto [l, s] = legacyPuzzleAddress({ target.at("puzzle").get<int>() });
        target = { { "level", l }, { "screen", s } };
        line = std::string(prefix) + record.dump();
    }
    return lines;
}

uint64_t mapFingerprint(
    const OverworldLayout& layout,
    const std::vector<OverworldScreenRuntime>& screens)
{
    uint64_t hash = 14695981039346656037ULL;
    auto topologyLayout = layoutToJson(layout);
    hash = fnvAppend(hash, topologyLayout.dump());
    for (const OverworldScreenRuntime& screen : screens) {
        hash = fnvAppend(hash, "\nscreen:");
        hash = fnvAppend(hash, std::to_string(screen.id));
        for (const std::string& line : topologyLines(screen.definition)) {
            hash = fnvAppend(hash, "\n");
            hash = fnvAppend(hash, line);
        }
    }
    return hash;
}

// Every screen override names a real screen, exactly once.
//
// Lifted out of load() unchanged. It needs nothing but the override, which is
// why it is a free function while the two stages below are not.
void validateDraftOverrides(
    const std::optional<OverworldDraftOverride>& draftOverride)
{
    if (draftOverride) {
        for (std::size_t index = 0;
             index < draftOverride->definitions.size();
             ++index) {
            const OverworldScreenId id =
                draftOverride->definitions[index].screen;
            if (id == 0 || std::ranges::any_of(
                    draftOverride->definitions.begin(),
                    draftOverride->definitions.begin() +
                        static_cast<std::ptrdiff_t>(index),
                    [id](const OverworldDefinitionOverride& candidate) {
                        return candidate.screen == id;
                    })) {
                throw std::runtime_error(
                    "overworld draft contains a missing or duplicate screen override");
            }
        }
    }
}

} // namespace

std::optional<OverworldScreenId> overworldScreenIdFromFilename(
    const std::filesystem::path& path)
{
    const auto name = pathText(path.filename());
    constexpr std::string_view prefix = "screen";
    constexpr std::string_view suffix = ".scr";
    if (!name.starts_with(prefix) || !name.ends_with(suffix)) return std::nullopt;
    const auto* begin = name.data() + prefix.size();
    const auto* end = name.data() + name.size() - suffix.size();
    OverworldScreenId id = 0;
    const auto parsed = std::from_chars(begin, end, id);
    if (parsed.ec != std::errc{} || parsed.ptr != end || *begin == '0') return std::nullopt;
    return id;
}

OverworldLayout loadOverworldLayout(const std::filesystem::path& path)
{
    const std::string source = pathText(path);
    try {
        std::ifstream file(path);
        if (!file) {
            throw std::runtime_error(
                "cannot read overworld layout " + source);
        }
        const Json root = Json::parse(file);
        rejectUnknownProperties(
            root,
            { "format", "screenSize", "screens", "authoredSelectorOrder" },
            source);

        OverworldLayout layout;
        layout.format = integer(
            required(root, "format", source), source + ".format");
        const Json& screenSize = required(root, "screenSize", source);
        if (!screenSize.is_array() || screenSize.size() != 2) {
            fail(source + ".screenSize", "must be an array of two integers");
        }
        layout.screenWidth = positiveUint32(
            screenSize[0], source + ".screenSize[0]");
        layout.screenHeight = positiveUint32(
            screenSize[1], source + ".screenSize[1]");
        const Json& screens = required(root, "screens", source);
        if (!screens.is_array()) {
            fail(source + ".screens", "must be an array");
        }
        for (std::size_t index = 0; index < screens.size(); ++index) {
            const Json& encoded = screens[index];
            const std::string context =
                source + ".screens[" + std::to_string(index) + "]";
            rejectUnknownProperties(encoded, { "id", "file", "slot" }, context);
            layout.screens.push_back({
                .id = positiveUint32(
                    required(encoded, "id", context), context + ".id"),
                .file = screenFileFromJson(
                    required(encoded, "file", context), context + ".file"),
                .slot = slotFromJson(
                    required(encoded, "slot", context), context + ".slot"),
            });
        }

        normalizeLayout(layout);
        validateBasicLayout(layout);
        return layout;
    } catch (const Json::exception& error) {
        throw std::runtime_error(
            "invalid overworld layout " + source + ": " + error.what());
    }
}

void writeOverworldLayout(
    const std::filesystem::path& path,
    const OverworldLayout& layout)
{
    OverworldLayout normalized = layout;
    normalizeLayout(normalized);
    validateBasicLayout(normalized);
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::trunc);
    if (!file) {
        throw std::runtime_error("cannot write overworld layout " + pathText(path));
    }
    file << layoutToJson(normalized).dump(2) << '\n';
    file.close();
    if (!file) {
        throw std::runtime_error("cannot write overworld layout " + pathText(path));
    }
}

void OverworldMap::validateDraft(const OverworldDraftOverride& draft)
{
    if (!draft.layout || draft.definitions.size() != draft.layout->screens.size()) {
        throw std::runtime_error("An overworld draft must include every screen.");
    }
    OverworldMap map;
    map.layout_ = *draft.layout;
    validateBasicLayout(map.layout_);
    const SlotExtent slots = validateSlotSpanAndNormalize(map);

    std::map<OverworldScreenId, const Puzzle::Definition*> definitions;
    for (const auto& entry : draft.definitions) {
        if (!definitions.emplace(entry.screen, &entry.definition).second) {
            throw std::runtime_error("The overworld draft contains duplicate screen definitions.");
        }
    }
    std::set<OverworldScreenId> archivedIds;
    for (const auto& entry : draft.archivedScreens) {
        if (entry.screen == 0 || definitions.contains(entry.screen) ||
            !archivedIds.insert(entry.screen).second)
            throw std::runtime_error("The overworld archive contains an invalid or duplicate screen ID.");
    }
    const auto commonWaterLayer = draft.definitions.front().definition.waterLayer;
    bool hasStart = false;
    std::size_t maximumDepth = 0;
    std::vector<AuthoredSelector> selectors;
    for (const auto& spec : map.layout_.screens) {
        const auto found = definitions.find(spec.id);
        if (found == definitions.end()) {
            throw std::runtime_error("The overworld draft is missing a screen definition.");
        }
        const Puzzle::Definition& definition = *found->second;
        validateComponentDefinition(definition, spec,
            map.layout_.screenWidth, map.layout_.screenHeight, commonWaterLayer);
        maximumDepth = std::max(maximumDepth, definition.layers.size());
        for (const auto& selector : definition.selectors) selectors.push_back({ spec.id, selector });
        for (const auto& layer : definition.layers) {
            for (const auto& row : layer) {
                for (const char token : row) {
                    const TileType tile = *charToTileType(token);
                    if (!tileTypeIsPlayerStart(tile)) continue;
                    if (tile != TileType::Player || hasStart) {
                        throw std::runtime_error("An overworld draft allows only one Lorekeeper start.");
                    }
                    hasStart = true;
                }
            }
        }
    }
    validateComposedSize(static_cast<uint64_t>(slots.spanX) * map.layout_.screenWidth,
        static_cast<uint64_t>(slots.spanY) * map.layout_.screenHeight, maximumDepth);
    (void)resolveSelectorPrerequisites(selectors);
}

OverworldMap OverworldMap::load(
    const std::filesystem::path& overworldRoot,
    std::optional<OverworldDraftOverride> draftOverride)
{
    OverworldMap map;
    map.layout_ = draftOverride && draftOverride->layout
        ? *draftOverride->layout
        : loadOverworldLayout(overworldRoot / "layout.json");
    validateBasicLayout(map.layout_);

    validateDraftOverrides(draftOverride);

    const SlotExtent slots = validateSlotSpanAndNormalize(map);

    std::optional<uint32_t> commonWaterLayer;
    bool firstScreen = true;
    bool legacyTargets = false;
    std::size_t overridesUsed = 0;
    std::size_t playerTileCount = 0;
    uint32_t maximumDepth = 0;
    for (const OverworldScreenSpec& spec : map.layout_.screens) {
        const std::filesystem::path path = overworldRoot / spec.file;
        Puzzle::Definition definition;
        const auto override = draftOverride
            ? std::ranges::find(
                  draftOverride->definitions,
                  spec.id,
                  &OverworldDefinitionOverride::screen)
            : std::vector<OverworldDefinitionOverride>::const_iterator {};
        if (draftOverride && override != draftOverride->definitions.end()) {
            definition = override->definition;
            ++overridesUsed;
        } else {
            definition = Puzzle::loadDefinitionFromFile(path, &legacyTargets);
        }
        if (firstScreen) {
            commonWaterLayer = definition.waterLayer;
            firstScreen = false;
        }
        validateComponentDefinition(
            definition,
            spec,
            map.layout_.screenWidth,
            map.layout_.screenHeight,
            commonWaterLayer);
        for (const auto& layer : definition.layers) {
            for (const std::string& row : layer) {
                const std::size_t players = static_cast<std::size_t>(
                    std::ranges::count(
                        row, tileTypeToChar(TileType::Player)));
                if (players != 0) {
                    playerTileCount += players;
                    map.startScreen_ = spec.id;
                }
            }
        }
        maximumDepth = std::max(
            maximumDepth,
            static_cast<uint32_t>(definition.layers.size()));
        map.screens_.push_back({
            .id = spec.id,
            .file = spec.file,
            .slot = spec.slot,
            .origin = {
                static_cast<int>(
                    (static_cast<int64_t>(spec.slot.x) - slots.minimum.x) *
                    map.layout_.screenWidth),
                static_cast<int>(
                    (static_cast<int64_t>(spec.slot.y) - slots.minimum.y) *
                    map.layout_.screenHeight),
            },
            .depth = static_cast<uint32_t>(definition.layers.size()),
            .definition = std::move(definition),
        });
    }
    // Read pre-Maker dependencies once at the legacy storage boundary.
    if (!draftOverride && legacyTargets) {
        std::ifstream input(overworldRoot / "layout.json");
        if (!Json::parse(input).value("authoredSelectorOrder", false)) {
            std::map<PuzzleId, Puzzle::SelectorRef> refs;
            for (const auto& component : map.screens_)
                for (const auto& flag : component.definition.selectors)
                    if (flag.target) refs.try_emplace(*flag.target, Puzzle::SelectorRef{component.id, flag.id});
            for (auto& component : map.screens_) {
                for (auto& flag : component.definition.selectors) {
                    // Before authored ordering, stored links were ignored at play time.
                    flag.prerequisites.clear();
                    if (!flag.target) continue;
                    const auto [l, s] = legacyPuzzleAddress(*flag.target);
                    if (s == 0) continue;
                    const auto previous = refs.find(legacyPuzzleId(l, s - 1));
                    if (previous != refs.end())
                        flag.prerequisites.push_back(previous->second);
                }
            }
        }
    }
    if (draftOverride &&
        overridesUsed != draftOverride->definitions.size()) {
        throw std::runtime_error(
            "overworld draft definition override references a missing screen");
    }
    if (playerTileCount != 1) {
        throw std::runtime_error(
            "overworld must contain exactly one Player tile; found " +
            std::to_string(playerTileCount));
    }

    const uint64_t composedWidth =
        static_cast<uint64_t>(slots.spanX) * map.layout_.screenWidth;
    const uint64_t composedHeight =
        static_cast<uint64_t>(slots.spanY) * map.layout_.screenHeight;
    validateComposedSize(composedWidth, composedHeight, maximumDepth);

    Puzzle::Definition composed;
    composed.waterLayer = commonWaterLayer;
    composed.character = CharacterType::Lorekeeper;
    composed.layers.assign(
        maximumDepth,
        std::vector<std::string>(
            static_cast<std::size_t>(composedHeight),
            std::string(
                static_cast<std::size_t>(composedWidth),
                tileTypeToChar(TileType::Air))));
    // A frame-wide water layer would otherwise turn sparse layout holes into
    // traversable water. A solid column through every runtime layer prevents
    // entering those holes or standing above a one-layer filler. These walls
    // are runtime-only and region-aware rendering omits them.
    if (commonWaterLayer) {
        for (uint32_t z = *commonWaterLayer; z < maximumDepth; ++z) {
            std::ranges::fill(
                composed.layers[z],
                std::string(
                    static_cast<std::size_t>(composedWidth),
                    tileTypeToChar(TileType::Wall)));
        }
    }

    composeScreenGrid(map, composed, maximumDepth);

    map.board_ = Puzzle::loadFromDefinition(composed, "composed overworld");

    map.fingerprint_ = mapFingerprint(map.layout_, map.screens_);
    return map;
}

// The slot bounding box, checked against the safety limit, and the offset that
// puts the top-left screen at the origin.
//
// A private static stage of the load() factory rather than a free function: it
// reads the layout and writes the offset, both private, and load() is building
// an OverworldMap that is not a valid object yet. The body is what was inline,
// unchanged; the four values that outlive it come back in a SlotExtent instead
// of being four loose locals in a 226-line function.
OverworldMap::SlotExtent OverworldMap::validateSlotSpanAndNormalize(
    OverworldMap& map)
{
    const int minSlotX = std::ranges::min(map.layout_.screens, {},
        [](const OverworldScreenSpec& value) { return value.slot.x; }).slot.x;
    const int maxSlotX = std::ranges::max(map.layout_.screens, {},
        [](const OverworldScreenSpec& value) { return value.slot.x; }).slot.x;
    const int minSlotY = std::ranges::min(map.layout_.screens, {},
        [](const OverworldScreenSpec& value) { return value.slot.y; }).slot.y;
    const int maxSlotY = std::ranges::max(map.layout_.screens, {},
        [](const OverworldScreenSpec& value) { return value.slot.y; }).slot.y;
    const int64_t slotSpanX =
        static_cast<int64_t>(maxSlotX) - minSlotX + 1;
    const int64_t slotSpanY =
        static_cast<int64_t>(maxSlotY) - minSlotY + 1;
    if (slotSpanX <= 0 || slotSpanY <= 0 ||
        slotSpanX > OverworldLayout::maxSlotSpan || slotSpanY > OverworldLayout::maxSlotSpan) {
        throw std::runtime_error(
            "overworld slot span exceeds the safety limit of " +
            std::to_string(OverworldLayout::maxSlotSpan));
    }

    const int64_t normalizationX =
        -static_cast<int64_t>(minSlotX) * map.layout_.screenWidth;
    const int64_t normalizationY =
        -static_cast<int64_t>(minSlotY) * map.layout_.screenHeight;
    if (normalizationX < std::numeric_limits<int>::min() ||
        normalizationX > std::numeric_limits<int>::max() ||
        normalizationY < std::numeric_limits<int>::min() ||
        normalizationY > std::numeric_limits<int>::max()) {
        throw std::runtime_error(
            "overworld slot coordinates exceed the supported range");
    }
    map.normalizationOffset_ = {
        static_cast<int>(normalizationX),
        static_cast<int>(normalizationY),
    };
    return { { minSlotX, minSlotY }, slotSpanX, slotSpanY };
}

// Copies every screen's authored layers into the composed overworld, caps the
// unauthored volume of short screens, translates decorations, and gives each
// selector a runtime id. Also a stage of the factory, for the same reason.
void OverworldMap::composeScreenGrid(
    OverworldMap& map, Puzzle::Definition& composed, uint32_t maximumDepth)
{
    uint32_t nextRuntimeSelectorId = 1;
    std::vector<AuthoredSelector> selectors;
    std::set<std::array<int, 4>> fenceEdges;
    for (const OverworldScreenRuntime& screen : map.screens_) {
        for (std::size_t z = 0; z < screen.definition.layers.size(); ++z) {
            for (uint32_t y = 0; y < map.layout_.screenHeight; ++y) {
                const std::string& source =
                    screen.definition.layers[z][static_cast<std::size_t>(y)];
                std::string& destination = composed.layers[z][
                    static_cast<std::size_t>(screen.origin.y) + y];
                std::copy(
                    source.begin(),
                    source.end(),
                    destination.begin() + screen.origin.x);
            }
        }
        // A shorter chunk must not expose supported Air in a layer that exists
        // only because another screen is taller. Fill its unauthored upper
        // volume to the composed ceiling; rendering uses authored depth and
        // does not emit this collision-only cap.
        for (uint32_t z = screen.depth; z < maximumDepth; ++z) {
            for (uint32_t y = 0; y < map.layout_.screenHeight; ++y) {
                std::string& destination = composed.layers[z][
                    static_cast<std::size_t>(screen.origin.y) + y];
                std::fill_n(
                    destination.begin() + screen.origin.x,
                    map.layout_.screenWidth,
                    tileTypeToChar(TileType::Wall));
            }
        }
        for (const auto& authored : screen.definition.fences) {
            // Two screens can each own the same border.
            const Puzzle::Fence fence { translate(screen, authored.cell), authored.tile };
            if (fenceEdges.insert(fence.edgeKey()).second) composed.fences.push_back(fence);
        }
        for (const Puzzle::TileRotation& authored : screen.definition.tileRotations) {
            composed.tileRotations.push_back({
                .cell = translate(screen, authored.cell),
                .quarterTurns = authored.quarterTurns,
            });
        }
        for (const Puzzle::Decoration& authored : screen.definition.decorations) {
            Puzzle::Decoration translated = authored;
            translated.position.x += static_cast<float>(screen.origin.x);
            translated.position.y += static_cast<float>(screen.origin.y);
            composed.decorations.push_back(std::move(translated));
        }
        for (const Puzzle::Gate& authored : screen.definition.gates) {
            Puzzle::Gate translated = authored;
            translated.cell = translate(screen, authored.cell);
            for (GridPosition3& plate : translated.pressurePlates) {
                plate = translate(screen, plate);
            }
            composed.gates.push_back(std::move(translated));
        }
        for (const Puzzle::Rotator& authored : screen.definition.rotators) {
            Puzzle::Rotator translated = authored;
            translated.cell = translate(screen, authored.cell);
            for (GridPosition3& plate : translated.pressurePlates) {
                plate = translate(screen, plate);
            }
            composed.rotators.push_back(std::move(translated));
        }
        for (const Puzzle::Piston& authored : screen.definition.pistons) {
            Puzzle::Piston translated = authored;
            translated.cell = translate(screen, authored.cell);
            for (GridPosition3& plate : translated.pressurePlates) {
                plate = translate(screen, plate);
            }
            composed.pistons.push_back(std::move(translated));
        }
        for (const Puzzle::LockPlate& authored : screen.definition.lockPlates) {
            Puzzle::LockPlate translated = authored;
            translated.cell = translate(screen, authored.cell);
            for (GridPosition3& plate : translated.pressurePlates) {
                plate = translate(screen, plate);
            }
            composed.lockPlates.push_back(std::move(translated));
        }
        for (const Puzzle::Elevator& authored : screen.definition.elevators) {
            Puzzle::Elevator translated = authored;
            translated.cell = translate(screen, authored.cell);
            composed.elevators.push_back(std::move(translated));
        }
        for (const Puzzle::Minecart& authored : screen.definition.minecarts) {
            Puzzle::Minecart translated = authored;
            translated.cell = translate(screen, authored.cell);
            for (GridPosition3& plate : translated.pressurePlates) {
                plate = translate(screen, plate);
            }
            composed.minecarts.push_back(std::move(translated));
        }
        for (const Puzzle::Portal& authored : screen.definition.portals) {
            composed.portals.push_back({
                .cell = translate(screen, authored.cell),
                .color = authored.color,
                .scope = screen.id,
                .overworldPair = authored.overworldPair,
            });
        }
        for (const Puzzle::ObjectLink& authored : screen.definition.objectLinks) {
            composed.objectLinks.push_back({
                .cell = translate(screen, authored.cell),
                .color = authored.color,
                .scope = screen.id,
            });
        }
        for (const Puzzle::Plate& authored : screen.definition.plates) {
            composed.plates.push_back({
                .cell = translate(screen, authored.cell),
                .tile = authored.tile,
            });
        }
        for (const Puzzle::Lectern& authored : screen.definition.lecterns) {
            composed.lecterns.push_back({
                .cell = translate(screen, authored.cell), .text = authored.text,
            });
        }
        for (const Puzzle::PuzzleSelector& authored : screen.definition.selectors) {
            selectors.push_back({ screen.id, authored });
            if (nextRuntimeSelectorId == 0) {
                throw std::runtime_error("overworld contains too many selectors");
            }
            Puzzle::PuzzleSelector translated = authored;
            translated.id = nextRuntimeSelectorId++;
            translated.cell = translate(screen, authored.cell);
            composed.selectors.push_back(translated);
            map.selectors_.push_back({
                .screen = screen.id,
                .localId = authored.id,
                .runtimeId = translated.id,
                .globalCell = translated.cell,
                .target = authored.target,
                .draftName = authored.draftName,
                .draftId = authored.draftId,
            });
        }
    }
    auto prerequisites = resolveSelectorPrerequisites(selectors);
    for (std::size_t i = 0; i < prerequisites.size(); ++i) {
        map.selectors_[i].prerequisites = std::move(prerequisites[i]);
    }
}

const OverworldScreenRuntime* OverworldMap::screen(
    OverworldScreenId id) const
{
    return findRuntimeScreen(screens_, id);
}

std::optional<OverworldScreenId> OverworldMap::screenAt(
    GridPosition3 globalCell) const
{
    if (globalCell.z < 0) {
        return std::nullopt;
    }
    for (const OverworldScreenRuntime& candidate : screens_) {
        if (globalCell.x >= candidate.origin.x &&
            globalCell.y >= candidate.origin.y &&
            globalCell.x < candidate.origin.x +
                static_cast<int>(layout_.screenWidth) &&
            globalCell.y < candidate.origin.y +
                static_cast<int>(layout_.screenHeight) &&
            globalCell.z < static_cast<int>(candidate.depth)) {
            return candidate.id;
        }
    }
    return std::nullopt;
}

std::optional<GridPosition3> OverworldMap::toGlobal(
    OverworldScreenId screenId,
    GridPosition3 localCell) const
{
    const OverworldScreenRuntime* owner = screen(screenId);
    if (!owner || !localCellInScreen(
            *owner, localCell, layout_.screenWidth, layout_.screenHeight)) {
        return std::nullopt;
    }
    return translate(*owner, localCell);
}

std::optional<GridPosition3> OverworldMap::toLocal(
    OverworldScreenId screenId,
    GridPosition3 globalCell) const
{
    const OverworldScreenRuntime* owner = screen(screenId);
    if (!owner || screenAt(globalCell) !=
            std::optional<OverworldScreenId> { screenId }) {
        return std::nullopt;
    }
    return GridPosition3 {
        globalCell.x - owner->origin.x,
        globalCell.y - owner->origin.y,
        globalCell.z,
    };
}

std::vector<OverworldScreenId> OverworldMap::visibleNeighborhood(
    OverworldScreenId activeScreen) const
{
    const OverworldScreenRuntime* active = screen(activeScreen);
    if (!active) {
        return {};
    }
    std::vector<OverworldScreenId> result;
    for (const OverworldScreenRuntime& candidate : screens_) {
        if (std::abs(candidate.slot.x - active->slot.x) <= 1 &&
            std::abs(candidate.slot.y - active->slot.y) <= 1) {
            result.push_back(candidate.id);
        }
    }
    std::ranges::sort(result);
    return result;
}

void OverworldMap::validatePuzzleSelectors(
    std::span<const PuzzleId> puzzles, OverworldValidationMode mode) const
{
    std::set<PuzzleId> available(puzzles.begin(), puzzles.end()), covered;
    for (const auto& selector : selectors_) {
        if (!selector.target) continue;
        if (!available.contains(*selector.target))
            throw std::runtime_error("Overworld selector " + std::to_string(selector.screen) +
                ":" + std::to_string(selector.localId) + " targets a missing puzzle");
        covered.insert(*selector.target);
    }
    if (mode != OverworldValidationMode::Structural && available != covered)
        throw std::runtime_error("Overworld has puzzles without a selector");
}

} // namespace sokoban
