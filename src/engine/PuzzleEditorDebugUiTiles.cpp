#include "engine/InputBindings.hpp"
#include "engine/PuzzleEditorDebugUi.hpp"
#include "engine/PuzzleEditorDebugUiParts.hpp"

#include "engine/EditorTilePalette.hpp"
#include "engine/Profiler.hpp"
#include "engine/ui/MakerTileGuide.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace sokoban {

using namespace editorWindow;

namespace {

// Large enough to actually read a model in. Baked thumbnails come out around
// 330px square, so there is plenty of detail to enlarge into.
constexpr ImVec2 paintButtonSize { 93.6f, 83.2f };

enum class PaletteSection : uint8_t {
    None, Water, Terrain, Characters, Minecart, Hazards, Activators, Rocks, Powerups, Miscellaneous
};

// None for water, which each layer has a switch for, and for a tile that
// shares the button of its family's first.
constexpr PaletteSection paletteSectionOf(TileType tile)
{
    const auto* family = editorTilePalette::groupFor(tile);
    if (tile == TileType::Water || (family && family->tiles.front() != tile)) return PaletteSection::None;
    if (tile == TileType::LilyPad || tileTypeIsWaterStream(tile)) return PaletteSection::Water;
    if (editorTilePalette::isTerrain(tile)) return PaletteSection::Terrain;
    if (tileTypeIsPlayerStart(tile)) return PaletteSection::Characters;
    if (tileTypeIsPowerup(tile)) return PaletteSection::Powerups;
    if (tileTypeIsRail(tile) || tileTypeIsMinecart(tile) || tile == TileType::MinecartGate) {
        return PaletteSection::Minecart;
    }
    if (tileTypeIsTurret(tile) || tile == TileType::Enemy) return PaletteSection::Hazards;
    if (tileTypeIsSignalSource(tile) || tile == TileType::GemReceiver) return PaletteSection::Activators;
    if ((tileTypeIsStone(tile) && !tileTypeIsBeamEmitter(tile)) || tile == TileType::Ice || tile == TileType::Gem ||
        tile == TileType::Tree) {
        return PaletteSection::Rocks;
    }
    return PaletteSection::Miscellaneous;
}

struct PaletteTile {
    TileType tile = TileType::Air;
    PaletteSection section = PaletteSection::None;
};

// Every tile in the order of the palette, which keeps alike tiles together
// that the order of their persistent IDs does not.
constexpr auto paletteTiles = [] {
    std::array<PaletteTile, tileTypeCount> tiles {};
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const auto tile = static_cast<TileType>(i);
        tiles[i] = { tile, paletteSectionOf(tile) };
    }
    const auto placeOf = [&](TileType tile) { return std::ranges::find(tiles, tile, &PaletteTile::tile); };
    // The later rocks and crystals after the first rock.
    std::rotate(placeOf(TileType::Rock) + 1, placeOf(TileType::RoundRock), tiles.end());
    const auto enemyGate = placeOf(TileType::EnemyGate);
    std::rotate(placeOf(TileType::Gate) + 1, enemyGate, enemyGate + 1);
    // The two kinds of mirror, the plain one first.
    const auto magicMirror = placeOf(TileType::MagicMirrorNorthWest);
    const auto plainMirror = placeOf(TileType::PlainMirrorNorthWest);
    if (plainMirror < magicMirror) std::rotate(plainMirror, plainMirror + 4, magicMirror);
    else std::rotate(magicMirror, plainMirror, plainMirror + 4);
    return tiles;
}();

// What a family's button chooses between.
const char* variantNoun(TileType tile)
{
    return tileTypeIsCliffWall(tile) ? "style"
        : tileTypeIsGround(tile) ? "rock version"
        : tileTypeIsWall(tile) ? "stone version"
        : tileTypeIsWardrobe(tile) ? "character" : "behavior";
}

// A color for a tile with no picture yet, or none at all.
void drawSwatch(ImDrawList& drawList, TileType tile, ImVec2 buttonMin, ImVec2 buttonMax)
{
    const ImVec2 inset { paintButtonSize.x * 0.22f, paintButtonSize.y * 0.20f };
    const ImVec2 least { buttonMin.x + inset.x, buttonMin.y + inset.y };
    const ImVec2 most { buttonMax.x - inset.x, buttonMax.y - inset.y };
    const Vec4 color = tileColor(tile);
    drawList.AddRectFilled(least, most, ImGui::ColorConvertFloat4ToU32({ color.x, color.y, color.z, color.w }), 2.0f);
    drawList.AddRect(least, most, ImGui::ColorConvertFloat4ToU32({ 0.0f, 0.0f, 0.0f, 0.55f }), 2.0f);
    if (tile != TileType::Air) return;
    const ImU32 cross = ImGui::ColorConvertFloat4ToU32({ 0.62f, 0.68f, 0.76f, 0.9f });
    drawList.AddLine(least, most, cross, 1.5f);
    drawList.AddLine({ least.x, most.y }, { most.x, least.y }, cross, 1.5f);
}

// The button of a tile, or of a whole family that `tile` stands for. Laying
// the row out is the caller's job: at this size the palette no longer fits on
// one line and has to wrap.
bool paintButton(TileType tile, TileType selectedTile, const PuzzleEditorDebugUi::Callbacks& callbacks,
    const editorTilePalette::Group* family = nullptr)
{
    // Clipped palette rows need layout, but their pictures can stay unloaded
    // until they are scrolled into view.
    const auto thumbnail = static_cast<ImTextureID>(
        callbacks.tileThumbnail && ImGui::IsRectVisible(paintButtonSize) ? callbacks.tileThumbnail(tile) : 0);
    const SelectedButton look(family ? family->contains(selectedTile) : selectedTile == tile);
    ImGui::PushID(static_cast<int>(tile));
    const bool clicked = ImGui::Button("##paint_tile", paintButtonSize);
    const ImVec2 least = ImGui::GetItemRectMin();
    const ImVec2 most = ImGui::GetItemRectMax();
    ImDrawList& drawList = *ImGui::GetWindowDrawList();
    if (thumbnail != 0) {
        // A rendered preview of the real asset, drawn over the whole button
        // because a model needs the room, and with straight alpha so only the
        // silhouette shows. It is square and the button is not, so it is
        // centered rather than stretched to fill.
        const float half = (std::min(paintButtonSize.x, paintButtonSize.y) - 2.0f) * 0.5f;
        const ImVec2 center { (least.x + most.x) * 0.5f, (least.y + most.y) * 0.5f };
        drawList.AddImage(thumbnail, { center.x - half, center.y - half }, { center.x + half, center.y + half });
    } else {
        drawSwatch(drawList, tile, least, most);
    }
    const bool opensVariants = family && !family->rotationOnly;
    if (opensVariants) {
        drawList.AddText({ most.x - 20.0f, least.y + 2.0f }, ImGui::GetColorU32(ImGuiCol_Text), "...");
    }
    if (ImGui::IsItemHovered()) {
        const std::string_view name = tileTypeDisplayName(tile);
        const int length = static_cast<int>(name.size());
        if (opensVariants) {
            ImGui::SetTooltip("%.*s: choose %s\n%.*s", static_cast<int>(family->name.size()), family->name.data(),
                variantNoun(tile), length, name.data());
        } else {
            ImGui::SetTooltip("%.*s%s", length, name.data(), family ? "\nUse Rotate to change direction." : "");
        }
    }
    ImGui::PopID();
    return clicked;
}

void drawVariants(PuzzleEditor& editor, const PuzzleEditorDebugUi::Callbacks& callbacks,
    const editorTilePalette::Group& family)
{
    if (!ImGui::BeginPopup("Direction")) return;
    ImGui::Text("%.*s %s", static_cast<int>(family.name.size()), family.name.data(),
        variantNoun(family.tiles.front()));
    ImGui::Separator();
    if (ImGui::BeginTable("Variants", 2, ImGuiTableFlags_SizingFixedFit)) {
        for (const TileType variant : family.variants()) {
            ImGui::TableNextColumn();
            if (paintButton(variant, editor.selectedTile(), callbacks)) {
                editor.setSelectedTile(variant);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndTable();
    }
    if (ImGui::SmallButton("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// One section's buttons, wrapped to the panel's width. A family of tiles
// shares one button, which opens its variants.
void drawPaletteSection(PuzzleEditor& editor, const PuzzleEditorDebugUi::Callbacks& callbacks, PaletteSection section)
{
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const int perRow = std::max(1, static_cast<int>(
        (ImGui::GetContentRegionAvail().x + spacing) / (paintButtonSize.x + spacing)));
    // The overworld has one hero, who starts on the Player tile, and no exits.
    const bool overworld = editor.editingOverworld();
    const auto hidden = [overworld](TileType tile) {
        if (tile == TileType::Player) return !overworld;
        return overworld && (tileTypeIsPlayerStart(tile) || tile == TileType::End);
    };
    int column = 0;
    for (const auto& [tile, tileSection] : paletteTiles) {
        if (tileSection != section || hidden(tile)) continue;
        if (column++ % perRow != 0) ImGui::SameLine();
        const auto* family = editorTilePalette::groupFor(tile);
        // Keep the selected direction visible on its single family button.
        const TileType shown = family && family->contains(editor.selectedTile()) ? editor.selectedTile() : tile;
        ImGui::PushID(static_cast<int>(tile));
        const bool pressed = paintButton(shown, editor.selectedTile(), callbacks, family);
        if (!family || family->rotationOnly) {
            if (pressed) editor.setSelectedTile(shown);
        } else {
            if (pressed) ImGui::OpenPopup("Direction");
            drawVariants(editor, callbacks, *family);
        }
        ImGui::PopID();
    }
}

void drawPalette(PuzzleEditor& editor, const PuzzleEditorDebugUi::Callbacks& callbacks)
{
    SOKOBAN_PROFILE_SCOPE("Editor.Draw palette icons");
    const auto section = [&](const char* label, PaletteSection tiles) {
        if (!ImGui::CollapsingHeader(label, ImGuiTreeNodeFlags_DefaultOpen)) return false;
        drawPaletteSection(editor, callbacks, tiles);
        return true;
    };
    if (section("Water Tiles", PaletteSection::Water)) {
        paragraph("Place only on water. Streams follow the water surface; lily pads float above it. Rotate changes the stream direction.");
    }
    if (section("Terrain", PaletteSection::Terrain)) {
        if (ImGui::Button("Randomize Ground")) (void)editor.randomizeRocks();
        tooltip("Choose a random style and quarter-turn rotation for every ground tile on all layers of this board. Joined terrain uses only rotations that preserve its connections: isolated tiles allow four orientations, strips allow two, and asymmetric connections constrain rotation. Undo restores the previous choices.");
        ImGui::SameLine();
        if (ImGui::Button("Randomize Walls")) (void)editor.randomizeWalls();
        tooltip("Choose a random variant and quarter-turn rotation for every wall tile on all layers of this board, preserving its stone or cliff family. Joined terrain uses only rotations that preserve its connections: isolated tiles allow four orientations, strips allow two, and asymmetric connections constrain rotation. Undo restores the previous choices.");
    }
    section("Characters", PaletteSection::Characters);
    section("Minecart", PaletteSection::Minecart);
    section("Hazards", PaletteSection::Hazards);
    section("Activators", PaletteSection::Activators);
    section("Rocks", PaletteSection::Rocks);
    section("Powerups", PaletteSection::Powerups);
    section("Miscellaneous", PaletteSection::Miscellaneous);
}

void drawRecentTiles(PuzzleEditor& editor)
{
    const auto& recent = editor.recentTiles();
    if (recent.empty()) return;
    text("Recent");
    const auto labelOf = [&](std::size_t slot) {
        const std::string_view name = tileTypeDisplayName(recent[slot]);
        return Label("%zu %.*s##recent%zu", slot + 1, static_cast<int>(name.size()), name.data(), slot);
    };
    const ImGuiStyle& style = ImGui::GetStyle();
    const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    for (std::size_t slot = 0; slot < recent.size(); ++slot) {
        const Label label = labelOf(slot);
        if (slot > 0) {
            const float width = ImGui::CalcTextSize(label, nullptr, true).x + style.FramePadding.x * 2.0f;
            if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width < rightEdge) ImGui::SameLine();
        }
        const SelectedButton look(
            editor.selectedTile() == recent[slot] && editor.tool() == PuzzleEditor::Tool::Tiles);
        if (ImGui::SmallButton(label)) (void)editor.selectRecentTile(slot);
    }
}

template <TileType Only>
constexpr bool is(TileType tile)
{
    return tile == Only;
}

// What is worth knowing before painting a tile.
struct TileNote {
    bool (*applies)(TileType);
    const char* text;
};
constexpr TileNote tileNotes[] {
    { tileTypeHasSplatTop,
        "Terrain shapes join automatically. Rotate and Randomize preserve those joins: isolated tiles allow four orientations, strips allow two, and asymmetric connections constrain rotation. Paint their tops with Ground Paint." },
    { is<TileType::CrumblingFloor>,
        "Paint on the floor layer. The floor breaks when a hero, enemy, or object moves off it. "
        "A hero who pushes a rock off can fall through." },
    { is<TileType::GrateFloor>,
        "Paint on a floor layer. Units stand on it as on ground. Beams and mirror reflections pass through it, "
        "so a vertical mirror can reach the layer on its other side." },
    { tileTypeIsVerticalMirror,
        "One face looks to a side, which Rotate chooses, and the other up or down. Paint grates where a magic "
        "mirror should reflect through a floor." },
    { tileTypeIsFence,
        "Rotate to choose an edge to paint or erase. You can fence several sides of one tile. "
        "Each fence blocks movement in both directions. Beams and mirror reflections pass through." },
    { tileTypeIsRobot,
        "Robots patrol along their arrow axis and reverse when blocked or facing an unsafe drop. Rotate chooses their initial heading and axis. They push one unit, including a hero. Push a robot to reposition it, or stand on top to ride along." },
    { is<TileType::RoundRock>,
        "Round rocks push like ordinary rocks on land. Over water they skip to shore or sink when blocked, becoming stepping stones. They ride lily pads at a quarter of skipping speed. Passing beside a pad sends it away perpendicular to the rock's travel. Driven pads stop before shore or an obstacle, with riders staying aboard." },
    { is<TileType::Gem>,
        "Gems are pushable, non-organic objects. Push one onto each gem receiver to power every beam in the puzzle. Only gems fill receivers; ordinary rocks and crystals do not." },
    { is<TileType::GemReceiver>,
        "Every gem receiver must contain a gem for beams to turn on. Paint a receiver beneath a gem, or a gem on a receiver, in either order. Receivers need no signal links; beams stay off in a puzzle with no receivers." },
    { tileTypeIsPowerup,
        "Paint beneath a hero or object in either order. A hero keeps each "
        "powerup they walk over for the rest of the puzzle. Activate uses them all at once." },
    { is<TileType::PowerupRotator>,
        "Stand in a beam and press Activate. Every emitter lighting you "
        "turns to face your direction. Anything stacked on it turns with it." },
    { is<TileType::PowerupPrism>,
        "Press Activate while facing an adjacent beam emitter to change its "
        "color: red, green, yellow, orange, and red again. Blue and pink stay." },
    { is<TileType::PowerupForcePush>,
        "Press Activate while facing an adjacent movable object to launch "
        "it to the first cell where it can land, even over walls." },
    { is<TileType::LilyPad>,
        "Lily pads can be placed only on water. Click a water surface to float a pad above it. Place riders on the layer above the pad, or board from shore. Water streams carry the pad and its riders together when their path is clear." },
    { tileTypeIsWaterStream,
        "Water streams can be placed only on water. Click an existing water surface to paint a current; Rotate chooses its exit direction. Feed a stream from either side to make a smooth corner automatically. Streams carry floating lily pads like conveyors; unprotected units still sink in water." },
};

void drawSelectedTile(const PuzzleEditor& editor)
{
    const TileType tile = editor.selectedTile();
    if (tileTypeIsGround(tile)) {
        ImGui::Text("Selected: Ground Rock %02u", groundRockVariantFor(tile) + 1U);
    } else {
        const std::string_view name = tileTypeDisplayName(tile);
        ImGui::Text("Selected: %.*s", static_cast<int>(name.size()), name.data());
    }
    const auto* family = editorTilePalette::groupFor(tile);
    if (!family || !family->rotationOnly) ImGui::Text("Rotation: %u degrees", editor.selectedTileQuarterTurns() * 90U);
    for (const auto& [applies, about] : tileNotes) {
        if (applies(tile)) paragraph(about);
    }
    if (tileTypeIsPiston(tile)) {
        const auto guide = makerTileGuide::forTile(tile);
        paragraph(guide.description);
        paragraph(guide.placementHint);
    }
    paragraph(
        "Plates (Pressure, Gem Receivers, Buttons, Levers, End, Rotators, Lock Plates, Elevators, Rail Stops) stack with units and mirrors; "
        "a Minecart can only stack on a Rail Stop. A Minecart Gate stacks on "
        "any rail and lifts for passing carts and their character riders; "
        "loose blocks cannot pass, even aboard a cart. Paint "
        "one onto the other in either order. Erasing lifts the unit or mirror "
        "off and leaves the plate.");
}

} // namespace

void PuzzleEditorDebugUi::drawTilePalette(
    PuzzleEditor& editor, const InputBindings& bindings, const Callbacks& callbacks)
{
    SOKOBAN_PROFILE_SCOPE("Editor.Draw tile palette");
    if (ImGui::Button("Rotate")) editor.rotateSelectedTile();
    tooltip("Turn the brush clockwise by 90 degrees. Joined terrain keeps its connection shape: isolated tiles allow four orientations, strips allow two, and asymmetric connections constrain rotation.");
    ImGui::SameLine();
    const auto keys = keysFor(bindings, InputAction::EditorRotateTile);
    ImGui::Text("%.*s: clockwise 90 degrees", static_cast<int>(keys.size()), keys.data());
    drawRecentTiles(editor);
    drawPalette(editor, callbacks);

    // These pictures are screenshots of the real render, so they go stale when
    // models, materials or lighting change.
    if (ImGui::Button("Re-bake Tile Pictures") && callbacks.bakeTileThumbnails) (void)callbacks.bakeTileThumbnails();
    tooltip(
        "Renders every tile through the normal game path and saves the "
        "results to assets/custom/thumbnails. Takes a moment and the "
        "window will flicker through each tile.");

    drawSelectedTile(editor);
    if (tileTypeHasSplatTop(editor.selectedTile())) {
        ImGui::PushID("TileRock");
        GroundRock rock = editor.selectedGroundRock();
        if (rockControls(rock, "The rock painted tiles take. Pick a placed tile to copy its rock.")) {
            editor.setSelectedGroundRock(rock);
        }
        ImGui::PopID();
    }
    drawLinks(editor, bindings);
    drawDevices(editor);
}

} // namespace sokoban
