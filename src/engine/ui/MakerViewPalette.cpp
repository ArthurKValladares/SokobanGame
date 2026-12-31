#include "engine/Lookup.hpp"
#include "engine/ui/MakerViewParts.hpp"

#include "engine/FrameArray.hpp"
#include "engine/TileTypes.hpp"
#include "engine/ui/MakerControls.hpp"
#include "engine/ui/MakerDecorationPalette.hpp"
#include "engine/ui/MakerPaletteVariants.hpp"
#include "engine/ui/MakerTileGuide.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace sokoban {

using namespace makerView;

namespace {

constexpr float tileHeight = 32.0f;
constexpr float groupHeight = 28.0f;
constexpr float expandedGroupGap = 6.0f;
constexpr float collapsedGroupGap = 2.0f;
constexpr float guideHeight = 157.0f;
constexpr float compactGuideHeight = 108.0f;
constexpr float paletteHeaderHeight = 42.0f;
constexpr Vec4 tileGroupPaper { 0.760f, 0.833f, 0.800f, 1.0f };

constexpr std::array basics {
    TileType::Ground,
    TileType::Wall,
    TileType::CliffWall,
    TileType::HedgeWall,
    TileType::SandstoneWall,
    TileType::BasaltWall,
    TileType::MossyRuinWall,
    TileType::LogPalisadeWall,
    TileType::AdobeWall,
    TileType::StackedSlateWall,
    TileType::IceBlockWall,
    TileType::PackedSnowWall,
    TileType::Rock,
    TileType::End,
};
constexpr std::array terrain {
    TileType::Ladder,         TileType::Water,      TileType::StreamUp,
    TileType::LilyPad,        TileType::FenceNorth, TileType::CrumblingFloor,
    TileType::GrateFloor,
};
constexpr auto characters = [] {
    std::array<TileType, characterRoster.size() - 1> tiles {};
    auto next = tiles.begin();
    for (const auto& character : characterRoster) {
        if (character.type != CharacterType::Lorekeeper) *next++ = character.startTile;
    }
    return tiles;
}();
constexpr std::array overworldCharacters { characterDefinition(CharacterType::Lorekeeper).startTile };
// The wardrobe family row exposes all roster wardrobes through its variant picker.
constexpr std::array furnishings { TileType::LecternNorth, TileType::WardrobeRogue };
constexpr std::array objects {
    TileType::RoundRock,
    TileType::Gem,
    TileType::Crystal,
    TileType::SkippingCrystal,
    TileType::Tree,
    TileType::Ice,
    TileType::PlainMirrorNorthWest,
    TileType::PlainMirrorUpNorth,
    TileType::PlainMirrorDownNorth,
    TileType::MagicMirrorNorthWest,
    TileType::CrystalMagicMirrorNorthWest,
    TileType::MagicMirrorUpNorth,
    TileType::MagicMirrorDownNorth,
    TileType::RobotNorth,
    TileType::Enemy,
};
constexpr std::array mechanisms {
    TileType::PressurePlate,
    TileType::GemReceiver,
    TileType::Gate,
    TileType::EnemyGate,
    TileType::LockPlate,
    TileType::ButtonNorth,
    TileType::LeverNorth,
    TileType::ConveyorUp,
    TileType::RotatorClockwise,
    TileType::RotatorCounterClockwise,
    TileType::PistonNorth,
    TileType::PistonUp,
    TileType::Elevator,
    TileType::PortalNorth,
    TileType::TurretNorth,
    TileType::BeamEmitterGreenNorth,
    TileType::BeamEmitterOrangeNorth,
    TileType::BeamEmitterPinkNorth,
    TileType::BeamEmitterBlueNorth,
    TileType::BeamEmitterYellowNorth,
    TileType::BeamEmitterRedNorth,
    TileType::BeamEmitterGreenUp,
    TileType::BeamEmitterGreenDown,
    TileType::CrystalBeamEmitterGreenNorth,
    TileType::CrystalBeamEmitterOrangeNorth,
    TileType::CrystalBeamEmitterPinkNorth,
    TileType::CrystalBeamEmitterBlueNorth,
    TileType::CrystalBeamEmitterYellowNorth,
    TileType::CrystalBeamEmitterRedNorth,
    TileType::CrystalBeamEmitterGreenUp,
};
constexpr std::array rail {
    TileType::RailStraightNorthSouth, TileType::RailCornerNorthEast,
    TileType::RailStopNorthSouth,     TileType::Minecart,
    TileType::MinecartGate,
};
constexpr auto powerups = [] {
    std::array<TileType, powerupDefinitions.size()> tiles {};
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        tiles[i] = powerupDefinitions[i].tile;
    }
    return tiles;
}();

struct TileGroup {
    Text label;
    std::span<const TileType> tiles;
};

// In the order of the sections below.
constexpr std::array groups {
    TileGroup { MakerText::Basics, basics },
    TileGroup { MakerText::Terrain, terrain },
    TileGroup { MakerText::Characters, characters },
    TileGroup { MakerText::Overworld, furnishings },
    TileGroup { MakerText::Objects, objects },
    TileGroup { MakerText::Mechanisms, mechanisms },
    TileGroup { MakerText::Rails, rail },
    TileGroup { MakerText::Powerups, powerups },
    TileGroup { MakerText::Decorations, {} },
    TileGroup { MakerText::Underwater, {} },
};
enum Section : std::uint8_t {
    terrainSection = 1,
    charactersSection = 2,
    overworldSection = 3,
    objectsSection = 4,
    decorationsSection = 8,
    underwaterSection = 9,
};

struct PaletteTool {
    std::size_t section;
    MakerCommand command;
    Text label;
    std::string_view aliases;
    Text description;
};

constexpr std::array paletteTools {
    PaletteTool { terrainSection,
                  MakerCommand::ShowGroundPaint,
                  MakerText::GroundPaint,
                  "textures splat map blend mask assignments",
                  MakerText::EditSplatMapsPaintTexturesAnd },
    PaletteTool { decorationsSection,
                  MakerCommand::ShowMeshDecorations,
                  MakerText::MeshDecorations,
                  "lights point light models props transform gizmo shadows",
                  MakerText::PlaceAMeshOrEditIts },
    PaletteTool { decorationsSection,
                  MakerCommand::EditTileDecorations,
                  MakerText::EditPlacedDecorations,
                  "tile foliage grass pebbles moss leaves fence posts slats "
                  "move rotate scale duplicate light",
                  MakerText::SelectAPlacedPieceToMove },
    PaletteTool { terrainSection,
                  MakerCommand::RandomizeRocks,
                  MakerText::RandomizeGround,
                  "bulk rocks variations rotation",
                  MakerText::VaryGroundOnAllLayersOf },
    PaletteTool { terrainSection,
                  MakerCommand::RandomizeWalls,
                  MakerText::RandomizeWalls,
                  "bulk stone cliff variations rotation",
                  MakerText::VaryWallsOnAllLayersOf },
    PaletteTool { decorationsSection,
                  MakerCommand::RandomizeFences,
                  MakerText::RandomizeFences,
                  "bulk posts slats variations",
                  MakerText::VaryPostsAndSlatsOnAll },
};

// The ids of a row are fixed, so that the focus stays on a tile while the
// search and the groups change what is shown.
constexpr UiControlId firstTileId = 100;
constexpr UiControlId firstSectionId = firstTileId - groups.size();
constexpr UiControlId tileGuideId = firstSectionId - 1;
static_assert(tileGuideId > commandId(MakerCommand::ToggleDebugView));
constexpr UiControlId selectorId = firstTileId + tileTypeCount;
constexpr UiControlId firstDecorationId = selectorId + 1;
constexpr UiControlId firstToolId =
    firstDecorationId + TileDecorations::styles.size();
// A row's variation button has the id of its row, moved up by this much.
constexpr UiControlId variationButtonOffset = 10000;

constexpr std::size_t rowCapacity = [] {
    // One for the puzzle selector, and the furnishings are listed under both
    // Overworld and Objects.
    std::size_t count = groups.size() + 1 + furnishings.size() +
        TileDecorations::styles.size() + paletteTools.size();
    for (const auto& group : groups) count += group.tiles.size();
    return count;
}();

// What a row of the palette paints, or the tool it opens. A heading has none
// of these.
struct PaletteItem {
    std::optional<TileType> tile {};
    bool selector = false;
    std::optional<TileDecorations::Style> decoration {};
    const PaletteTool* tool = nullptr;

    [[nodiscard]] bool hasVariations() const
    {
        return decoration ||
            (tile && makerPaletteVariants::hasTileVariants(*tile));
    }
};

struct PaletteRow {
    UiControlId id;
    UiRect bounds;
    std::size_t section;
    PaletteItem item {};

    [[nodiscard]] bool heading() const
    {
        return !item.tile && !item.selector && !item.decoration && !item.tool;
    }
    [[nodiscard]] UiControlId variationId() const
    {
        return id + variationButtonOffset;
    }
    [[nodiscard]] std::optional<UiRect> variationButton(float scale) const
    {
        if (!item.hasVariations()) return std::nullopt;
        const float side = 22.0f * scale;
        return UiRect {
            bounds.position +
                Vec2 { bounds.size.x - side - 2.0f * scale,
                       (bounds.size.y - side) * 0.5f },
            { side, side },
        };
    }
};

// The paper that a group's rows are printed on.
struct PaletteBlock {
    UiRect bounds {};
    float openness = 1.0f;

    bool reveals(UiRect row) const
    {
        return openness == 1.0f || row.position.y < bounds.position.y + bounds.size.y;
    }
};

// Apply the same moving paper edge to pointer regions, icons, labels and
// variation buttons. At rest the palette's normal scroll clip is sufficient.
struct PaletteRowClip {
    UiContext* context;

    PaletteRowClip(UiContext& ui, const PaletteRow& row, const PaletteBlock& block)
        : context(!row.heading() && block.openness < 1.0f ? &ui : nullptr)
    {
        if (context) context->pushClip(block.bounds);
    }
    PaletteRowClip(const PaletteRowClip&) = delete;
    PaletteRowClip& operator=(const PaletteRowClip&) = delete;

    ~PaletteRowClip()
    {
        if (context) context->popClip();
    }
};

// Moves toward one end over a short time, or at once with no time passing.
float advanceSlide(float& progress, bool forward, float dt)
{
    constexpr float seconds = 0.17f;
    const float step = dt == 0.0f ? 1.0f : dt / seconds;
    progress = std::clamp(progress + (forward ? step : -step), 0.0f, 1.0f);
    return smoothstep(progress);
}

// What was typed in the palette's search field. With nothing typed, every
// tile is found.
class PaletteSearch {
public:
    PaletteSearch(std::string_view query, bool overworld)
        : overworld_(overworld)
    {
        constexpr std::string_view blank = " \t";
        const auto first = query.find_first_not_of(blank);
        if (first == std::string_view::npos) return;
        query_ = query;
        trimmed_ = query.substr(
            first, query.find_last_not_of(blank) - first + 1);
    }

    [[nodiscard]] bool active() const { return !trimmed_.empty(); }
    [[nodiscard]] bool finds(std::span<const std::string_view> fields) const
    {
        return !active() || matchesSearchTerms(fields, query_);
    }
    [[nodiscard]] bool finds(TileType tile, std::string_view group) const
    {
        return !active() ||
            makerTileGuide::matches(tile, group, query_, overworld_);
    }
    // The first variant that the search finds, if any.
    [[nodiscard]] std::optional<TileType> variant(
        TileType tile,
        std::string_view group) const
    {
        const auto variants = makerPaletteVariants::tileVariants(tile);
        const auto found = std::ranges::find_if(
            variants, [&](TileType type) { return finds(type, group); });
        return found == variants.end() ? std::nullopt : std::optional { *found };
    }
    // What the row of a tile's family shows: the brush if it is one of them,
    // or else the variant that was searched for. Nothing hides the row.
    [[nodiscard]] std::optional<TileType> shownTile(
        TileType family,
        TileType brush,
        std::string_view group) const;

private:
    [[nodiscard]] bool names(std::string_view label) const
    {
        const auto lower = [](unsigned char c) { return std::tolower(c); };
        return std::ranges::equal(label, trimmed_, {}, lower, lower);
    }

    std::string_view query_;
    std::string_view trimmed_;
    bool overworld_;
};

std::optional<TileType> PaletteSearch::shownTile(
    TileType family,
    TileType brush,
    std::string_view group) const
{
    const bool selected = makerPaletteVariants::sameTileFamily(family, brush);
    const TileType shown = selected ? brush : family;
    const auto named = [&](TileType tile) {
        return names(makerTileGuide::brushName(tile, overworld_));
    };
    if (!active() || named(shown)) return shown;
    const auto variants = makerPaletteVariants::tileVariants(family);
    if (const auto exact = std::ranges::find_if(variants, named);
        exact != variants.end()) {
        // A family such as Ground can share its name with its first variant.
        return selected && names(makerPaletteVariants::tileFamilyLabel(family))
            ? shown
            : *exact;
    }
    const auto found = variant(family, group);
    return found && selected ? shown : found;
}

// The rows of the palette from top to bottom, before scrolling.
class PaletteList {
public:
    PaletteList(
        FrameArena& arena,
        UiRect bounds,
        float scale,
        const MakerViewState& state,
        const PaletteSearch& search)
        : rows(arena, rowCapacity)
        , scale_(scale)
        , state_(state)
        , search_(search)
        , bounds_(bounds)
        , y_(bounds.position.y)
    {
    }

    // `openness` is 0 for a collapsed group and in between while it slides. A
    // group in which the search finds nothing is left out.
    void addSection(std::size_t section, float openness);
    [[nodiscard]] float height() const { return y_ - bounds_.position.y; }
    void scrollBy(float offset)
    {
        for (auto& block : blocks) block.bounds.position.y -= offset;
        for (auto& row : rows) row.bounds.position.y -= offset;
    }

    FrameArray<PaletteRow> rows;
    std::array<PaletteBlock, groups.size()> blocks {};

private:
    void addRow(UiControlId id, const PaletteItem& item);
    void addTile(TileType tile);
    void addDecorations();
    void addTools();

    [[nodiscard]] std::string_view label() const
    {
        return groups[section_].label;
    }

    float scale_;
    const MakerViewState& state_;
    const PaletteSearch& search_;
    UiRect bounds_;
    float y_;
    std::size_t section_ = 0;
    std::size_t heading_ = 0;
};

void PaletteList::addRow(UiControlId id, const PaletteItem& item)
{
    auto& block = blocks[section_];
    const float width = bounds_.size.x;
    if (rows.size() == heading_) {
        rows.push_back({ firstSectionId + section_,
                         { { bounds_.position.x, y_ },
                           { width, groupHeight * scale_ } },
                         section_ });
        y_ += groupHeight * scale_;
        block.bounds = { { bounds_.position.x, y_ }, { width, 0.0f } };
    }
    if (block.openness == 0.0f) return;
    rows.push_back(
        { id,
          { { bounds_.position.x, y_ }, { width, tileHeight * scale_ } },
          section_,
          item });
    y_ += tileHeight * scale_;
}

void PaletteList::addTile(TileType tile)
{
    if (state_.overworld && tile == TileType::End) return;
    if (makerPaletteVariants::tileFamily(tile) != tile) return;
    if (const auto shown = search_.shownTile(tile, state_.brush, label()))
        addRow(firstTileId + static_cast<UiControlId>(tile), { .tile = shown });
}

void PaletteList::addDecorations()
{
    for (std::size_t i = 0; i < TileDecorations::styles.size(); ++i) {
        const auto style = TileDecorations::styles[i];
        if (TileDecorations::isUnderwater(style) !=
            (section_ == underwaterSection))
            continue;
        const std::array<std::string_view, 4> fields {
            TileDecorations::styleLabel(style),
            label(),
            makerDecorationPalette::entryFor(style).aliases,
            groups[decorationsSection].label
        };
        if (search_.finds(fields))
            addRow(firstDecorationId + i, { .decoration = style });
    }
}

void PaletteList::addTools()
{
    for (std::size_t i = 0; i < paletteTools.size(); ++i) {
        const auto& tool = paletteTools[i];
        if (tool.section != section_) continue;
        const std::array<std::string_view, 3> fields { tool.label,
                                                       label(),
                                                       tool.aliases };
        if (search_.finds(fields)) addRow(firstToolId + i, { .tool = &tool });
    }
}

void PaletteList::addSection(std::size_t section, float openness)
{
    section_ = section;
    heading_ = rows.size();
    auto& block = blocks[section];
    block.openness = openness;

    const auto tiles = state_.overworld && section == charactersSection
        ? std::span<const TileType> { overworldCharacters }
        : groups[section].tiles;
    for (const auto tile : tiles) addTile(tile);
    if (!state_.overworld && section == objectsSection) {
        for (const auto tile : furnishings) addTile(tile);
    }
    if (section == overworldSection) {
        const auto entry = makerTileGuide::puzzleSelector();
        const std::array<std::string_view, 5> fields {
            makerTileGuide::puzzleSelectorName(),
            label(),
            entry.description,
            entry.placementHint,
            entry.aliases
        };
        if (search_.finds(fields)) addRow(selectorId, { .selector = true });
    }
    if (section == decorationsSection || section == underwaterSection)
        addDecorations();
    addTools();

    if (rows.size() == heading_) return;
    const float top = block.bounds.position.y;
    block.bounds.size.y = (y_ - top) * openness;
    if (openness < 1.0f) {
        // Slide the print under the heading a short way, even in long
        // groups. The paper height drives everything that follows it.
        const float slide = (1.0f - openness) * 12.0f * scale_;
        for (auto i = heading_ + 1; i < rows.size(); ++i)
            rows[i].bounds.position.y -= slide;
        y_ = top + block.bounds.size.y;
    }
    y_ += std::lerp(collapsedGroupGap, expandedGroupGap, openness) * scale_;
}

void drawPaletteGroupButton(
    UiContext& ui, const UiInteraction& interaction, const PaletteRow& row,
    bool focused, float openness, float scale)
{
    const auto bounds = row.bounds;
    const auto face = makerControls::choiceTile(
        ui, interaction, row.id, bounds, false, focused, scale, tileGroupPaper);
    const auto label = groups[row.section].label;
    const float arrowWidth = bounds.size.y;
    const float textSize = fitLabel(ui, label, 15.0f * scale,
        bounds.size.x - arrowWidth - 16.0f * scale, TextLayoutPurpose::Heading);
    const float mid = bounds.position.y + bounds.size.y * 0.5f;
    ui.heading({ bounds.position.x + 10.0f * scale, mid - ui.measureHeading(label, textSize).y * 0.5f },
        label, accentInk, textSize);

    // The arrow shares the full button's hit target and turns with the expanding list.
    const Vec2 center { bounds.position.x + bounds.size.x - arrowWidth * 0.5f, mid };
    ui.rect({ { center.x - arrowWidth * 0.5f, mid - 7.0f * scale },
              { scale, 14.0f * scale } }, uiTheme::paperShade);
    const float angle = openness * pi;
    const Vec2 direction { std::sin(angle), std::cos(angle) };
    const Vec2 across { direction.y, -direction.x };
    const Vec2 tip = center + direction * (2.5f * scale);
    for (float side : { -1.0f, 1.0f })
        ui.line(tip, center + (across * (side * 5.0f) - direction * 2.5f) * scale,
            accentInk, 1.75f * scale);
}

// The group owns the paper edge and shadow. Keep feedback inside each row
// so hovering or selecting a tile never adds a second border at the seam.
void drawPaletteRow(
    UiContext& ui, const UiInteraction& interaction, const PaletteRow& row,
    UiRect block, bool selected, bool focused, float scale)
{
    const auto bounds = row.bounds;
    const float line = std::max(1.0f, std::round(0.75f * scale));
    if (bounds.position.y > block.position.y)
        ui.rect({ bounds.position, { bounds.size.x, line } }, uiTheme::paperShade);
    const bool hovered = interaction.hovered == row.id;
    if (!selected && !focused && !hovered) return;

    const float bottom = std::min(bounds.position.y + bounds.size.y, block.position.y + block.size.y - line);
    const UiRect face { bounds.position + Vec2 { line, line },
                        { bounds.size.x - 2 * line, bottom - bounds.position.y - line } };
    const uiControls::ButtonState state {
        .selected = selected, .focused = focused, .hovered = hovered,
        .pressed = hovered && interaction.held == row.id, .choice = true,
    };
    if (state.pressed)
        ui.paperRect(face, state.fill(), UiPaper::Pressed, scale);
    else
        ui.rect(face, state.fill());
    state.drawMarker(ui, bounds, scale);
}

void drawItemThumbnail(
    UiContext& ui,
    UiRect bounds,
    const PaletteItem& item,
    float fallbackSize,
    const MakerViewInput& input)
{
    if (item.decoration)
        drawDecorationThumbnail(ui, bounds, *item.decoration);
    else if (item.selector)
        drawSelectorThumbnail(ui, bounds);
    else
        drawTileThumbnail(ui, bounds, *item.tile, fallbackSize, input);
}

// A family of tiles goes by its own name, unless `exact` asks for the name of
// the tile that would be painted.
std::string_view itemLabel(const PaletteItem& item, bool overworld, bool exact)
{
    if (item.decoration) return TileDecorations::styleLabel(*item.decoration);
    if (item.selector) return makerTileGuide::puzzleSelectorName();
    if (exact) return makerTileGuide::brushName(*item.tile, overworld);
    if (item.hasVariations())
        return makerPaletteVariants::tileFamilyLabel(*item.tile);
    return makerTileGuide::name(*item.tile, overworld);
}

struct GuideText {
    std::string_view description;
    std::string_view hint;
};

GuideText guideText(const PaletteItem& item, bool overworld)
{
    using Style = TileDecorations::Style;
    if (item.decoration == Style::Fence)
        return { tr(MakerText::WoodenFencesJoinTheirPostsAlong),
                 tr(MakerText::PaintAWallEdgeRotateTo) };
    if (item.decoration) {
        if (TileDecorations::isUnderwater(*item.decoration))
            return { tr(MakerText::UnderwaterPiecesFillATile),
                     tr(MakerText::PaintUnderwaterPiecesOnWater) };
        return { TileDecorations::isGroundFence(*item.decoration)
                     ? tr(MakerText::FencesRunAlongTileEdges)
                     : tr(MakerText::SurfaceDetailsDecorateTileEdgesWithout),
                 tr(MakerText::ChooseLayoutAndVariationThenPaint) };
    }
    const auto entry = item.selector
        ? makerTileGuide::puzzleSelector()
        : makerTileGuide::forTile(*item.tile, overworld);
    return { entry.description, entry.placementHint };
}

void drawTileGuideButton(
    UiContext& ui,
    const UiInteraction& interaction,
    UiRect bounds,
    bool open,
    bool focused,
    float scale)
{
    const auto face = makerControls::choiceTile(
        ui, interaction, tileGuideId, bounds, open, focused, scale);
    ui.centeredText(bounds, "?", face.ink, 18.0f * scale);
}

void drawTileGuide(
    UiContext& ui,
    UiRect panel,
    float scale,
    const PaletteItem& item,
    const MakerViewInput& input,
    bool overworld)
{
    ui.pushClip(panel);
    ui.divider({ panel.position, { panel.size.x, scale } });
    const Vec2 header = panel.position + Vec2 { 2.0f, 7.0f } * scale;
    if (item.tool) {
        drawFittedHeading(ui, header, item.tool->label, ink,
            18.0f * scale, panel.size.x - 4.0f * scale);
        drawWrappedText(ui,
            { panel.position + Vec2 { 2.0f, 32.0f } * scale,
              panel.size - Vec2 { 4.0f, 32.0f } * scale },
            item.tool->description, ink, 14.0f * scale);
        ui.popClip();
        return;
    }
    const float iconSize = 30.0f * scale;
    drawItemThumbnail(
        ui, { header, { iconSize, iconSize } }, item, 20.0f * scale, input);
    drawFittedHeading(
        ui,
        header + Vec2 { 38.0f, 3.0f } * scale,
        itemLabel(item, overworld, true),
        ink,
        18.0f * scale,
        panel.size.x - 42.0f * scale);

    const auto text = guideText(item, overworld);
    const Vec2 copy = panel.position + Vec2 { 2.0f, 41.0f } * scale;
    const float copyWidth = panel.size.x - 4.0f * scale;
    const float copyHeight = panel.size.y - 41.0f * scale;
    const float bodySize =
        std::clamp(panel.size.x / (15.0f * scale), 12.0f, 14.0f) * scale;
    const float descriptionHeight = drawWrappedText(
        ui, { copy, { copyWidth, copyHeight } }, text.description, ink, bodySize);
    const float hintOffset = descriptionHeight + 4.0f * scale;
    drawWrappedText(
        ui,
        { copy + Vec2 { 0.0f, hintOffset },
          { copyWidth, copyHeight - hintOffset } },
        text.hint,
        accentInk,
        bodySize);
    ui.popClip();
}

} // namespace

TileKind makerView::tileKind(TileType tile)
{
    if (tile == TileType::Rock) return TileKind::Objects;
    for (std::size_t kind = 0; kind < tileKindCount; ++kind) {
        if (std::ranges::find(groups[kind].tiles, tile) !=
            groups[kind].tiles.end())
            return static_cast<TileKind>(kind);
    }
    // What only an overworld has: the Lorekeeper and the wardrobes.
    return TileKind::Overworld;
}

std::string_view makerView::tileKindName(TileKind kind)
{
    return groups[static_cast<std::size_t>(kind)].label.view();
}

PaletteSplit MakerView::advancePaletteSplit(
    const MakerLayout& layout,
    const MakerAreaViewState& area,
    float dt)
{
    const bool selectionActions = area.hasSelection &&
        (!area.mode || area.mode == MakerAreaViewState::Mode::Rectangle);
    const float toolRows = selectionActions ? 2.0f : area.mode ? 1.0f : 0.0f;
    const float top = listTop + toolRows * (areaRowHeight + areaRowGap);
    return {
        .listTop = top,
        .reveal = advanceSlide(tileGuideProgress_, tileGuideOpen_, dt),
        .compact = layout.palette.size.y - (top + 5.0f) * layout.scale <
            (compactGuideHeight + groupHeight + tileHeight) * layout.scale,
    };
}

bool MakerView::focusTileSearch()
{
    if (!search_.visible()) return false;
    search_.focus();
    search_.edit().selectAll();
    return true;
}

void MakerView::drawPaletteHeader(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewInput& input,
    bool guideOnly)
{
    const float scale = layout.scale;
    const auto& palette = layout.palette;
    ui.pushClip(palette);
    const float titleWidth =
        tileGuideButton(layout).position.x - palette.position.x - 14.0f * scale;
    const float titleSize = fitLabel(
        ui,
        tr(MakerText::Tiles),
        23.0f * scale,
        titleWidth,
        TextLayoutPurpose::Heading);
    ui.heading(
        palette.position +
            Vec2 { 10.0f * scale, 23.0f * scale - titleSize * 0.56f },
        tr(MakerText::Tiles),
        ink,
        titleSize);
    const float width = std::max(0.0f, palette.size.x - 20.0f * scale);
    if (!guideOnly) {
        ui.divider(
            { palette.position + Vec2 { 10.0f, paletteHeaderHeight } * scale,
              { width, scale } });
        (void)search_.draw(
            ui,
            "maker.palette.search",
            { palette.position + Vec2 { 10.0f, searchTop } * scale,
              { width, searchHeight * scale } },
            {
                .enabled = input.interactive,
                .extendSelection = input.extendTextSelection,
                .placeholder = tr(MakerText::SearchPaletteCtrlF),
                .textSize = 16.0f * scale,
            });
    }
    if (guideOnly || !search_.visible()) search_.hide();
    ui.popClip();
}

namespace {

// Steps the focus through the whole palette before its clipped regions are
// submitted, so that a row out of sight can receive it.
UiControlId steppedPaletteFocus(
    FrameArena& arena,
    const Toolbar& toolbar,
    const PaletteList& list,
    const std::array<bool, groups.size()>& collapsed,
    float scale,
    UiControlId focus,
    bool forward)
{
    FrameArray<UiControlId> order(
        arena, toolbar.size() + 1 + 2 * list.rows.size());
    for (const auto& control : toolbar) {
        if (control.enabled && control.bounds.size.x > 0.0f)
            order.push_back(commandId(control.command));
    }
    order.push_back(tileGuideId);
    for (const auto& row : list.rows) {
        const auto& block = list.blocks[row.section];
        if (!row.heading() &&
            (collapsed[row.section] || !block.reveals(row.bounds)))
            continue;
        order.push_back(row.id);
        if (const auto button = row.variationButton(scale);
            button && block.reveals(*button))
            order.push_back(row.variationId());
    }
    return steppedFocus(order, focus, forward);
}

// How much of the panel's height the guide takes while it opens and closes. A
// low panel gives it everything under the header.
float guideExtent(float panelHeight, const PaletteSplit& split, float scale)
{
    if (split.compact) {
        return std::max(0.0f, panelHeight - (paletteHeaderHeight + 5.0f) * scale) * split.reveal;
    }
    const float available = panelHeight - (split.listTop + 5.0f) * scale;
    const float basicsHeight = (groupHeight + basics.size() * tileHeight) * scale;
    return split.reveal *
        std::clamp(available - basicsHeight, compactGuideHeight * scale, guideHeight * scale);
}

// What the pointer and the keyboard do to the rows of the palette.
struct PaletteControls {
    const UiInteraction& interaction;
    // The control whose focus shows, if any does.
    std::optional<UiControlId> keyboard;
    float scale;
};

// Whether an item is what the next stroke paints.
bool isBrush(const PaletteItem& item, const MakerViewState& state)
{
    if (item.tool || state.erasing) return false;
    if (item.decoration) return state.tileDecoration && state.tileDecoration->style == *item.decoration;
    if (item.selector) return state.placingSelector;
    return !state.placingSelector && !state.tileDecoration &&
        makerPaletteVariants::sameTileFamily(*item.tile, state.brush);
}

// What pressing an item that is not a tool chooses.
void chooseItem(MakerViewAction& result, const PaletteItem& item, std::string_view group,
    const PaletteSearch& search, const MakerViewState& state)
{
    if (item.decoration) {
        result.tileDecoration = decorationBrush(state, *item.decoration);
    } else if (item.selector) {
        result.command = MakerCommand::PaintSelector;
    } else {
        // The brush can be a variant that the search did not find.
        result.tile = search.finds(*item.tile, group)
            ? item.tile : search.variant(*item.tile, group).value_or(*item.tile);
    }
}

// The button at the end of a row that opens the other forms of its item. True
// when it was pressed.
bool drawVariationButton(UiContext& ui, const PaletteControls& controls, const PaletteRow& row, const UiRect& bounds)
{
    const float scale = controls.scale;
    const UiControlId id = row.variationId();
    // The swatch moves with the button while this is in scope.
    const auto face = makerControls::choiceTile(
        ui, controls.interaction, id, bounds, false, controls.keyboard == id, 0.55f * scale);
    ui.paperRect({ bounds.position + Vec2 { 4, 4 } * scale, bounds.size - Vec2 { 8, 8 } * scale },
        row.item.decoration
            ? makerDecorationPalette::entryFor(*row.item.decoration).color
            : makerPaletteVariants::tileSwatchColor(*row.item.tile).value_or(accentInk),
        UiPaper::Swatch, scale);
    return controls.interaction.activated == id;
}

// What the guide under the palette tells about: the brush, unless the pointer
// or the focus is on something else.
PaletteItem shownInGuide(const MakerViewState& state, const PaletteList& list,
    std::optional<UiControlId> pointed, bool searching)
{
    PaletteItem brush {
        .tile = state.erasing ? TileType::Air : state.brush,
        .selector = state.placingSelector && !state.erasing,
    };
    if (state.tileDecoration) brush.decoration = state.tileDecoration->style;
    if (state.hovered && !brush.decoration) {
        return state.boardTile ? PaletteItem { .tile = state.boardTile } : brush;
    }
    const PaletteRow* row = pointed ? findIn(list.rows, *pointed, &PaletteRow::id) : nullptr;
    return row && !row->heading() && (row->item.tool || !searching) ? row->item : brush;
}

} // namespace

MakerViewAction MakerView::drawPalette(
    UiContext& ui,
    const MakerLayout& layout,
    const MakerViewState& state,
    const MakerViewInput& input,
    Toolbar& toolbar,
    const PaletteSplit& split)
{
    const float scale = layout.scale;
    const auto& palette = layout.palette;
    const float dt = ui.animationDeltaSeconds();
    const float guideSize = guideExtent(palette.size.y, split, scale);
    // The moving divider is the lower edge of the list and its hit regions.
    const float guideTop = palette.size.y -
        std::lerp(11.0f, 5.0f, split.reveal) * scale - guideSize;
    std::optional<UiRect> uncovered;
    if (split.compact && guideSize > 0.0f) {
        uncovered = UiRect { palette.position, { palette.size.x, guideTop } };
        ui.pushClip(*uncovered);
    }
    drawPaletteHeader(ui, layout, input, split.guideOnly());
    if (uncovered) ui.popClip();

    const UiRect bounds {
        palette.position + Vec2 { 10.0f, split.listTop } * scale,
        { std::max(0.0f, palette.size.x - 28.0f * scale),
          std::max(0.0f, guideTop - split.listTop * scale) },
    };
    const auto& query = search_.text();
    const bool listChanged =
        renderedQuery_ != query || renderedOverworld_ != state.overworld;
    if (listChanged) {
        paletteScroll_ = {};
        renderedQuery_ = query;
        renderedOverworld_ = state.overworld;
        collapsedSearchSections_ = {};
    }
    const PaletteSearch search(query, state.overworld);
    static_assert(std::tuple_size_v<PaletteSections> == groups.size());
    auto& collapsed =
        search.active() ? collapsedSearchSections_ : collapsedPaletteSections_;
    PaletteList list(ui.frameArena(), bounds, scale, state, search);
    if (bounds.size.y > 0.0f) {
        for (std::size_t i = 0; i < groups.size(); ++i) {
            if (!state.overworld && i == overworldSection) continue;
            // Only a heading toggle should slide. A new search immediately
            // restores the requested list, including the saved state when
            // clearing the query.
            list.addSection(
                i,
                1.0f -
                    advanceSlide(
                        paletteCollapseProgress_[i],
                        collapsed[i],
                        listChanged ? 0.0f : dt));
        }
        // Keep the scroll offset in logical units across monitor scale
        // changes.
        paletteScroll_.setExtents(
            bounds.size.y / scale, list.height() / scale);
        if (input.interactive)
            paletteScroll_.scrollWheel(
                ui, palette, input.wheelY, input.wheelPosition);
    }

    const UiRect guideButton = tileGuideButton(layout);
    FrameArray<UiControlRegion> regions(
        ui.frameArena(), toolbar.size() + 1 + 2 * list.rows.size());
    for (auto& control : toolbar) {
        auto hit = control.bounds;
        if (uncovered && ui.contains(palette, hit.position)) {
            hit.size.y = std::clamp(
                uncovered->position.y + guideTop - hit.position.y,
                0.0f,
                hit.size.y);
            if (hit.size.y == 0.0f) control.bounds = {};
        }
        regions.push_back({ commandId(control.command), hit, control.enabled });
    }
    regions.push_back({ tileGuideId, guideButton });
    UiNavigation navigation =
        search_.focused() ? UiNavigation {} : input.navigation;
    const bool navigated =
        input.interactive && navigation.previous != navigation.next;
    if (input.interactive && movesFocus(ui, navigation)) {
        focus_ = steppedPaletteFocus(
            ui.frameArena(),
            toolbar,
            list,
            collapsed,
            scale,
            focus_,
            navigation.next);
        const auto row = std::ranges::find_if(
            list.rows, [&](const PaletteRow& candidate) {
                return focus_ == candidate.id ||
                    focus_ == candidate.variationId();
            });
        if (row != list.rows.end()) {
            const float top =
                (row->bounds.position.y - bounds.position.y) / scale;
            paletteScroll_.reveal(top, top + row->bounds.size.y / scale);
        }
        navigation.previous = navigation.next = false;
    }
    if (bounds.size.y > 0.0f && input.interactive) {
        paletteScroll_.drawScrollbar(
            ui,
            "maker.palette.scroll",
            { { bounds.position.x + bounds.size.x + 5.0f * scale,
                bounds.position.y },
              { 6.0f * scale, bounds.size.y } });
    }
    list.scrollBy(paletteScroll_.offset() * scale);
    ui.pushClip(bounds);
    for (const auto& row : list.rows) {
        if (!row.heading() && collapsed[row.section]) continue;
        const PaletteRowClip clip(ui, row, list.blocks[row.section]);
        regions.push_back({ row.id, ui.visibleRect(row.bounds) });
        if (const auto button = row.variationButton(scale))
            regions.push_back({ row.variationId(), ui.visibleRect(*button) });
    }
    ui.popClip();

    UiInteraction interaction;
    if (input.interactive) {
        interaction = ui.resolveControls(
            tr(MakerText::Maker), regions, focus_, navigation);
        focus_ = interaction.focused;
    }
    if (palettePointer_ != ui.mousePosition() || ui.mousePressPosition() ||
        search_.focused())
        paletteKeyboardFocus_ = false;
    if (navigated) paletteKeyboardFocus_ = true;
    palettePointer_ = ui.mousePosition();
    MakerViewAction result {
        .command = drawToolbar(
            ui,
            layout,
            state,
            toolbar,
            interaction,
            paletteKeyboardFocus_ && !search_.focused(),
            uncovered)
    };
    if (interaction.activated == tileGuideId) tileGuideOpen_ = !tileGuideOpen_;
    drawTileGuideButton(
        ui,
        interaction,
        guideButton,
        tileGuideOpen_,
        paletteKeyboardFocus_ && focus_ == tileGuideId,
        scale);

    ui.pushClip(bounds);
    if (bounds.size.y > 0.0f && list.rows.empty()) {
        ui.text(
            bounds.position + Vec2 { 2.0f, 6.0f } * scale,
            tr(MakerText::NoMatchingTilesOrDecorations),
            mutedInk,
            15.0f * scale);
    }
    for (const auto& block : list.blocks)
        ui.buttonSurface(block.bounds, uiTheme::field, divider, scale);

    const PaletteControls controls { interaction,
        paletteKeyboardFocus_ ? std::optional(focus_) : std::nullopt, scale };
    for (const auto& row : list.rows) {
        const auto& item = row.item;
        const auto& block = list.blocks[row.section];
        const PaletteRowClip clip(ui, row, block);
        if (ui.visibleRect(row.bounds).size.y <= 0.0f) continue;
        const bool activated = interaction.activated == row.id;
        const bool focused = input.interactive && controls.keyboard == row.id;
        if (row.heading()) {
            drawPaletteGroupButton(
                ui, interaction, row, focused, block.openness, scale);
            if (activated)
                collapsed[row.section] = !collapsed[row.section];
            continue;
        }
        const bool selected = isBrush(item, state);
        drawPaletteRow(
            ui, interaction, row, block.bounds, selected, focused, scale);
        const bool hovered = interaction.hovered == row.id;
        const UiContext::ButtonMotion motion(
            ui,
            row.bounds,
            hovered,
            hovered && interaction.held == row.id,
            scale * 0.55f);
        if (item.tool) {
            const auto label = uiControls::buttonLabelBounds(row.bounds, scale);
            ui.centeredText(
                label,
                item.tool->label,
                accentInk,
                fitLabel(ui, item.tool->label, 16.0f * scale, label.size.x));
            if (activated) result.command = item.tool->command;
            continue;
        }
        if (activated) chooseItem(result, item, groups[row.section].label, search, state);
        drawItemThumbnail(ui, { row.bounds.position + Vec2 { 7.0f, 2.0f } * scale,
            Vec2 { 28.0f, 28.0f } * scale }, item, 16.0f * scale, input);
        const auto label = itemLabel(
            item, state.overworld, selected && !item.hasVariations());
        ui.text(
            row.bounds.position + Vec2 { 37.0f, 6.0f } * scale,
            label,
            ink,
            fitLabel(
                ui,
                label,
                16.0f * scale,
                std::max(0.0f, row.bounds.size.x - 68.0f * scale)));
        const auto button = row.variationButton(scale);
        if (button && drawVariationButton(ui, controls, row, *button)) {
            variations_ = { .tile = item.tile,
                            .decoration = item.decoration,
                            .anchor = *button,
                            .focus = firstVariationId };
            search_.blur();
            ui.cancelPointerInteraction();
            if (item.decoration)
                result.tileDecoration = decorationBrush(state, *item.decoration);
            else
                result.tile = item.tile;
        }
    }
    ui.popClip();

    if (guideSize > 0.0f) {
        const auto pointed = input.interactive
            ? std::optional(paletteKeyboardFocus_ ? interaction.focused : interaction.hovered) : std::nullopt;
        drawTileGuide(
            ui,
            { { bounds.position.x, palette.position.y + guideTop },
              { palette.size.x - 20.0f * scale, guideSize } },
            scale,
            shownInGuide(state, list, pointed, search_.focused()),
            input,
            state.overworld);
    }
    return result;
}

} // namespace sokoban
