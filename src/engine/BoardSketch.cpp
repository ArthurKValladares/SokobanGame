#include "engine/BoardSketch.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/Beams.hpp"
#include "engine/Character.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace sokoban {
namespace {

std::string lowercase(std::string_view text)
{
    std::string result(text);
    std::ranges::transform(result, result.begin(),
        [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    return result;
}

} // namespace

std::string boardSketch::nameOf(TileType tile)
{
    if (tileTypeIsWall(tile)) return "wall";
    if (tileTypeIsGround(tile)) return "ground";
    if (tile == TileType::PressurePlate) return "plate";
    if (tile == TileType::End) return "goal";
    if (tile == TileType::Player) return "hero";
    return lowercase(tileTypeDisplayName(tile));
}

namespace {

using boardSketch::nameOf;

// The layer that a hero walks on, over the floor of layer 0.
constexpr int floorLayer = 0;
constexpr int walkingLayer = 1;

constexpr char openGate = '\'';
constexpr char sunken = 'o';
constexpr char deadHero = 'x';

// What needs no key. `C` is the hero, and the floors are in floorNames.
struct Usual {
    char symbol;
    std::string_view thing;
};
constexpr std::array usualThings {
    Usual { '#', "wall" }, Usual { '%', "ground" }, Usual { 'E', "goal" }, Usual { 'R', "rock" },
    Usual { 'P', "plate" }, Usual { 'G', "gate" }, Usual { 'N', "enemy" }, Usual { 'I', "ice" },
    Usual { 'L', "ladder" }, Usual { '^', "conveyor up" }, Usual { 'v', "conveyor down" },
    Usual { '>', "conveyor right" }, Usual { '<', "conveyor left" },
};
constexpr char heroSymbol = 'C';

enum class Floor : uint8_t { Ground, Nothing, Water, Crumbling, Grate };
struct FloorName {
    Floor floor;
    char symbol;
    std::string_view name;
    TileType tile;
};
constexpr std::array floorNames {
    FloorName { Floor::Ground, '.', "ground", TileType::Ground },
    FloorName { Floor::Nothing, '_', "nothing", TileType::Air },
    FloorName { Floor::Water, '=', "water", TileType::Water },
    FloorName { Floor::Crumbling, '~', "crumbling floor", TileType::CrumblingFloor },
    FloorName { Floor::Grate, ':', "grate floor", TileType::GrateFloor },
};
constexpr bool isEmptySymbol(char symbol) { return symbol == ' ' || symbol == '_' || symbol == '.'; }
// Nothing but a floor.
constexpr bool isPlain(char symbol) { return isEmptySymbol(symbol) || symbol == '=' || symbol == '~' || symbol == ':'; }

// The first letter of a beam's color.
char beamSymbol(BeamColor color)
{
    switch (color) {
    case BeamColor::Green: return 'g';
    case BeamColor::Orange: return 'o';
    case BeamColor::Pink: return 'p';
    case BeamColor::Blue: return 'b';
    case BeamColor::Yellow: return 'y';
    case BeamColor::Red: return 'r';
    }
    return '+';
}

struct NamedColor {
    std::string_view name;
    Vec3 color;
};
// Yellow is the color that the Maker starts with. Only a red gate opens in
// red light, so red here is the red of the light.
constexpr std::array namedColors {
    NamedColor { "yellow", { 1.0f, 0.72f, 0.12f } }, NamedColor { "cyan", { 0.0f, 0.98f, 1.0f } },
    NamedColor { "purple", { 0.48f, 0.0f, 1.0f } }, NamedColor { "green", { 0.28f, 0.95f, 0.34f } },
    NamedColor { "red", { 1.0f, 0.035f, 0.025f } }, NamedColor { "blue", { 0.15f, 0.35f, 1.0f } },
    NamedColor { "orange", { 1.0f, 0.42f, 0.08f } }, NamedColor { "pink", { 1.0f, 0.35f, 0.75f } },
    NamedColor { "white", { 0.95f, 0.95f, 0.95f } },
};
constexpr Vec3 usualLinkColor = namedColors[0].color;
constexpr Vec3 usualPortalColor = namedColors[2].color;

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error(message); }

std::vector<std::string> wordsOf(std::string_view text)
{
    std::vector<std::string> words;
    while (!text.empty()) {
        const std::size_t start = text.find_first_not_of(" \t\r");
        if (start == std::string_view::npos) break;
        const std::size_t end = std::min(text.find_first_of(" \t\r", start), text.size());
        words.emplace_back(text.substr(start, end - start));
        text.remove_prefix(end);
    }
    return words;
}

std::string joined(std::span<const std::string> words)
{
    std::string text;
    for (const std::string& word : words) text += (text.empty() ? "" : " ") + word;
    return text;
}

// ------------------------------------------------------------------- Names

const std::map<std::string, TileType, std::less<>>& tilesByName()
{
    static const auto tiles = [] {
        std::map<std::string, TileType, std::less<>> result {
            { "wall", TileType::Wall }, { "ground", TileType::Ground },
            { "pressure plate", TileType::PressurePlate }, { "end", TileType::End },
            { "nothing", TileType::Air },
        };
        const auto& definitions = tileTypeDefinitions();
        for (const auto& definition : definitions) result.try_emplace(nameOf(definition.type), definition.type);
        // A mirror's own name is that of a magic one, so names that are shown
        // come first.
        for (const auto& definition : definitions)
            result.try_emplace(lowercase(definition.name), definition.type);
        return result;
    }();
    return tiles;
}

std::string colorName(Vec3 color)
{
    for (const NamedColor& named : namedColors) {
        if (linkColors::same(named.color, color)) return std::string(named.name);
    }
    const auto [red, green, blue] = linkColors::key(color);
    std::array<char, 8> text {};
    std::snprintf(text.data(), text.size(), "#%02x%02x%02x", static_cast<unsigned>(red),
        static_cast<unsigned>(green), static_cast<unsigned>(blue));
    return text.data();
}

std::optional<Vec3> colorFromName(std::string_view name)
{
    if (const auto* named = findIn(namedColors, name, &NamedColor::name)) return named->color;
    uint32_t value = 0;
    if (name.size() != 7 || name.front() != '#' ||
        std::from_chars(name.data() + 1, name.data() + 7, value, 16).ptr != name.data() + 7) {
        return std::nullopt;
    }
    const auto channel = [&](int shift) { return static_cast<float>((value >> shift) & 0xffU) / 255.0f; };
    return Vec3 { channel(16), channel(8), channel(0) };
}

bool isDevice(TileType tile)
{
    return tile == TileType::Gate || tileTypeIsRotator(tile) || tileTypeIsLockPlate(tile) ||
        tileTypeIsPiston(tile) || tileTypeIsMinecart(tile);
}

// The color that a tile has when its thing names none. Movable objects and heroes
// have none: only linked ones are colored.
std::optional<Vec3> usualColor(TileType tile)
{
    if (tileTypeIsPortal(tile)) return usualPortalColor;
    if (tileTypeIsSignalSource(tile) || isDevice(tile)) return usualLinkColor;
    return std::nullopt;
}

std::string describe(TileType tile, std::optional<Vec3> color)
{
    std::string text = nameOf(tile);
    const auto usual = usualColor(tile);
    if (color && !(usual && linkColors::same(*usual, *color))) text += " " + colorName(*color);
    return text;
}

// A minecart's first direction, by Puzzle::Minecart::initialDirection, and the
// way a hero looks at first.
constexpr std::array<std::string_view, 4> sideNames { "north", "east", "south", "west" };
constexpr uint8_t heroSide = 2;

// ----------------------------------------------------------------- Reading

struct Thing {
    TileType tile = TileType::Air;
    std::optional<Vec3> color;
    // An open gate or an enabled lock plate.
    bool switchedOn = false;
    bool lifting = false;
    // A wardrobe that leads from top to bottom.
    bool vertical = false;
    // Where an elevator stops, and which way a minecart starts or a hero looks.
    std::vector<int> stops {};
    std::optional<uint8_t> direction {};

    // Whether the board's record of it has more than a color.
    [[nodiscard]] bool hasSettings() const { return switchedOn || lifting || vertical || !stops.empty() || direction; }
};

// What one character of a drawing stands for.
struct CellContents {
    // From the one on top to the lowest.
    std::vector<Thing> things;
    std::optional<Floor> floor;
    // Whether a grate lies over them in their own cell.
    bool underGrate = false;
};
constexpr std::string_view underGrateWords = " under grate";

Thing parseThing(std::span<const std::string> words)
{
    const auto& tiles = tilesByName();
    std::size_t length = words.size();
    auto found = tiles.end();
    for (; length > 0; --length) {
        found = tiles.find(joined(words.first(length)));
        if (found != tiles.end()) break;
    }
    if (length == 0) fail("there is no tile called '" + joined(words) + "'");
    Thing thing { .tile = found->second };
    for (const std::string& word : words.subspan(length)) {
        const auto side = std::ranges::find(sideNames, word);
        int stop = 0;
        if (const auto color = colorFromName(word)) {
            if (!usualColor(thing.tile) && !tileTypeCanSyncMoves(thing.tile))
                fail("a " + found->first + " has no color");
            thing.color = color;
        } else if ((word == "open" && thing.tile == TileType::Gate) ||
            (word == "enabled" && thing.tile == TileType::LockPlate)) {
            thing.switchedOn = true;
        } else if (word == "lifting" && thing.tile == TileType::Gate) {
            thing.lifting = true;
        } else if (tileTypeIsWardrobe(thing.tile) && (word == "vertical" || word == "horizontal")) {
            thing.vertical = word == "vertical";
        } else if ((thing.tile == TileType::Minecart || tileTypeIsPlayerStart(thing.tile)) && side != sideNames.end()) {
            thing.direction = static_cast<uint8_t>(side - sideNames.begin());
        } else if (tileTypeIsElevator(thing.tile) &&
            std::from_chars(word.data(), word.data() + word.size(), stop).ptr == word.data() + word.size()) {
            thing.stops.push_back(stop);
        } else {
            fail("'" + word + "' says nothing about a " + found->first);
        }
    }
    return thing;
}

CellContents parseContents(std::string_view text)
{
    std::vector<std::string> words = wordsOf(lowercase(text));
    CellContents contents;
    if (words.size() > 2 && words.back() == "grate" && words[words.size() - 2] == "under") {
        contents.underGrate = true;
        words.resize(words.size() - 2);
    }
    if (words.empty()) fail("a key needs a tile");
    for (auto start = words.begin();;) {
        const auto end = std::find(start, words.end(), "on");
        const std::span<const std::string> part(start, end);
        if (part.empty()) fail("'on' needs a tile before and after it");
        const auto* floor = end == words.end() ? findIn(floorNames, joined(part), &FloorName::name) : nullptr;
        // Ground by itself is a block of it to walk on or around.
        if (floor && !(floor->floor == Floor::Ground && contents.things.empty())) contents.floor = floor->floor;
        else contents.things.push_back(parseThing(part));
        if (end == words.end()) break;
        start = end + 1;
    }
    return contents;
}

class Parser {
public:
    explicit Parser(std::string_view text)
    {
        for (std::size_t start = 0; start <= text.size();) {
            const std::size_t end = std::min(text.find('\n', start), text.size());
            std::string line(text.substr(start, end - start));
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines_.push_back(std::move(line));
            start = end + 1;
        }
        for (const Usual& usual : usualThings) keys_[usual.symbol] = parseContents(usual.thing);
        for (const FloorName& floor : floorNames) keys_[floor.symbol] = { .floor = floor.floor };
        keys_[' '] = { .floor = Floor::Nothing };
        setHero("paladin");
    }

    Puzzle::Definition parse()
    {
        for (; line_ < lines_.size(); ++line_) {
            try {
                readLine(lines_[line_]);
            } catch (const std::exception& error) {
                fail("line " + std::to_string(line_ + 1) + ": " + error.what());
            }
        }
        const auto board = std::ranges::find(sections_, SectionKind::Board, &Section::kind);
        if (board == sections_.end() || board->rows.empty()) fail("a drawing needs rows after 'board'");
        return build();
    }

private:
    enum class SectionKind : uint8_t { Floor, Board, Above };
    struct Row {
        std::string cells;
        std::size_t line = 0;
    };
    struct Section {
        SectionKind kind = SectionKind::Board;
        std::vector<Row> rows;
    };

    void setHero(const std::string& name)
    {
        const auto hero = std::ranges::find(characterRoster, name, &CharacterDefinition::name);
        if (hero == characterRoster.end()) fail("there is no hero called '" + name + "'");
        hero_ = hero->type;
        // The first hero has no start tile but the general one.
        keys_[heroSymbol] = { .things = { { .tile = hero->startTile } } };
    }

    void readLine(const std::string& line)
    {
        if (line == "floor" || line == "board" || line == "above") {
            const auto kind = line == "floor" ? SectionKind::Floor
                : line == "board" ? SectionKind::Board : SectionKind::Above;
            const bool inOrder = kind == SectionKind::Floor ? sections_.empty()
                : kind == SectionKind::Board
                ? sections_.empty() || (sections_.size() == 1 && sections_[0].kind == SectionKind::Floor)
                : !sections_.empty() && sections_.back().kind != SectionKind::Floor;
            if (!inOrder) fail("the order is 'floor', if there is one, then 'board', then each 'above'");
            sections_.push_back({ kind, {} });
            return;
        }
        if (!sections_.empty()) {
            // Empty rows only separate the drawings.
            if (!line.empty()) sections_.back().rows.push_back({ line, line_ + 1 });
            return;
        }
        const std::vector<std::string> words = wordsOf(line);
        if (words.empty() || words[0].starts_with("//")) return;
        if (words[0].starts_with('@')) {
            records_.push_back(line);
        } else if (words[0] == "hero" && words.size() == 2) {
            setHero(lowercase(words[1]));
        } else if (words[0] == "water" && words.size() == 2) {
            int layer = -1;
            (void)std::from_chars(words[1].data(), words[1].data() + words[1].size(), layer);
            if (layer < 0) fail("water needs the number of a layer");
            waterLayer_ = layer;
        } else if (words[0] == "key" && words.size() >= 3 && words[1].size() == 1) {
            const char symbol = words[1][0];
            if (isEmptySymbol(symbol)) fail("'" + words[1] + "' is always an empty cell");
            keys_[symbol] = parseContents(joined(std::span(words).subspan(2)));
        } else if (words[0] == "fence" && words.size() == 3) {
            readFence(words);
        } else {
            fail("'" + line + "' is not a hero, key, fence, water, '@' record, 'floor', 'board' or 'above'");
        }
    }

    void readFence(const std::vector<std::string>& words)
    {
        GridPosition3 cell { 0, 0, walkingLayer };
        const char* const end = words[1].data() + words[1].size();
        const auto x = std::from_chars(words[1].data(), end, cell.x);
        const auto y = x.ptr != end && *x.ptr == ',' ? std::from_chars(x.ptr + 1, end, cell.y) : x;
        const auto side = tilesByName().find("fence " + lowercase(words[2]));
        if (x.ec != std::errc {} || y.ec != std::errc {} || x.ptr == y.ptr || y.ptr != end ||
            side == tilesByName().end()) {
            fail("a fence is written as in 'fence 3,2 east', with the column and the row from 0");
        }
        fences_.push_back({ cell, side->second });
    }

    Puzzle::Definition build()
    {
        std::size_t width = 0;
        std::size_t height = 0;
        for (const Section& section : sections_) {
            height = std::max(height, section.rows.size());
            for (const Row& row : section.rows) width = std::max(width, row.cells.size());
        }
        editor_.setHistoryLimits({ .maxRecords = 0, .maxBytes = 0 });
        editor_.newDocument(static_cast<int>(width), static_cast<int>(height), false);
        editor_.setCharacter(hero_);
        const bool ownFloor = sections_.front().kind == SectionKind::Floor;
        // Water is a whole layer, which also makes the sea around a board,
        // unless some of the layer is open air.
        if (!waterLayer_ && !ownFloor && uses(Floor::Water) && !uses(Floor::Nothing)) waterLayer_ = floorLayer;
        for (int y = 0; std::cmp_less(y, height); ++y) {
            for (int x = 0; std::cmp_less(x, width); ++x) {
                place({ x, y, floorLayer }, TileType::Air);
                place({ x, y, walkingLayer }, TileType::Air);
            }
        }
        if (waterLayer_) {
            editor_.clearStatus();
            editor_.setWaterLayer(static_cast<uint32_t>(*waterLayer_));
            if (editor_.waterLayer() != static_cast<uint32_t>(*waterLayer_)) fail(editor_.status());
        }
        int layer = ownFloor ? floorLayer : walkingLayer;
        for (const Section& section : sections_) {
            for (std::size_t y = 0; y < section.rows.size(); ++y) {
                const Row& row = section.rows[y];
                try {
                    drawRow(section.kind, row.cells, static_cast<int>(y), layer, ownFloor);
                } catch (const std::exception& error) {
                    fail("line " + std::to_string(row.line) + ": " + error.what());
                }
            }
            ++layer;
        }
        for (const auto& fence : fences_) place(fence.cell, fence.tile);

        Puzzle::Definition definition = editor_.documentDefinition();
        for (const auto& [cell, thing] : withSettings_) {
            if (auto* gate = findIn(definition.gates, cell, &Puzzle::Gate::cell)) {
                gate->startOpen = thing.switchedOn;
                gate->lifts = thing.lifting;
            }
            if (auto* plate = findIn(definition.lockPlates, cell, &Puzzle::LockPlate::cell))
                plate->startEnabled = thing.switchedOn;
            if (auto* elevator = findIn(definition.elevators, cell, &Puzzle::Elevator::cell);
                elevator && !thing.stops.empty()) elevator->levels = thing.stops;
            if (auto* cart = findIn(definition.minecarts, cell, &Puzzle::Minecart::cell); cart && thing.direction)
                cart->initialDirection = *thing.direction;
            if (thing.vertical) definition.tileRotations.push_back({ cell, 1 });
            if (tileTypeIsPlayerStart(thing.tile) && thing.direction.value_or(heroSide) != heroSide) {
                definition.tileRotations.push_back(
                    { cell, static_cast<uint8_t>((*thing.direction + 4 - heroSide) % 4) });
            }
        }
        if (records_.empty()) return onPlainGround(std::move(definition));
        auto lines = Puzzle::serializeDefinition(definition);
        const auto layers = std::ranges::find_if(
            lines, [](const std::string& line) { return line.starts_with("@layer"); });
        lines.insert(layers, records_.begin(), records_.end());
        return onPlainGround(Puzzle::parseDefinition(lines, "drawing"));
    }

    // Without a map of its own the ground is a mix of grass, stone and leaves,
    // whose patches say nothing about the puzzle.
    [[nodiscard]] static Puzzle::Definition onPlainGround(Puzzle::Definition definition)
    {
        if (definition.groundSplats.empty()) {
            auto grass = PuzzleEditor::defaultGroundSplat();
            grass.detail = grass.texture2 = grass.texture3 = grass.base;
            definition.groundSplats.push_back(std::move(grass));
        }
        return definition;
    }

    [[nodiscard]] bool uses(Floor floor) const
    {
        const auto& rows = std::ranges::find(sections_, SectionKind::Board, &Section::kind)->rows;
        return std::ranges::any_of(rows, [&](const Row& row) {
            return std::ranges::any_of(row.cells, [&](char symbol) {
                const auto key = keys_.find(symbol);
                return key != keys_.end() && key->second.floor.value_or(Floor::Ground) == floor;
            });
        });
    }

    void drawRow(SectionKind kind, const std::string& cells, int y, int layer, bool ownFloor)
    {
        for (int x = 0; std::cmp_less(x, cells.size()); ++x) {
            const char symbol = cells[static_cast<std::size_t>(x)];
            const auto key = keys_.find(symbol);
            if (key == keys_.end()) {
                fail(std::string("'") + symbol + "' has no meaning yet: add a line such as 'key " + symbol +
                    "  round rock' before 'board'");
            }
            const CellContents& contents = key->second;
            const GridPosition3 cell { x, y, layer };
            if (kind == SectionKind::Board && !ownFloor) {
                placeFloor({ x, y, floorLayer }, contents.floor.value_or(Floor::Ground));
            } else if (contents.floor && !isEmptySymbol(symbol)) {
                if (!contents.things.empty()) fail("only the cells of a 'board' without a 'floor' say what is below");
                placeFloor(cell, *contents.floor);
            }
            // A thing that stands on another is painted over it.
            for (auto thing = contents.things.rbegin(); thing != contents.things.rend(); ++thing) {
                editor_.setActiveLinkColor(thing->color.value_or(usualColor(thing->tile).value_or(usualLinkColor)));
                // A stream is painted over the water it runs through.
                if (tileTypeIsWaterStream(thing->tile)) placeFloor(cell, Floor::Water);
                place(cell, thing->tile);
                if (thing->hasSettings()) withSettings_.emplace_back(cell, *thing);
                if (thing->color && tileTypeCanSyncMoves(thing->tile)) {
                    editor_.clearStatus();
                    if (!editor_.setLinkColor(cell, *thing->color) && !editor_.objectLinkColorAt(cell))
                        fail(editor_.status());
                }
            }
            if (contents.underGrate) place(cell, TileType::GrateFloor);
            if (contents.things.size() > 1 && !findIn(editor_.coveredPlates(), cell, &Puzzle::Plate::cell)) {
                fail("a " + nameOf(contents.things[0].tile) + " cannot stand on a " +
                    nameOf(contents.things[1].tile));
            }
        }
    }

    void placeFloor(GridPosition3 cell, Floor floor)
    {
        if (floor == Floor::Nothing || (floor == Floor::Water && waterLayer_ == cell.z)) return;
        place(cell, findIn(floorNames, floor, &FloorName::floor)->tile);
    }

    void place(GridPosition3 cell, TileType tile)
    {
        editor_.clearStatus();
        // Clearing a clear cell changes nothing, and is no mistake.
        if (!editor_.setCell(cell, tile) && tile != TileType::Air) fail(editor_.status());
    }

    std::vector<std::string> lines_;
    std::size_t line_ = 0;
    std::map<char, CellContents> keys_;
    CharacterType hero_ = CharacterType::Rogue;
    std::vector<std::string> records_;
    std::vector<Puzzle::Fence> fences_;
    std::vector<Section> sections_;
    std::vector<std::pair<GridPosition3, Thing>> withSettings_;
    // Every empty cell of it is water.
    std::optional<int> waterLayer_;
    PuzzleEditor editor_;
};

// ----------------------------------------------------------------- Writing

// A character for something new: one of its own letters if there is any left.
char freeSymbol(const std::string& thing, const std::set<char>& taken)
{
    const auto free = [&](char symbol) {
        return symbol != heroSymbol && !taken.contains(symbol) && !findIn(usualThings, symbol, &Usual::symbol) &&
            !findIn(floorNames, symbol, &FloorName::symbol);
    };
    const auto upper = [](char c) { return static_cast<char>(c - 'a' + 'A'); };
    for (const std::string& word : wordsOf(thing)) {
        for (const char c : { word[0], word[0] >= 'a' && word[0] <= 'z' ? upper(word[0]) : ' ' })
            if (c != ' ' && word != "on" && free(c)) return c;
    }
    for (const std::string_view symbols :
        { std::string_view("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!$&*+-/:;?@"),
            std::string_view("\"(),[\\]`{|}") }) {
        for (const char c : symbols)
            if (free(c)) return c;
    }
    fail("the board has more kinds of things than there are characters");
}

const Usual* usualThing(std::string_view thing) { return findIn(usualThings, thing, &Usual::thing); }

// The color of what is in a cell, from a board whose links are colors.
std::optional<Vec3> colorOf(const Puzzle::Definition& definition, GridPosition3 cell, TileType tile)
{
    std::optional<Vec3> color;
    const auto look = [&](const auto& record) {
        if (record.cell == cell) color = record.color;
    };
    if (tileTypeCanSyncMoves(tile)) std::ranges::for_each(definition.objectLinks, look);
    else if (tileTypeIsPortal(tile)) std::ranges::for_each(definition.portals, look);
    else if (tileTypeIsSignalSource(tile)) std::ranges::for_each(definition.linkColors, look);
    else if (tile == TileType::Gate) std::ranges::for_each(definition.gates, look);
    else if (tileTypeIsRotator(tile)) std::ranges::for_each(definition.rotators, look);
    else if (tileTypeIsLockPlate(tile)) std::ranges::for_each(definition.lockPlates, look);
    else if (tileTypeIsPiston(tile)) std::ranges::for_each(definition.pistons, look);
    else if (tileTypeIsMinecart(tile)) std::ranges::for_each(definition.minecarts, look);
    return color;
}

class Writer {
public:
    explicit Writer(const Puzzle::Definition& definition)
        : definition_(definition)
    {
        linkColors::groupByColor(definition_);
    }

    std::string write()
    {
        nameHero();
        int depth = static_cast<int>(definition_.layers.size());
        // Layers with nothing in them are left over from the Maker.
        while (depth > walkingLayer + 1 && isEmpty(depth - 1)) --depth;
        const bool plainFloor = floorIsPlain();
        std::string drawings;
        if (!plainFloor) drawings += "floor\n" + layer(floorLayer, false);
        // A board with nothing over its floor still has the layer to walk on.
        for (int z = walkingLayer; z < std::max(depth, walkingLayer + 1); ++z) {
            const std::string rows = layer(z, z == walkingLayer && plainFloor);
            drawings += (z == walkingLayer ? "board\n" : "above\n") + rows;
        }
        std::string text = "hero " + std::string(characterDefinition(hero_).name) + "\n";
        // Without a floor of its own, that there is water and no hole says as much.
        if (definition_.waterLayer && (!plainFloor || !waterFillsFloor()))
            text += "water " + std::to_string(*definition_.waterLayer) + "\n";
        for (const auto& [thing, symbol] : keys_) {
            if (named_.contains(symbol)) text += std::string("key ") + symbol + "  " + thing + "\n";
        }
        for (const auto& fence : definition_.fences) {
            if (fence.tile == TileType::GrateFloor) continue;
            const std::string side = nameOf(fence.tile).substr(std::string_view("fence ").size());
            text += (fence.cell.z == walkingLayer ? "fence " : "// on another layer: fence ") +
                std::to_string(fence.cell.x) + "," + std::to_string(fence.cell.y) + " " + side + "\n";
        }
        return text + drawings;
    }

private:
    // `C` is the generic start, or else the first hero there is.
    void nameHero()
    {
        hero_ = definition_.character.value_or(CharacterType::Rogue);
        std::optional<TileType> first;
        bool generic = false;
        authored::forEachCell(definition_.layers, [&](GridPosition3, char symbol) {
            const TileType tile = charToTileType(symbol).value_or(TileType::Air);
            if (!tileTypeIsPlayerStart(tile)) return;
            generic |= tile == TileType::Player;
            if (!first) first = tile;
        });
        if (first && !generic) hero_ = characterForStartTile(*first);
        keys_.emplace(nameOf(generic ? TileType::Player : startTileForCharacter(hero_)), heroSymbol);
    }

    [[nodiscard]] TileType tileAt(GridPosition3 cell) const
    {
        const TileType tile = Puzzle::authoredTile(definition_.layers, cell);
        const bool water = tile == TileType::Air && definition_.waterLayer == static_cast<uint32_t>(cell.z);
        return water ? TileType::Water : tile;
    }

    [[nodiscard]] static const FloorName* floorOf(TileType tile)
    {
        return findIn(floorNames, tileTypeIsGround(tile) ? TileType::Ground : tile, &FloorName::tile);
    }

    [[nodiscard]] bool floorIsPlain() const
    {
        bool plain = true;
        forEachCell(floorLayer, [&](GridPosition3 cell) {
            const TileType over = tileAt({ cell.x, cell.y, walkingLayer });
            plain &= floorOf(tileAt(cell)) && (over == TileType::Air || tileTypeIsGround(over) || !floorOf(over)) &&
                !tileTypeIsWaterStream(over);
        });
        return plain;
    }

    // Whether the plain floor has any water, all of it from the water's layer.
    [[nodiscard]] bool waterFillsFloor() const
    {
        bool any = false;
        forEachCell(floorLayer, [&](GridPosition3 cell) { any |= tileAt(cell) == TileType::Water; });
        return any && definition_.waterLayer == static_cast<uint32_t>(floorLayer);
    }

    [[nodiscard]] bool isEmpty(int z) const
    {
        bool empty = definition_.waterLayer != static_cast<uint32_t>(z);
        forEachCell(z, [&](GridPosition3 cell) { empty &= tileAt(cell) == TileType::Air; });
        return empty;
    }

    void forEachCell(int z, const auto& visit) const
    {
        const auto [width, height] = size();
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) visit(GridPosition3 { x, y, z });
    }

    [[nodiscard]] GridPosition size() const
    {
        std::size_t width = 0;
        std::size_t height = 0;
        for (const auto& rows : definition_.layers) {
            height = std::max(height, rows.size());
            for (const std::string& row : rows) width = std::max(width, row.size());
        }
        return { static_cast<int>(width), static_cast<int>(height) };
    }

    [[nodiscard]] std::string thingsAt(GridPosition3 cell) const
    {
        const TileType top = tileAt(cell);
        if (top == TileType::Air) return {};
        const auto describeHere = [&](TileType tile) {
            return describe(tile, colorOf(definition_, cell, tile)) + settingsOf(cell, tile);
        };
        const auto* plate = findIn(definition_.plates, cell, &Puzzle::Plate::cell);
        return describeHere(top) + (plate ? " on " + describeHere(plate->tile) : "");
    }

    [[nodiscard]] bool isUnderGrate(GridPosition3 cell) const
    {
        return contains(definition_.fences, Puzzle::Fence { cell, TileType::GrateFloor });
    }

    // As parseThing() reads them. The usual ones are left out.
    [[nodiscard]] std::string settingsOf(GridPosition3 cell, TileType tile) const
    {
        const auto* gate = findIn(definition_.gates, cell, &Puzzle::Gate::cell);
        if (tile == TileType::Gate) {
            return std::string(gate && gate->startOpen ? " open" : "") + (gate && gate->lifts ? " lifting" : "");
        }
        const auto* lock = findIn(definition_.lockPlates, cell, &Puzzle::LockPlate::cell);
        if (tile == TileType::LockPlate) return lock && lock->startEnabled ? " enabled" : "";
        const auto* cart = findIn(definition_.minecarts, cell, &Puzzle::Minecart::cell);
        if (tile == TileType::Minecart && cart) return " " + std::string(sideNames[cart->initialDirection % 4]);
        const auto* turned = findIn(definition_.tileRotations, cell, &Puzzle::TileRotation::cell);
        if (tileTypeIsPlayerStart(tile))
            return turned ? " " + std::string(sideNames[(turned->quarterTurns + heroSide) % 4]) : "";
        if (tileTypeIsWardrobe(tile)) return turned && turned->quarterTurns % 2 != 0 ? " vertical" : "";
        std::string stops;
        if (const auto* elevator = findIn(definition_.elevators, cell, &Puzzle::Elevator::cell);
            tileTypeIsElevator(tile) && elevator) {
            for (const int level : elevator->levels) stops += " " + std::to_string(level);
        }
        return stops;
    }

    std::string layer(int z, bool withFloor)
    {
        std::string rows;
        std::string row;
        forEachCell(z, [&](GridPosition3 cell) {
            if (cell.x == 0 && cell.y > 0) rows += std::exchange(row, {}) + "\n";
            std::string things = thingsAt(cell);
            const std::string_view over = isUnderGrate(cell) ? underGrateWords : std::string_view {};
            if (!withFloor) {
                row += things.empty() ? '.' : symbolFor(things.append(over));
                return;
            }
            const FloorName& floor = *floorOf(tileAt({ cell.x, cell.y, floorLayer }));
            if (things.empty()) {
                row += floor.symbol;
                return;
            }
            // What fills its whole cell hides what is below it.
            const bool hidesFloor = things == "wall" || things == "ground";
            if (floor.floor != Floor::Ground && !hidesFloor) things += " on " + std::string(floor.name);
            row += symbolFor(things.append(over));
        });
        return rows + row + "\n";
    }

    char symbolFor(const std::string& things)
    {
        if (const Usual* usual = usualThing(things)) return usual->symbol;
        // Above the walking layer, a floor's tile is a thing of its own.
        if (const auto* floor = findIn(floorNames, things, &FloorName::name)) return floor->symbol;
        const auto known = keys_.find(things);
        if (known != keys_.end()) return known->second;
        const char symbol = freeSymbol(things, named_);
        named_.insert(symbol);
        keys_.emplace(things, symbol);
        return symbol;
    }

    Puzzle::Definition definition_;
    CharacterType hero_ = CharacterType::Rogue;
    std::map<std::string, char> keys_;
    std::set<char> named_;
};

} // namespace

Puzzle::Definition boardSketch::parse(std::string_view text) { return Parser(text).parse(); }

bool boardSketch::isBoardFile(const std::filesystem::path& path) { return path.extension() == ".scr"; }

Puzzle::Definition boardSketch::load(const std::filesystem::path& path)
{
    if (isBoardFile(path)) return Puzzle::loadDefinitionFromFile(path);
    std::ifstream file(path, std::ios::binary);
    if (!file) fail("cannot open " + path.string());
    const std::string text { std::istreambuf_iterator<char>(file), {} };
    try {
        return parse(text);
    } catch (const std::exception& error) {
        fail(path.string() + ", " + error.what());
    }
}

std::string boardSketch::write(const Puzzle::Definition& definition) { return Writer(definition).write(); }

// ------------------------------------------------------- A board in play

BoardStateDrawing::BoardStateDrawing(const Puzzle& puzzle, const Puzzle::Definition& definition)
    : puzzle_(puzzle)
    , colors_(definition)
{
    linkColors::groupByColor(colors_);
    taken_ = { openGate, sunken, deadHero };
}

std::string BoardStateDrawing::draw(const GameState& state)
{
    const int width = static_cast<int>(puzzle_.width());
    const int height = static_cast<int>(puzzle_.height());
    std::string heading;
    std::vector<std::string> rows(static_cast<std::size_t>(height));
    const auto addColumn = [&](std::string title, const std::vector<std::string>& cells) {
        title.resize(std::max(title.size(), static_cast<std::size_t>(width)), ' ');
        heading += title + "   ";
        for (std::size_t y = 0; y < cells.size(); ++y)
            rows[y] += cells[y] + std::string(title.size() - cells[y].size() + 3, ' ');
    };
    for (int z = 0; z <= static_cast<int>(puzzle_.depth()); ++z) {
        std::vector<std::string> cells(static_cast<std::size_t>(height));
        bool worthSeeing = z == walkingLayer;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const char symbol = symbolAt(state, { x, y, z });
                cells[static_cast<std::size_t>(y)] += symbol;
                // The floor shows through what is over it.
                worthSeeing |= !isPlain(symbol) &&
                    (z > floorLayer || (symbol != '%' && symbol != '#' && symbol != sunken && symbol != deadHero));
            }
        }
        if (worthSeeing) addColumn("layer " + std::to_string(z), cells);
    }
    std::map<int, std::vector<std::string>> light;
    for (const auto& lit : rules::traceBeams(puzzle_, state).cells) {
        auto& cells = light.try_emplace(lit.cell.z, static_cast<std::size_t>(height),
            std::string(static_cast<std::size_t>(width), '.')).first->second;
        char& symbol = cells[static_cast<std::size_t>(lit.cell.y)][static_cast<std::size_t>(lit.cell.x)];
        const char color = beamSymbol(lit.color);
        symbol = symbol == '.' || symbol == color ? color : '+';
    }
    for (const auto& [z, cells] : light) addColumn("light " + std::to_string(z), cells);

    const auto trimmed = [](std::string line) {
        line.erase(line.find_last_not_of(' ') + 1);
        return line + "\n";
    };
    std::string text = trimmed(heading);
    for (const std::string& row : rows) text += trimmed(row);
    return text;
}

char BoardStateDrawing::symbolAt(const GameState& state, GridPosition3 cell)
{
    // Units first: a hero in lit terrain stands inside it.
    for (const auto& hero : state.players) {
        if (hero.cell != cell) continue;
        if (hero.dead) return deadHero;
        const std::string name(characterDefinition(hero.character.value_or(puzzle_.character())).name);
        return state.players.size() == 1 ? heroSymbol : symbolFor(name);
    }
    for (const auto& unit : state.movables) {
        if (unit.dead || unit.fallen || unit.cell != cell) continue;
        // A pad shows when nothing is on it.
        if (unit.type == TileType::LilyPad && rules::liveUnitAt(state, cell)) continue;
        const auto index = static_cast<std::size_t>(&unit - state.movables.data());
        // A hero that turned to crystal is a unit that the board began without.
        const auto color = index < puzzle_.movableTiles().size() ? puzzle_.movableLinkColor(index) : std::nullopt;
        return symbolFor(describe(rotateTileType(unit.type, unit.quarterTurns), color));
    }
    for (const auto& enemy : state.enemies) {
        if (!enemy.dead && !enemy.fallen && enemy.cell == cell) return symbolFor("enemy");
    }
    // Under all that stands on it.
    if (rules::fallenMovableAt(state, cell) || rules::fallenEnemyAt(state, cell)) return sunken;
    for (std::size_t index = 0; index < puzzle_.pistons().size(); ++index) {
        if (index < state.pistons.size() && state.pistons[index].extended &&
            rules::pistonHeadCell(puzzle_, puzzle_.pistons()[index]) == cell) {
            return symbolFor("piston head");
        }
    }
    for (std::size_t index = 0; index < puzzle_.minecarts().size(); ++index) {
        if (rules::minecartPlatformCell(puzzle_, state, index) == cell)
            return symbolFor(describe(TileType::Minecart, puzzle_.minecarts()[index].color));
    }
    if (rules::elevatorPlatformAt(puzzle_, state, cell)) return symbolFor("elevator");

    const TileType tile = rules::liveTileAt(puzzle_, state, cell);
    if (tileTypeIsGate(tile) && rules::cellAllowsEntity(puzzle_, state, cell)) return openGate;
    if (tile == TileType::Water) return '=';
    if (tile != TileType::Air) return symbolFor(describe(tile, colorOf(colors_, cell, tile)));
    if (cell.z == floorLayer) return ' ';

    // Nothing here, so what a hero would stand on.
    const GridPosition3 below { cell.x, cell.y, cell.z - 1 };
    for (const auto& hero : state.players) {
        if (hero.dead && hero.cell == below) return deadHero;
    }
    const TileType floor = rules::supportingTileAt(puzzle_, state, cell).value_or(TileType::Air);
    if (floor == TileType::Air) return cell.z == walkingLayer ? '_' : ' ';
    if (tileTypeIsWater(floor)) return '=';
    return floor == TileType::CrumblingFloor ? '~' : floor == TileType::GrateFloor ? ':' : '.';
}

char BoardStateDrawing::symbolFor(const std::string& thing)
{
    if (const Usual* usual = usualThing(thing)) return usual->symbol;
    if (const auto* floor = findIn(floorNames, thing, &FloorName::name)) return floor->symbol;
    const auto known = symbols_.find(thing);
    if (known != symbols_.end()) return known->second;
    const char symbol = freeSymbol(thing, taken_);
    taken_.insert(symbol);
    symbols_.emplace(thing, symbol);
    return symbol;
}

std::string BoardStateDrawing::key() const
{
    std::string text;
    for (const auto& [thing, symbol] : symbols_) text += std::string("  ") + symbol + "  " + thing + "\n";
    return text;
}

} // namespace sokoban
