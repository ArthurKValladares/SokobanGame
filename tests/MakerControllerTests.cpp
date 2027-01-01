#include "TestHarness.hpp"
#include "MakerTestFixture.hpp"

#include "engine/AssetManifest.hpp"
#include "engine/BeamConfig.hpp"
#include "engine/ElevatorVisuals.hpp"
#include "engine/Input.hpp"
#include "engine/InputRouter.hpp"
#include "engine/PuzzleCatalog.hpp"
#include "engine/MakerController.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/SolutionCoverage.hpp"
#include "engine/SolutionStore.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/BackgroundIslandBake.hpp"
#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/Ui.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace sokoban;
namespace fs = std::filesystem;

std::vector<UiRect> connectInspectorButtons(const Fixture& fixture)
{
    const auto palette = MakerView::layout(fixture.host.pixelSize, fixture.userScale).palette;
    const float width = (palette.size.x - 26.0f * fixture.userScale) * 0.5f;
    std::vector<UiRect> buttons;
    for (const auto& draw : fixture.ui.drawData().commands) {
        if (draw.kind != UiDrawKind::FontGlyph || !draw.clip) continue;
        const auto bounds = *draw.clip;
        if (std::abs(bounds.size.x - width) > 0.01f ||
            std::abs(bounds.size.y - 29.0f * fixture.userScale) > 0.01f ||
            bounds.position.x < palette.position.x || bounds.position.y < palette.position.y)
            continue;
        if (std::ranges::find(buttons, bounds) == buttons.end()) buttons.push_back(bounds);
    }
    std::ranges::sort(buttons, [](const UiRect& left, const UiRect& right) {
        return left.position.y != right.position.y ? left.position.y < right.position.y
                                                   : left.position.x < right.position.x;
    });
    return buttons;
}

void testOpeningCreatesAnEditableSession(const FontAtlas& font)
{
    TEST("openingCreatesAnEditableSession");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    CHECK(maker.isOpen() && maker.editing() && maker.hasSession());
    CHECK(
        !maker.playing() && !maker.dialogOpen() && !maker.boardCursorFocused());
    CHECK(!maker.session().overworld());
    CHECK(fixture.ui.drawData().sceneViewport.has_value());
    CHECK(!fixture.ui.drawData().commands.empty());
}

void testWorkspaceScale(const FontAtlas& font)
{
    TEST("makerUiScaleKeepsPickingAndTextInputInFramebufferPixels");
    Fixture fixture(font);
    fixture.host.pixelDensity = 2.0f;
    fixture.host.pixelSize = viewportSize * fixture.host.pixelDensity;
    const Vec2 pixels = fixture.host.pixelSize;
    for (float userScale : { 0.75f, 1.25f, 1.75f }) {
        fixture.userScale = userScale;
        fixture.frame({});
        const auto layout = MakerView::layout(pixels, 2.0f * userScale);
        CHECK(fixture.scene() == MakerView::sceneViewport(layout.board, pixels));
    }

    const float scale = fixture.host.pixelDensity * fixture.userScale;
    const auto layout = MakerView::layout(pixels, scale);
    const UiRect search {
        layout.palette.position + Vec2 { 10, 48 } * scale,
        { layout.palette.size.x - 20.0f * scale, 32.0f * scale },
    };
    CHECK(fixture.maker.handleTextPress(search.position + search.size * 0.5f, false));
    fixture.frame({});
    CHECK(fixture.maker.textFocused());
    const auto caret = fixture.maker.textCaret();
    CHECK(caret.size.y > 0.0f && fixture.ui.contains(search, caret.position + caret.size * 0.5f));
    fixture.maker.blurTextFields();

    auto& session = fixture.maker.session();
    session.selectTile(TileType::Wall);
    // Pick below the scaled viewport controls.
    constexpr GridPosition cell { 6, 6 };
    const GridPosition3 target { cell.x, cell.y, static_cast<int>(session.editor().activeLayer()) };
    CHECK(tileAt(session, target) == TileType::Air);
    fixture.click(cell);
    CHECK(tileAt(session, target) == TileType::Wall);

    InputRouter::Frame save;
    save.makerEditor.savePressed = true;
    fixture.frame(save);
    fixture.frame({});
    CHECK(fixture.maker.dialogOpen());
    const auto dialog = UiDialogLayout::centered(pixels, scale, { 510, 230 }, 260);
    const auto nameCaret = fixture.maker.textCaret();
    CHECK(nameCaret.size.y > 0 && fixture.ui.contains(dialog.content, nameCaret.position));
    const auto panels = fixture.ui.drawData().commands | std::views::reverse;
    const auto draftPaper = std::ranges::find(panels, UiDrawKind::PanelPaper, &UiDrawCommand::kind);
    CHECK(draftPaper != panels.end() && draftPaper->panelPattern == UiPanelPattern::Plain);
    const auto cancel = dialog.footerButton(96.0f, 120.0f);
    fixture.clickUi(cancel.position + cancel.size * 0.5f);
    CHECK(!fixture.maker.dialogOpen());

    InputRouter::Frame play;
    play.toggleMakerPlaytestPressed = true;
    fixture.frame(play);
    fixture.frame({});
    CHECK(fixture.maker.playing());
    const auto playtest = MakerView::playtestLayout(pixels, scale);
    CHECK(fixture.scene() == MakerView::sceneViewport(playtest.board, pixels));
    fixture.clickUi({ pixels.x - 70.0f * scale, 31.0f * scale });
    CHECK(fixture.maker.editing());
}

void testMakerRestoresTheGameOverlayStyle(const FontAtlas& font)
{
    TEST("makerRestoresTheGameOverlayStyle");
    Fixture fixture(font);
    auto& ui = fixture.ui;
    ui.beginFrame(fixture.host.pixelSize, UiPointerInput {});
    fixture.maker.drawWorkspace(fixture.host.pixelSize, {}, {}, fixture.userScale, 1.0f);
    // An ordinary game popup may draw over the workspace in the same frame.
    const UiRect overlay { { 300, 100 }, { 100, 80 } };
    ui.panel(overlay, UiPanelPattern::Diamonds);
    const auto& paper = ui.drawData().commands.back();
    CHECK(paper.kind == UiDrawKind::PanelPaper && paper.panelPattern == UiPanelPattern::Diamonds);
    ui.latticeSurface({ { 310, 130 }, { 80, 30 } }, { 1, 1, 1, 1 }, { 0, 0, 0, 1 });
    const auto& field = ui.drawData().commands.back();
    CHECK(field.kind == UiDrawKind::LatticeSurface && field.lattice.shape == UiSurfaceShape::Etched);
    ui.endFrame();
}

void testMakerOptions(const FontAtlas& font)
{
    TEST("makerOptionsPreviewLiveWithAStationarySlider");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    maker.session().selectTile(TileType::Wall);
    const auto revision = maker.session().editRevision();
    const auto& saves = fixture.host.savedMakerScales;
    const auto sceneAt = [](float scale) {
        return MakerView::sceneViewport(MakerView::layout(viewportSize, scale).board, viewportSize);
    };
    fixture.clickUi({ viewportSize.x - 150, 31 });
    CHECK(maker.dialogOpen() && !maker.textFieldsAvailable());
    const auto track = [&]() -> UiRect {
        const auto commands = fixture.ui.drawData().commands | std::views::reverse;
        const auto rail = std::ranges::find_if(commands, [](const UiDrawCommand& command) {
            return command.kind == UiDrawKind::Solid && command.paper == UiPaper::Inset &&
                command.rect.size.y == 7 && command.rect.size.x > 240;
        });
        return rail == commands.end() ? UiRect {} : rail->rect;
    };
    const auto rail = track();
    CHECK(rail.size.x > 0);
    if (rail.size.x <= 0) return;
    const auto point = [&](float f) {
        return rail.position + Vec2 { f * rail.size.x, rail.size.y * 0.5f };
    };
    const auto start = point(0.25f);
    fixture.frame({}, { .position = start, .down = true, .pressedAt = start });
    fixture.frame({}, { .position = point(0.5f), .down = true });
    CHECK(fixture.scene() == sceneAt(1.25f) && track() == rail);
    fixture.frame({}, { .position = point(0.75f), .down = true });
    CHECK(fixture.scene() == sceneAt(1.50f) && track() == rail);
    CHECK(saves.empty());
    // Releasing outside the track still commits the final clamped value once.
    const auto end = point(1.1f);
    fixture.frame({}, { .position = end, .releasedAt = end });
    fixture.frame({});
    CHECK(fixture.scene() == sceneAt(1.75f) && track() == rail);
    CHECK(saves == std::vector<int> { 175 });
    fixture.click({ 6, 6 });
    CHECK(maker.session().editRevision() == revision);
    CHECK(maker.dialogOpen());

    InputRouter::Frame left;
    left.navigationKeys.left.pressed = true;
    fixture.frame(left);
    CHECK(fixture.scene() == sceneAt(1.70f));
    CHECK(saves.size() == 2 && saves.back() == 170);
    fixture.clickUi(point(0.25f) + Vec2 { 0, 60 }); // Reset
    CHECK(saves.size() == 3 && saves.back() == 100);
    CHECK(fixture.scene() == sceneAt(1.0f) && maker.dialogOpen());
    fixture.clickUi(point(0.75f));
    fixture.clickUi(point(0.85f) + Vec2 { 0, 60 }); // Back
    CHECK(!maker.dialogOpen() && fixture.scene() == sceneAt(1.5f));
    CHECK(saves.size() == 4 && saves.back() == 150);
    fixture.clickUi({ viewportSize.x - 150 * 1.5f, 31 * 1.5f });
    CHECK(maker.dialogOpen() && track() == rail);
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(!maker.dialogOpen() && saves.size() == 4);
    CHECK(maker.session().editRevision() == revision);
}

void testCompactWorkspaceScale(const FontAtlas& font)
{
    TEST("makerUiScaleKeepsTheCompactPaletteAndBoardReachable");
    Fixture fixture(font);
    fixture.userScale = 1.75f;
    struct Display { Vec2 pixels; float fittedScale; };
    for (const auto& [pixels, scale] : { Display { { 480, 600 }, 1.0f },
                                        Display { { 720, 360 }, 0.9f } }) {
        fixture.host.pixelSize = pixels;
        fixture.frame({});
        const auto layout = MakerView::layout(pixels, scale);
        CHECK(fixture.scene() == MakerView::sceneViewport(layout.board, pixels));
        CHECK(fixture.scene().size.x > 0 && fixture.scene().size.y > 0);
        const auto switchMode = layout.palette.position +
            Vec2 { layout.palette.size.x - 40.0f * scale, 22.0f * scale };
        const bool wasOverworld = fixture.maker.session().overworld();
        fixture.clickUi(switchMode);
        CHECK(fixture.maker.session().overworld() != wasOverworld);
    }
}

void testFullOverworldFraming(const FontAtlas& font)
{
    TEST("fullOverworldFramesEveryScreenAndCanFocusOnOne");
    Fixture fixture(font);
    const auto palette = MakerView::layout(viewportSize).palette;
    fixture.clickUi(palette.position + Vec2 { palette.size.x - 40, 22 });
    auto& world = fixture.maker.session();
    CHECK(world.newOverworldDraft(3, 3));
    CHECK(world.showFullOverworld());

    // Extend the map from the west end, then view it from the east end.
    world.selectTile(TileType::Wall);
    for (int i = 0; i < 10; ++i) {
        CHECK(world.beginStroke({ 3 * i, 1 }));
        CHECK(world.endStroke());
    }
    CHECK(world.overworldLayout().screens.size() == 10);
    CHECK(!world.previewCell(GridPosition { 33, 1 }));
    CHECK(world.pickTile({ 27, 1, 1 }));
    fixture.clickUi({ 215, viewportSize.y - 17 });
    // Eleven vertical edges and twenty horizontal edges, each drawn twice.
    CHECK(std::ranges::count_if(fixture.ui.drawData().commands, [&](const auto& command) {
        return command.kind == UiDrawKind::Line && command.clip == fixture.scene();
    }) == 62);
    CHECK(world.selectOverworldScreen(world.overworldLayout().screens.back().id));
    const auto revision = world.editRevision();
    FrameArena arena("Maker full overworld", renderFrameArenaBytes());
    const auto checkFrame = [&](bool full) {
        arena.reset();
        const auto frame = fixture.maker.buildEditFrame({}, arena, {});
        CHECK(frame.cameraExtent.has_value());
        if (frame.cameraExtent) {
            CHECK(frame.cameraExtent->originX == (full ? -28 : -1));
            CHECK(frame.cameraExtent->width == (full ? 32U : 5U));
            CHECK(frame.cameraExtent->originY == -1 && frame.cameraExtent->height == 5);
        }
        for (int i = 0; i < 10; ++i) {
            const bool drawn = std::ranges::any_of(frame.tiles, [i](const auto& tile) {
                return !tile.pickOnly && tile.cell.x == -3 * i && tile.cell.y == 1;
            });
            CHECK(drawn == (full || i == 0));
        }
    };
    checkFrame(true);
    const Vec2 toggle { viewportSize.x - 75, 70 };
    fixture.clickUi(toggle);
    CHECK(!world.showFullOverworld());
    CHECK(!world.pickTile({ -27, 1, 1 }));
    CHECK(!world.beginStroke({ 3, 1 }));
    checkFrame(false);
    fixture.clickUi(toggle);
    CHECK(world.showFullOverworld());
    checkFrame(true);
    CHECK(world.editRevision() == revision);
}

void testScreenBoundariesAreAnOverworldViewSetting(const FontAtlas& font)
{
    TEST("screenBoundariesAreAnOverworldViewSetting");
    Fixture fixture(font);
    const auto layout = MakerView::layout(viewportSize);
    const Vec2 switchMode = layout.palette.position + Vec2 { layout.palette.size.x - 40, 22 };
    const Vec2 boundaries { 215, viewportSize.y - 17 };
    const auto visible = [&] {
        return std::ranges::any_of(fixture.ui.drawData().commands, [&](const auto& command) {
            return command.kind == UiDrawKind::Line && command.clip == fixture.scene();
        });
    };

    fixture.clickUi(switchMode);
    CHECK(fixture.maker.session().overworld());
    CHECK(!visible());
    fixture.clickUi(boundaries);
    CHECK(visible());
    CHECK(!fixture.maker.session().hasUnsavedChanges());
    CHECK(!fixture.maker.session().canUndo());
    fixture.clickUi(switchMode);
    CHECK(!fixture.maker.session().overworld());
    CHECK(!visible());
    fixture.clickUi(switchMode);
    fixture.frame({});
    CHECK(visible());
    fixture.clickUi(boundaries);
    CHECK(!visible());
}

void testDebugViewTogglesEditorOverlays(const FontAtlas& font)
{
    TEST("debugViewTogglesEditorOverlays");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& puzzle = maker.session();
    CHECK(puzzle.newDraft(6, 4));
    constexpr GridPosition3 turret {1, 2, 1};
    puzzle.selectTile(TileType::TurretEast);
    fixture.click({turret.x, turret.y});
    const auto definition = puzzle.editor().documentDefinition();
    const auto revision = puzzle.editRevision();

    FrameArena arena("Maker debug view", renderFrameArenaBytes());
    const auto build = [&] {
        arena.reset();
        return maker.buildEditFrame({}, arena, {});
    };
    const auto palette = MakerView::layout(viewportSize).palette;
    const auto layers = palette.position + Vec2 {70, palette.size.y - 19};
    const auto toggle = palette.position + Vec2 {100, 159};
    using OccludedPieces = RenderFrameData::OccludedPieces;
    CHECK(build().occludedPieces == OccludedPieces::Outlined);
    fixture.clickUi(layers);
    fixture.clickUi(toggle);
    {
        const auto frame = build();
        CHECK(frame.occludedPieces == OccludedPieces::Highlighted);
        CHECK(std::ranges::any_of(frame.debugItemLabels, [&](const auto& label) { return label.cell == turret; }));
        CHECK(std::ranges::any_of(frame.debugItemLinks, [](const auto& link) {
            return link.style == RenderFrameData::DebugItemLink::Style::Sightline;
        }));
    }
    const auto switchMode = palette.position + Vec2 {palette.size.x - 40, 22};
    fixture.clickUi(switchMode);
    CHECK(maker.session().overworld() && build().occludedPieces == OccludedPieces::Highlighted);
    CHECK(!maker.session().hasUnsavedChanges() && !maker.session().canUndo());
    fixture.clickUi(switchMode);
    fixture.clickUi(layers);
    fixture.clickUi(toggle);
    {
        const auto frame = build();
        CHECK(frame.occludedPieces == OccludedPieces::Outlined && frame.debugItemLabels.empty() && frame.debugItemLinks.empty());
    }
    CHECK(puzzle.editRevision() == revision && puzzle.editor().documentDefinition() == definition);
    CHECK(puzzle.undo() && tileAt(puzzle, turret) == TileType::Air && !puzzle.canUndo());
}

void testPointerPaintsThePickedCell(const FontAtlas& font)
{
    TEST("pointerPaintsThePickedCell");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    maker.session().selectTile(TileType::Wall);
    const GridPosition3 target {
        6, 5, static_cast<int>(maker.session().editor().activeLayer())
    };
    CHECK(tileAt(maker.session(), target) == TileType::Air);
    CHECK(!maker.session().hasUnsavedChanges());

    fixture.click({ target.x, target.y });
    CHECK(tileAt(maker.session(), target) == TileType::Wall);
    CHECK(maker.session().hasUnsavedChanges());
    CHECK(!maker.session().strokeActive());

    // No scene on screen means nothing can be picked, so a click is inert.
    fixture.host.sceneReady = false;
    fixture.click({ 7, 5 });
    CHECK(tileAt(maker.session(), { 7, 5, target.z }) == TileType::Air);
}

void testGroundPaintThroughMaker(const FontAtlas& font)
{
    TEST("groundPaintThroughMaker");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    session.selectTile(TileType::Wall);
    const auto originalTiles = session.editor().documentLayers();
    const auto panel = MakerView::layout(viewportSize).palette;
    const auto control = [&](float y) {
        fixture.clickUi(panel.position + Vec2 { 86.0f, y });
    };
    CHECK(maker.focusSearch());
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText("splat mask");
    fixture.frame({});
    control(132); // Ground Paint in the Terrain palette
    const auto& editor = session.editor();
    CHECK(editor.groundSplats().empty());
    control(89); // Start on the inherited mask without adding a map.
    fixture.click({ 4, 4 });
    CHECK(editor.groundSplats().size() == 1);
    if (editor.groundSplats().empty()) return;
    CHECK(static_cast<bool>(editor.groundSplats()[0].paintedMask));
    if (!editor.groundSplats()[0].paintedMask) return;
    // The untouched corner retains the host's original green weight.
    CHECK(editor.groundSplats()[0].paintedMask.image().rgba.at(1) == std::byte {97});
    control(54); // Add a second assignable map.
    CHECK(editor.groundSplats().size() == 2);
    if (editor.groundSplats().size() != 2) return;
    control(124); // The new map is ready to assign.
    CHECK(editor.groundAssignmentPainting());
    fixture.click({ 4, 4 });
    const auto assigned = editor.documentDefinition();
    CHECK(assigned.layers == originalTiles);
    CHECK(assigned.groundPaint.size() == 1);
    if (assigned.groundPaint.size() != 1) return;
    CHECK((assigned.groundPaint.front().cell == GridPosition3 {4, 4, 0}));
    CHECK(assigned.groundPaint.front().splat == assigned.groundSplats[1].name);

    control(229); // Paint Blend Mask switches away from tile assignment.
    CHECK(!editor.groundAssignmentPainting());
    InputRouter::Frame blue;
    blue.makerEditor.recentTileSlot = 2;
    fixture.frame(blue);
    fixture.click({ 4, 4 });
    const auto painted = editor.documentDefinition();
    CHECK(painted.layers == originalTiles && painted.groundPaint == assigned.groundPaint);
    CHECK(painted.groundSplats[0] == assigned.groundSplats[0]);
    CHECK(painted.groundSplats[1].paintedMask != assigned.groundSplats[1].paintedMask);
    if (!painted.groundSplats[1].paintedMask) return;
    const auto& image = painted.groundSplats[1].paintedMask.image();
    const std::size_t center = 4 * SplatCanvas::texelsPerTile + SplatCanvas::texelsPerTile / 2;
    CHECK(image.rgba.at(4 * (center * image.width + center) + 2) != std::byte {});
    control(229); // Stop painting. Board clicks in the panel leave terrain alone.
    fixture.click({ 5, 4 });
    CHECK(editor.documentDefinition() == painted);
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(!editor.groundAssignmentPainting() && !editor.showGroundAssignmentColors());

    InputRouter::Frame save;
    save.makerEditor.savePressed = true;
    fixture.frame(save);
    CHECK(maker.activeTextEdit());
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText("Painted clearing");
    SDL_Event submit {};
    submit.type = SDL_EVENT_KEY_DOWN;
    submit.key.key = SDLK_RETURN;
    CHECK(maker.handleTextResult(submit, SdlTextInputResult::Submit).value_or(false));
    fixture.frame({});
    CHECK(MakerDraftStore(fixture.directory.root / "maker-drafts").load("Painted clearing") == painted);
}

void testGroundBrushKeysAndTools(const FontAtlas& font)
{
    TEST("groundBrushKeysAndTools");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    CHECK(session.addGroundSplat());
    const auto panel = MakerView::layout(viewportSize).palette;
    CHECK(maker.focusSearch());
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText("splat mask");
    fixture.frame({});
    fixture.clickUi(panel.position + Vec2 { 86.0f, 132.0f });
    fixture.clickUi(textPosition(fixture, font, "Paint Blend Mask"));

    const auto weight = [&](Vec2 position, uint32_t layer) {
        const auto canvas = SplatCanvas::fromImage(session.editor().groundSplats()[0].paintedMask.image());
        return canvas ? canvas->weightAt(static_cast<uint32_t>(position.x * SplatCanvas::texelsPerTile),
            static_cast<uint32_t>(position.y * SplatCanvas::texelsPerTile), layer) : uint8_t { 0 };
    };
    const auto press = [&](const auto& change) {
        InputRouter::Frame input;
        change(input.makerEditor);
        fixture.frame(input);
        fixture.frame({});
    };
    using Keys = InputRouter::EditorInput;
    const auto clickWith = [&](GridPosition cell, const auto& change) {
        InputRouter::Frame input;
        change(input.makerEditor);
        fixture.click(cell, input);
    };
    const auto shows = [&](std::string_view text) { return uiTextSearch::find(fixture.ui, font, text).has_value(); };

    CHECK(shows("Radius (tiles)  1.00"));
    press([](Keys& keys) { keys.brushSizeStep = -1; });
    CHECK(shows("Radius (tiles)  0.87"));
    press([](Keys& keys) { keys.brushSizeStep = 1; });
    const auto terrain = session.editor().documentLayers();

    // A slot key takes a texture, and a line goes on from the last stroke.
    press([](Keys& keys) { keys.recentTileSlot = 2; });
    fixture.click({ 1, 1 });
    CHECK(weight({ 1.5f, 1.5f }, 2) == 255 && weight({ 4.5f, 1.5f }, 2) == 0);
    clickWith({ 6, 1 }, [](Keys& keys) { keys.lineConstraint = true; });
    CHECK(weight({ 4.0f, 1.5f }, 2) == 255 && weight({ 6.5f, 1.5f }, 2) == 255);
    CHECK(session.undo() && weight({ 4.0f, 1.5f }, 2) == 0);
    CHECK(session.redo());

    // Held, the delete key paints the first texture back.
    clickWith({ 4, 1 }, [](Keys& keys) { keys.deleting = true; });
    CHECK(weight({ 4.5f, 1.5f }, 0) == 255);

    // Swap, then pick the painted texture up again from the ground.
    press([](Keys& keys) { keys.swapBrushTexturePressed = true; });
    fixture.click({ 1, 4 });
    CHECK(weight({ 1.5f, 4.5f }, 1) == 255);
    const auto before = session.editRevision();
    clickWith({ 1, 1 }, [](Keys& keys) { keys.pickModifier = true; });
    CHECK(session.editRevision() == before);
    fixture.click({ 4, 4 });
    CHECK(weight({ 4.5f, 4.5f }, 2) == 255);

    // The next tool key goes through the paint tools: smooth, then fill.
    press([](Keys& keys) { keys.cycleToolPressed = true; });
    CHECK(shows("Hardness") && !shows("GroundAutumnGrass"));
    press([](Keys& keys) { keys.cycleToolPressed = true; });
    press([](Keys& keys) { keys.recentTileSlot = 3; });
    fixture.click({ 1, 1 });
    CHECK(weight({ 1.5f, 1.5f }, 3) == 255 && weight({ 4.5f, 4.5f }, 2) == 255);
    fixture.clickUi(textPosition(fixture, font, "Brush options"));
    CHECK(shows("Grain"));
    CHECK(session.editor().documentLayers() == terrain);
}

void testRightClickProperties(const FontAtlas& font)
{
    TEST("right-click edits a specific tile without painting or changing the brush");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    CHECK(session.newDraft(8, 8));
    CHECK(session.editor().activeLayer() == 1);
    session.selectTile(TileType::BeamEmitterGreenEast);
    fixture.click({ 1, 1 });
    session.selectTile(TileType::Wall);
    fixture.click({ 2, 1 });
    session.selectTile(TileType::PressurePlate);
    fixture.click({ 3, 1 });
    session.selectTile(TileType::Rock);
    fixture.click({ 3, 1 });
    session.selectTile(TileType::Gate);
    fixture.click({ 4, 1 });
    const auto& editor = session.editor();
    const auto panel = MakerView::layout(viewportSize).palette.position;
    const auto original = editor.documentDefinition();
    session.setTool(MakerSession::Tool::Erase);
    fixture.rightClick({ 1, 1 });
    CHECK(!maker.dialogOpen() && session.tileProperties() &&
        session.tileProperties()->tile == TileType::BeamEmitterGreenEast);
    CHECK(editor.documentDefinition() == original);
    fixture.clickUi(panel + Vec2 { 165, 160 });
    CHECK(tileAt(session, { 1, 1, 1 }) == TileType::BeamEmitterBlueEast);
    InputRouter::Frame rotate;
    rotate.makerEditor.rotateTilePressed = true;
    fixture.frame(rotate);
    CHECK(tileAt(session, { 1, 1, 1 }) == TileType::BeamEmitterBlueSouth);
    CHECK(session.undo() && tileAt(session, { 1, 1, 1 }) == TileType::BeamEmitterBlueEast);
    CHECK(editor.selectedTile() == TileType::Gate);
    CHECK(session.undo() && editor.documentDefinition() == original);
    fixture.rightClick({ 2, 1 });
    const auto wall = session.tileProperties();
    CHECK(wall && wall->tile == TileType::Wall && wall->variants.size() > 1);
    if (!wall || wall->variants.size() < 2) return;
    fixture.clickUi(panel + Vec2 { 100, 125 });
    CHECK(tileAt(session, { 2, 1, 1 }) == wall->variants[1]);
    CHECK(session.undo() && editor.documentDefinition() == original);

    fixture.rightClick({ 3, 1 });
    CHECK(session.tileProperties() && session.tileProperties()->tile == TileType::Rock);
    fixture.clickUi(panel + Vec2 { 165, 101 });
    CHECK(session.tileProperties() && session.tileProperties()->tile == TileType::PressurePlate);
    fixture.clickUi(panel + Vec2 { 100, 160 });
    CHECK(session.tool() == MakerSession::Tool::Connect);
    CHECK(session.selectedLinkEndpoint() && session.selectedLinkEndpoint()->kind ==
        PuzzleEditor::LinkEndpointKind::Source);
    fixture.click({ 4, 1 });
    const GridPosition3 plate { 3, 1, 1 };
    const GridPosition3 gate { 4, 1, 1 };
    CHECK(editor.devicesDrivenBy(plate) == std::vector<GridPosition3> { gate });
    const auto linked = editor.documentDefinition();
    fixture.rightClick({ 4, 1 });
    CHECK(session.tileProperties() && session.tileProperties()->tile == TileType::Gate);
    CHECK(editor.documentDefinition() == linked);
    // The signal link is drawn on the board without switching back to Connect.
    const Vec2 midpoint = (FakeHost::cellCenter(fixture.scene(), { 3, 1 }) +
        FakeHost::cellCenter(fixture.scene(), { 4, 1 })) * 0.5f;
    CHECK(std::ranges::any_of(fixture.ui.drawData().commands, [&](const auto& draw) {
        return draw.kind == UiDrawKind::Solid && draw.rect.size == Vec2 { 4, 4 } &&
            length(draw.rect.position + Vec2 { 2, 2 } - midpoint) < 5.0f;
    }));
}

void testPlaceElevatorStopsOnTheBoard(const FontAtlas& font)
{
    TEST("choose the other stop of a covered elevator in Properties as one edit");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto& editor = session.editor();
    CHECK(session.newDraft(8, 10));
    for (int layer = 2; layer < 5; ++layer) CHECK(session.addLayer(true));
    CHECK(session.selectLayer(1));
    constexpr GridPosition platform{3, 8};
    constexpr GridPosition other{4, 8};
    session.selectTile(TileType::Elevator);
    fixture.click(platform);
    fixture.click(other);
    session.selectTile(TileType::Rock);
    fixture.click(platform);
    const auto original = editor.documentDefinition();
    CHECK(original.elevators.size() == 2);
    if (original.elevators.size() != 2) return;
    CHECK(editor.documentPlateAt({3, 8, 1}) == TileType::Elevator);
    CHECK(tileAt(session, {3, 8, 1}) == TileType::Rock);
    const auto revision = session.editRevision();
    fixture.host.pixelsPerElevation = 26.0f;
    const auto shaft = [&](int layer) {
        return *fixture.host.projectToScene(
            {platform.x + 0.5f, platform.y + 0.5f, static_cast<float>(layer) + config::elevatorPlatformHeight},
            fixture.scene());
    };
    const auto panel = MakerView::layout(viewportSize).palette;
    fixture.rightClick(platform);
    CHECK(session.tileProperties() && session.tileProperties()->tile == TileType::Elevator);
    CHECK(session.editRevision() == revision);
    const auto setOther = panel.position + Vec2{100, 194};
    fixture.clickUi(setOther);
    CHECK(maker.dialogOpen() && !maker.activeTextEdit());
    if (!maker.dialogOpen() || maker.activeTextEdit()) return;
    fixture.clickUi(shaft(3));
    fixture.clickUi(shaft(4)); // Replace the pending choice.
    fixture.clickUi(shaft(1)); // The starting layer is fixed.
    fixture.click(other); // An ordinary board click must not switch the active elevator.
    CHECK(editor.documentDefinition() == original && session.editRevision() == revision);
    const auto toolbar = MakerView::layout(viewportSize).toolbar;
    const auto apply = toolbar.position + Vec2{toolbar.size.x - 48.0f, toolbar.size.y * 0.5f};
    fixture.clickUi(apply);
    CHECK(!maker.dialogOpen());
    auto expected = original;
    for (auto& elevator : expected.elevators) {
        if (elevator.cell == GridPosition3{platform.x, platform.y, 1})
            elevator.levels = {1, 4};
    }
    CHECK(editor.documentDefinition() == expected);
    fixture.clickUi(setOther);
    CHECK(maker.dialogOpen() && !maker.activeTextEdit());
    if (!maker.dialogOpen() || maker.activeTextEdit()) return;
    const auto beforeCancel = session.editRevision();
    fixture.clickUi(shaft(3));
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(!maker.dialogOpen() && session.editRevision() == beforeCancel);
    CHECK(editor.documentDefinition() == expected);
    fixture.clickUi(setOther);
    CHECK(maker.dialogOpen());
    fixture.clickUi(apply);
    CHECK(!maker.dialogOpen() && session.editRevision() == beforeCancel);
    CHECK(session.undo() && editor.documentDefinition() == original);
    CHECK(session.redo() && editor.documentDefinition() == expected);

    fixture.rightClick(other);
    fixture.clickUi(panel.position + Vec2 { panel.size.x - 32.0f, 125 });
    CHECK(!maker.dialogOpen());
    CHECK(session.tileProperties() &&
        session.tileProperties()->elevatorStops == (std::vector<int> { 1, 3 }));
    CHECK(session.undo() && editor.documentDefinition() == expected);
    CHECK(maker.handleBack());
    session.setTool(MakerSession::Tool::Connect);
    fixture.frame({});
    fixture.click(other);
    CHECK(!session.selectedLinkEndpoint());
}

void testMeshAndLightThroughMaker(const FontAtlas& font)
{
    TEST("meshAndLightThroughMaker");
    Fixture fixture(font);
    fixture.manifest = AssetManifest::loadFromFile(fs::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto& editor = session.editor();
    const auto originalTiles = editor.documentLayers();
    const auto panel = MakerView::layout(viewportSize).palette;
    const auto control = [&](float y) { fixture.clickUi(panel.position + Vec2 {100, y}); };
    const auto submit = [&] {
        SDL_Event enter {};
        enter.type = SDL_EVENT_KEY_DOWN;
        enter.key.key = SDLK_RETURN;
        CHECK(maker.handleTextResult(enter, SdlTextInputResult::Submit).value_or(false));
        fixture.frame({});
    };
    CHECK(maker.focusSearch());
    maker.activeTextEdit()->setText("mesh gizmo");
    fixture.frame({});
    control(132); // Mesh Decorations in search results
    control(54);  // Browse Meshes
    CHECK(maker.dialogOpen() && maker.focusSearch());
    if (!maker.activeTextEdit()) return;
    const std::string model = "Decoration_cactus_small_A";
    maker.activeTextEdit()->setText(model);
    fixture.frame({});
    submit();
    CHECK(!maker.dialogOpen() && session.placingMeshDecoration());
    if (!session.placingMeshDecoration()) return;
    const auto center = FakeHost::cellCenter(fixture.scene(), {4, 4});
    fixture.frame({}, { .position = center });
    FrameArena arena("Maker mesh light frame", 32U * 1024U * 1024U);
    const auto modelId = fixture.manifest.findModelIdByName(model);
    {
        const auto preview = maker.buildEditFrame({}, arena, {});
        CHECK(std::ranges::any_of(preview.tiles, [&](const auto& tile) {
            return tile.isEditorPreview && tile.model == modelId;
        }));
    }
    fixture.click({4, 4});
    CHECK(editor.decorations().size() == 1 && editor.decorations().front().model == model);
    if (editor.decorations().size() != 1) return;
    InputRouter::Frame moveMesh;
    moveMesh.makerEditor.translateGizmoPressed = true;
    fixture.frame(moveMesh);
    CHECK(!session.placingMeshDecoration());
    // Pick the mesh away from the gizmo, then drag its projected X handle one tile.
    session.clearDecorationSelection();
    fixture.host.pickedDecoration = 0;
    fixture.click({4, 4});
    fixture.host.pickedDecoration.reset();
    CHECK(editor.selectedDecorationIndex() == 0);
    const auto initial = editor.decorations().front().position;
    const auto start = center + Vec2 {45, 0};
    const auto end = start + Vec2 {FakeHost::cellSize, 0};
    InputRouter::Frame down;
    down.makerEditor.primaryPressed = true;
    down.makerEditor.primaryDown = true;
    fixture.frame(down, { .position = start, .down = true, .pressedAt = start });
    down.makerEditor.primaryPressed = false;
    fixture.frame(down, { .position = end, .down = true });
    fixture.frame({}, { .position = end, .releasedAt = end });
    CHECK(std::abs(editor.decorations().front().position.x - initial.x - 1.0f) < 0.001f);
    CHECK(session.undo() && editor.decorations().front().position == initial);
    CHECK(session.redo());
    CHECK(session.selectDecoration(0));
    fixture.frame({});

    // At this width the three gizmo mode buttons wrap to two rows.
    control(416); // Attach Point Light
    CHECK(editor.decorations().front().pointLight.has_value());
    if (!editor.decorations().front().pointLight) return;
    control(486); // Intensity
    CHECK(maker.dialogOpen() && maker.activeTextEdit());
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText("150");
    submit();
    CHECK(maker.dialogOpen() && editor.decorations().front().pointLight->intensity == 2);
    maker.activeTextEdit()->setText("6.25");
    submit();
    CHECK(!maker.dialogOpen() && editor.decorations().front().pointLight->intensity == 6.25f);
    const auto lit = maker.buildEditFrame({}, arena, {});
    CHECK(lit.lighting.pointLightCount >= 1 && lit.lighting.pointLights[0].intensity == 6.25f);
    CHECK(editor.documentLayers() == originalTiles);
    CHECK(maker.handleBack());
    CHECK(editor.tool() == PuzzleEditor::Tool::Tiles);
}

void testEditPlacedFenceThroughMaker(const FontAtlas& font)
{
    TEST("editPlacedFenceThroughMaker");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto& editor = session.editor();
    CHECK(session.newDraft(6, 4));
    session.selectTile(TileType::Wall);
    CHECK(session.beginStroke({2, 1}));
    CHECK(session.continueStroke(GridPosition {3, 1}));
    CHECK(session.endStroke());
    session.selectTileDecoration({.style = TileDecorations::Style::Fence});
    CHECK(session.beginStroke({2, 1}));
    CHECK(session.continueStroke(GridPosition {3, 1}));
    CHECK(session.endStroke());
    auto expected = editor.decorations();
    const auto slats = std::ranges::find_if(expected, [](const auto& piece) {
        return TileDecorations::isFenceSlats(piece.model);
    });
    CHECK(expected.size() == 5 && slats != expected.end());
    if (slats == expected.end()) return;
    const auto index = static_cast<std::size_t>(slats - expected.begin());
    const auto origin = *fixture.host.projectToScene(slats->position, fixture.scene());

    fixture.frame({});
    fixture.host.pickedDecoration = index;
    InputRouter::Frame inspect;
    inspect.makerEditor.secondaryPressed = true;
    fixture.frame(inspect, {.position = origin});
    fixture.host.pickedDecoration.reset();
    fixture.frame({});
    CHECK(editor.selectedDecorationIndex() == index);
    CHECK(!session.placingTileDecoration());
    CHECK(editor.decorations() == expected);

    const auto start = origin + Vec2 {45, 0};
    const auto end = start + Vec2 {FakeHost::cellSize, 0};
    InputRouter::Frame down;
    down.makerEditor.primaryPressed = true;
    down.makerEditor.primaryDown = true;
    fixture.frame(down, {.position = start, .down = true, .pressedAt = start});
    down.makerEditor.primaryPressed = false;
    fixture.frame(down, {.position = end, .down = true});
    fixture.frame({}, {.position = end, .releasedAt = end});
    const auto beforeMove = expected;
    expected[index].position.x += 1.0f;
    CHECK(editor.decorations() == expected);
    CHECK(session.undo() && editor.decorations() == beforeMove);
    CHECK(session.redo() && editor.decorations() == expected);

    session.clearDecorationSelection();
    fixture.host.pickedDecoration = index;
    fixture.click({3, 1});
    fixture.host.pickedDecoration.reset();
    CHECK(editor.selectedDecorationIndex() == index);
    const auto panel = MakerView::layout(viewportSize).palette;
    fixture.clickUi(panel.position + Vec2 {60, 288}); // Duplicate
    CHECK(editor.decorations().size() == expected.size() + 1);
    if (editor.decorations().size() != expected.size() + 1) return;
    CHECK(editor.selectedDecorationIndex() == expected.size());
    fixture.clickUi(panel.position + Vec2 {100, 346}); // Attach Point Light
    CHECK(editor.decorations().back().model == expected[index].model);
    CHECK(editor.decorations().back().pointLight.has_value());

    // Use the mode shortcuts and axis steppers on the lit copy.
    auto copy = editor.decorations().back();
    InputRouter::Frame rotate;
    rotate.makerEditor.rotateGizmoPressed = true;
    fixture.frame(rotate);
    fixture.clickUi(panel.position + Vec2 {panel.size.x - 32, 148}); // X rotation +
    copy.rotationDegrees.x += 5.0f;
    CHECK(editor.decorations().back() == copy);
    InputRouter::Frame scale;
    scale.makerEditor.scaleGizmoPressed = true;
    fixture.frame(scale);
    fixture.clickUi(panel.position + Vec2 {panel.size.x - 32, 183}); // X scale +
    copy.scale.x += 0.05f;
    CHECK(editor.decorations().back() == copy);
    CHECK(std::equal(expected.begin(), expected.end(), editor.decorations().begin()));
}

void testBulkVariationsThroughPalette(const FontAtlas& font)
{
    TEST("bulkVariationsThroughPalette");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    CHECK(session.newDraft(8, 6));
    session.selectTile(TileType::CliffWall);
    const auto choose = [&](std::string_view name) {
        CHECK(maker.focusSearch());
        auto* search = maker.activeTextEdit();
        CHECK(search);
        if (!search) return;
        search->setText(std::string(name));
        fixture.frame({});
        const auto panel = MakerView::layout(viewportSize).palette;
        fixture.clickUi(panel.position + Vec2 {60, 132});
    };

    const auto revision = session.editRevision();
    choose("Randomize Walls");
    CHECK(session.status() == "No walls to randomize.");
    choose("Randomize Fences");
    CHECK(session.status() == "No fences to randomize.");
    CHECK(session.editRevision() == revision && !session.canUndo());

    const auto original = session.editor().documentDefinition();
    choose("Randomize Ground");
    const auto randomized = session.editor().documentDefinition();
    CHECK(session.editor().selectedTile() == TileType::CliffWall);
    CHECK(session.editor().activeLayer() == 1);
    if (randomized == original) {
        CHECK(session.status() == "Ground rock choices are unchanged." && !session.canUndo());
    } else {
        CHECK(session.status().starts_with("Randomized 48 ground rocks"));
        CHECK(session.undo() && session.editor().documentDefinition() == original);
        CHECK(!session.canUndo());
        CHECK(session.redo() && session.editor().documentDefinition() == randomized);
    }
}

namespace levelPanel {
constexpr Vec2 tab { 173.0f, 654.0f };
// The level type's heading and its row of two choices come first.
constexpr Vec2 floating { 75.0f, 184.0f };
constexpr Vec2 grounded { 187.0f, 184.0f };
// Then a floating level's islands: a heading and one row to step along.
constexpr Vec2 previousIslands { 24.0f, 242.5f };
constexpr Vec2 shownIslands { 130.0f, 242.5f };
constexpr Vec2 nextIslands { 246.0f, 242.5f };
constexpr float lightingTop = 117.0f;
constexpr Vec2 daylight { 75.0f, 210.0f + lightingTop };
constexpr Vec2 goldenHour { 187.0f, 210.0f + lightingTop };
constexpr Vec2 defaultLighting { 100.0f, 397.0f + lightingTop };
constexpr Vec2 editMood { 100.0f, 432.0f + lightingTop };
constexpr Vec2 firstSavedMood { 100.0f, 490.0f + lightingTop };
constexpr Vec2 moreAzimuth { 246.0f, 303.0f + lightingTop };
constexpr Vec2 moreTilt { 246.0f, 362.0f + lightingTop };
} // namespace levelPanel

void testLevelAndTilePropertiesStaySeparate(const FontAtlas& font)
{
    TEST("right-click switches from Level to a tile and Level clears tile inspection");
    Fixture fixture(font);
    auto& session = fixture.maker.session();
    const auto& editor = session.editor();
    CHECK(session.newDraft(8, 8));
    session.selectTile(TileType::Wall);
    fixture.click({ 2, 1 });
    fixture.clickUi(levelPanel::tab);
    fixture.clickUi(levelPanel::goldenHour);
    CHECK(editor.lighting() && editor.lighting()->mood == LightingMood::GoldenHour);

    fixture.rightClick({ 2, 1 });
    const auto wall = session.tileProperties();
    CHECK(wall && wall->tile == TileType::Wall && wall->variants.size() > 1);
    if (!wall || wall->variants.size() < 2) return;
    const auto panel = MakerView::layout(viewportSize).palette.position;
    fixture.clickUi(panel + Vec2 { 100, 125 });
    CHECK(tileAt(session, { 2, 1, 1 }) == wall->variants[1]);

    // Daylight used to appear directly below the wall's model and rotation.
    const auto revision = session.editRevision();
    fixture.clickUi(panel + Vec2 { 63, 301 });
    CHECK(session.editRevision() == revision);
    CHECK(editor.lighting() && editor.lighting()->mood == LightingMood::GoldenHour);
    CHECK(session.tileProperties() && session.tileProperties()->tile == wall->variants[1]);

    fixture.clickUi(levelPanel::tab);
    CHECK(!session.tileProperties());
    fixture.clickUi(levelPanel::daylight);
    CHECK(editor.lighting() && editor.lighting()->mood == LightingMood::Daylight);
    CHECK(tileAt(session, { 2, 1, 1 }) == wall->variants[1]);
}

void testBoardLightingFromLevel(const FontAtlas& font)
{
    TEST("boardLightingFromLevel");
    Fixture fixture(font);
    fixture.settings.lighting.sunAzimuthDegrees = 24.0f;
    fixture.settings.lighting.sunTiltDegrees = 89.5f;
    auto& session = fixture.maker.session();
    const auto& editor = session.editor();
    fixture.clickUi(levelPanel::tab);
    fixture.clickUi(levelPanel::daylight);
    CHECK(
        editor.lighting() ==
        (BoardLighting { 24.0f, 89.5f, LightingMood::Daylight }));
    CHECK(session.undo());
    CHECK(!editor.lighting());
    fixture.clickUi(levelPanel::goldenHour);
    BoardLighting expected { 24.0f, 89.5f, LightingMood::GoldenHour };
    CHECK(editor.lighting() == expected);
    CHECK(session.hasUnsavedChanges());
    InputRouter::Frame nextMood;
    nextMood.maker = { .next = true, .activate = true };
    fixture.frame(nextMood);
    expected.mood = LightingMood::Overcast;
    CHECK(editor.lighting() == expected);
    fixture.clickUi(levelPanel::moreAzimuth);
    expected.sunAzimuthDegrees += 1.0f;
    CHECK(editor.lighting() == expected);
    fixture.clickUi(levelPanel::moreTilt);
    expected.sunTiltDegrees = config::maximumSunTiltDegrees;
    CHECK(editor.lighting() == expected);
    const auto revision = session.editRevision();
    fixture.clickUi(levelPanel::moreTilt);
    CHECK(session.editRevision() == revision);
    fixture.clickUi(levelPanel::defaultLighting); // Use default lighting
    CHECK(!editor.lighting());
    CHECK(session.undo());
    CHECK(editor.lighting() == expected);
}

// Holds a slider from one point to another, checking what the board and the
// preview hold on the way, and lets it go.
void testLevelSlidersRecordOneEdit(const FontAtlas& font)
{
    TEST("a held level slider previews, and is one undo step once let go");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto& editor = session.editor();
    FrameArena arena("level slider preview", 64U * 1024U * 1024U);
    const auto preview = [&] {
        arena.reset();
        return maker.buildEditFrame({}, arena, {});
    };
    const auto hold = [&](Vec2 from, Vec2 to) {
        fixture.frame({}, { .position = from, .down = true, .pressedAt = from });
        fixture.frame({}, { .position = (from + to) * 0.5f, .down = true });
        fixture.frame({}, { .position = to, .down = true });
    };
    const auto release = [&](Vec2 at) {
        fixture.frame({}, { .position = at, .releasedAt = at });
        fixture.frame({}, { .position = at });
    };

    fixture.clickUi(levelPanel::tab);
    const Vec2 azimuth { 100.0f, levelPanel::moreAzimuth.y };
    const Vec2 further { 160.0f, levelPanel::moreAzimuth.y };
    const auto unlit = preview().lighting.sun.direction;
    const auto revision = session.editRevision();
    hold(azimuth, further);
    CHECK(!editor.lighting() && session.editRevision() == revision);
    CHECK(!(preview().lighting.sun.direction == unlit));
    release(further);
    CHECK(editor.lighting().has_value());
    if (!editor.lighting()) return;
    const float angle = editor.lighting()->sunAzimuthDegrees;
    CHECK(angle > 0.0f && angle < 180.0f && angle == std::round(angle));
    CHECK(editor.lighting()->sunTiltDegrees == fixture.settings.lighting.sunTiltDegrees);
    CHECK(session.undo());
    CHECK(!editor.lighting() && !session.canUndo());

    // A slider let go while another panel is opening still counts.
    hold(azimuth, further);
    maker.prepareForQuitConfirmation();
    CHECK(editor.lighting() && editor.lighting()->sunAzimuthDegrees == angle);
    release(further);
    CHECK(editor.lighting() && editor.lighting()->sunAzimuthDegrees == angle);
    CHECK(session.undo() && !session.canUndo());

    // On a dry board the weather is the last of the panel.
    const auto palette = MakerView::layout(viewportSize).palette;
    const auto scrollToEnd = [&] {
        for (int i = 0; i < 40; ++i) {
            InputRouter::Frame wheel;
            wheel.pointer.wheel.y = -1.0f;
            fixture.frame(wheel, {}, palette.position + Vec2 { 60.0f, 200.0f });
        }
    };
    const float lastRow = palette.position.y + palette.size.y - 57.0f;
    scrollToEnd();
    CHECK(!editor.weather());
    fixture.clickUi({ 120.0f, lastRow });
    CHECK(editor.weather() == BoardWeather::standard(weatherKinds.front().kind));
    fixture.frame({});
    scrollToEnd();
    const auto authored = editor.weather();
    CHECK(preview().lighting.weather.board == authored);
    hold({ 100.0f, lastRow }, { 200.0f, lastRow }); // Keep the board clear
    CHECK(editor.weather() == authored && preview().lighting.weather.board != authored);
    release({ 200.0f, lastRow });
    CHECK(editor.weather() && editor.weather() != authored);
    CHECK(preview().lighting.weather.board == editor.weather());
    CHECK(session.undo() && editor.weather() == authored);
    CHECK(session.undo() && !editor.weather() && !session.canUndo());
    fixture.frame({});

    // The water controls come with the water, below everything else.
    CHECK(session.setWaterLayer(true));
    fixture.frame({});
    scrollToEnd();
    const float bottom = palette.position.y + palette.size.y;
    const auto defaultWater = preview().waterRendering.surfaceColor;
    const Vec2 blue { 120.0f, bottom - 91.0f };
    CHECK(!editor.waterLook());
    hold(blue, { 200.0f, blue.y });
    CHECK(!editor.waterLook());
    CHECK(!(preview().waterRendering.surfaceColor == defaultWater));
    release({ 200.0f, blue.y });
    CHECK(editor.waterLook().has_value());
    if (!editor.waterLook()) return;
    CHECK(editor.waterLook()->color.z > defaultWater.z);
    CHECK(std::abs(editor.waterLook()->color.x - defaultWater.x) < 0.0001f);
    CHECK(preview().waterRendering.surfaceColor == editor.waterLook()->surfaceColor());
    fixture.clickUi({ 120.0f, bottom - 57.0f }); // Use default water
    CHECK(!editor.waterLook());
    CHECK(session.undo() && editor.waterLook());
    CHECK(session.undo() && !editor.waterLook());
}

void testLevelTypeFromLevel(const FontAtlas& font)
{
    TEST("levelTypeFromLevel");
    Fixture fixture(font);
    auto& session = fixture.maker.session();
    const auto& editor = session.editor();
    CHECK(editor.levelType() == LevelType::Floating);
    fixture.clickUi(levelPanel::tab);
    const auto revision = session.editRevision();
    fixture.clickUi(levelPanel::floating); // Already floating: nothing to undo.
    CHECK(session.editRevision() == revision && !session.hasUnsavedChanges());
    fixture.clickUi(levelPanel::grounded);
    CHECK(editor.levelType() == LevelType::Grounded);
    CHECK(session.hasUnsavedChanges());
    // A grounded level has no sky to draw: the Maker shows the flat fill
    // the player is meant to cover.
    FrameArena groundedArena(
        "Maker grounded level frame", renderFrameArenaBytes());
    const RenderFrameData groundedFrame =
        fixture.maker.buildEditFrame({}, groundedArena, {});
    CHECK(groundedFrame.flatBackground && !groundedFrame.skyCloudsEnabled);
    CHECK(groundedFrame.backgroundColor == config::groundedBackgroundColor);
    CHECK(!groundedFrame.lighting.backgroundIslands.enabled);
    CHECK(groundedFrame.backgroundIslandCount == 0);
    // The note under the choices moves the lighting controls down; the
    // choices themselves stay where they were.
    fixture.clickUi(levelPanel::floating);
    CHECK(editor.levelType() == LevelType::Floating);
    CHECK(session.undo());
    CHECK(editor.levelType() == LevelType::Grounded);
    CHECK(session.undo());
    CHECK(editor.levelType() == LevelType::Floating);
    FrameArena floatingArena(
        "Maker floating level frame", renderFrameArenaBytes());
    const RenderFrameData floatingFrame =
        fixture.maker.buildEditFrame({}, floatingArena, {});
    CHECK(!floatingFrame.flatBackground && floatingFrame.skyCloudsEnabled);
    CHECK(
        floatingFrame.backgroundIslandSource ==
        RenderFrameData::BackgroundIslandSource::Baked);
    // The Maker shows the islands a save would keep.
    const auto saved = bakeBackgroundIslands(
        editor.documentDefinition(),
        fixture.manifest,
        session.backgroundIslandSeed());
    CHECK(saved && !saved->empty());
    CHECK(saved && floatingFrame.backgroundIslandCount == saved->size());
    CHECK(floatingFrame.lighting.backgroundIslands.placement.biome == IslandBiome::Woodland);

    // Stepping to other islands shows them at once, where they stood.
    fixture.clickUi(levelPanel::nextIslands);
    CHECK(editor.islandBiome() == IslandBiome::Meadow);
    fixture.clickUi(levelPanel::shownIslands);
    CHECK(editor.islandBiome() == IslandBiome::Autumn);
    CHECK(session.hasUnsavedChanges());
    FrameArena autumnArena(
        "Maker autumn islands frame", renderFrameArenaBytes());
    const RenderFrameData autumnFrame =
        fixture.maker.buildEditFrame({}, autumnArena, {});
    CHECK(autumnFrame.lighting.backgroundIslands.placement.biome == IslandBiome::Autumn);
    CHECK(autumnFrame.backgroundIslandModels ==
          resolveBackgroundIslandModels(fixture.manifest, IslandBiome::Autumn));
    CHECK(autumnFrame.backgroundIslandCount == floatingFrame.backgroundIslandCount);
    fixture.clickUi(levelPanel::previousIslands);
    CHECK(editor.islandBiome() == IslandBiome::Meadow);
    CHECK(session.undo() && session.undo() && session.undo());
    CHECK(editor.islandBiome() == IslandBiome::Woodland);
    CHECK(!session.hasUnsavedChanges());
}

void testNamedMoodEditor(const FontAtlas& font)
{
    TEST("namedMoodEditor");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto& editor = session.editor();
    fixture.clickUi(levelPanel::tab);
    const auto open = [&] {
        fixture.clickUi(levelPanel::editMood);
        CHECK(maker.dialogOpen());
    };
    const auto name = [&](std::string_view text) {
        fixture.clickUi({ 96.0f, 182.0f });
        auto* edit = maker.activeTextEdit();
        CHECK(edit != nullptr);
        if (edit) edit->setText(text);
    };
    constexpr Vec2 save { 196.0f, 616.0f };
    const auto revision = session.editRevision();
    open();
    fixture.clickUi({ 196.0f, 264.0f }); // Moonlight preset
    constexpr Vec2 groundFog { 196.0f, 352.0f };
    fixture.clickUi(groundFog);
    fixture.clickUi({ 101.0f, 402.0f }); // Fog red at 25%
    fixture.clickUi({ 191.0f, 544.0f }); // Ground fog at 75%
    FrameArena arena("custom mood preview", 32U * 1024U * 1024U);
    {
        const auto preview = maker.buildEditFrame({}, arena, {});
        CHECK(
            preview.lighting.sun.color ==
            paletteFor(LightingMood::Moonlight).sunColor);
        CHECK(std::abs(preview.lighting.groundFog - 0.75f) < 0.01f);
        CHECK(std::abs(preview.lighting.groundFogColor.x - 0.25f) < 0.01f);
    }
    CHECK(!editor.lighting() && session.editRevision() == revision);
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(!maker.dialogOpen() && maker.moodLibrary().entries().empty());

    open();
    fixture.clickUi({ 196.0f, 230.0f }); // Golden hour preset
    fixture.clickUi(groundFog);
    fixture.clickUi({ 101.0f, 402.0f }); // Fog red at 25%
    fixture.clickUi({ 146.0f, 449.0f }); // Fog green at 50%
    fixture.clickUi({ 191.0f, 496.0f }); // Fog blue at 75%
    fixture.clickUi({ 101.0f, 544.0f }); // Ground fog at 25%
    fixture.clickUi({ 219.0f, 320.0f }); // Sky tint
    fixture.clickUi({ 249.0f, 402.0f }); // Increase red beyond 1.0
    name("Daylight");
    fixture.clickUi(save);
    CHECK(maker.dialogOpen() && !editor.lighting());
    name("Amber");
    fixture.clickUi(save);
    CHECK(!maker.dialogOpen());
    CHECK(maker.moodLibrary().entries().size() == 1);
    if (!editor.lighting() || !editor.lighting()->customMood) {
        CHECK(false);
        return;
    }
    const auto amber = *editor.lighting();
    CHECK(amber.customMood->name == "Amber");
    CHECK(std::abs(amber.palette().groundFog - 0.25f) < 0.01f);
    CHECK(std::abs(amber.palette().groundFogColor.x - 0.25f) < 0.01f);
    CHECK(std::abs(amber.palette().groundFogColor.y - 0.50f) < 0.01f);
    CHECK(std::abs(amber.palette().groundFogColor.z - 0.75f) < 0.01f);
    CHECK(
        amber.palette().atmosphereColor ==
        paletteFor(LightingMood::GoldenHour).atmosphereColor);
    CHECK(
        amber.palette().ambientColor ==
        paletteFor(LightingMood::GoldenHour).ambientColor);
    CHECK(
        amber.palette().skyTint.x >
        paletteFor(LightingMood::GoldenHour).skyTint.x);
    CHECK(session.editRevision() == revision + 1);
    fixture.clickUi(levelPanel::defaultLighting); // Default lighting
    CHECK(!editor.lighting());
    fixture.clickUi(levelPanel::firstSavedMood); // Saved Amber
    CHECK(
        editor.lighting() && editor.lighting()->customMood == amber.customMood);
}

void testLinkedMoodTracksLibrary(const FontAtlas& font)
{
    TEST("linkedMoodTracksLibrary");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto& editor = session.editor();
    const auto overcast = paletteFor(LightingMood::Overcast);
    const auto moonlight = paletteFor(LightingMood::Moonlight);
    CHECK(maker.moodLibrary().save({ "Preview", overcast }));
    if (maker.moodLibrary().entries().empty()) return;
    const BoardLighting authored {
        .sunAzimuthDegrees = 17.0f,
        .sunTiltDegrees = -37.0f,
        .customMood =
            NamedLightingMood { "preview", paletteFor(LightingMood::Daylight) },
    };
    auto otherScreen = authored;
    otherScreen.sunAzimuthDegrees = -80.0f;
    otherScreen.sunTiltDegrees = 12.0f;
    MakerDraftStore drafts(fixture.directory.root / "maker-drafts");
    MakerSession otherSession;
    CHECK(otherSession.setLighting(otherScreen));
    CHECK(
        otherSession.saveDraft(drafts, "Other screen") ==
        MakerSession::SaveDraftResult::Saved);
    CHECK(session.setLighting(authored));
    const auto revision = session.editRevision();
    const auto direction =
        fixture.settings.renderLighting(authored).sun.direction;
    FrameArena arena("linked mood preview", 64U * 1024U * 1024U);
    const auto sun = [&] {
        arena.reset();
        return maker.buildEditFrame({}, arena, {}).lighting.sun;
    };
    fixture.clickUi(levelPanel::tab);
    fixture.clickUi(levelPanel::firstSavedMood); // Already linked under different capitalization
    CHECK(session.editRevision() == revision);
    CHECK(editor.lighting() == authored);
    CHECK(sun().color == overcast.sunColor);
    fixture.clickUi(levelPanel::editMood);
    CHECK(maker.dialogOpen());
    CHECK(sun().color == overcast.sunColor);
    fixture.clickUi({ 96.0f, 182.0f }); // Name follows the library's spelling
    CHECK(
        maker.activeTextEdit() && maker.activeTextEdit()->text() == "Preview");
    constexpr Vec2 moonlightButton { 196.0f, 264.0f };
    fixture.clickUi(moonlightButton);
    CHECK(sun().color == moonlight.sunColor);
    CHECK(sun().direction == direction);
    CHECK(maker.moodLibrary().entries().front().palette == overcast);
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(sun().color == overcast.sunColor);
    CHECK(editor.lighting() == authored && session.editRevision() == revision);

    fixture.clickUi(levelPanel::editMood);
    fixture.clickUi(moonlightButton);
    fixture.clickUi({ 196.0f, 616.0f }); // Update & apply
    CHECK(!maker.dialogOpen());
    CHECK(maker.moodLibrary().entries().front().palette == moonlight);
    CHECK(editor.lighting() == authored && session.editRevision() == revision);
    fixture.clickUi(levelPanel::defaultLighting); // Remove the link from the screen
    CHECK(!editor.lighting());
    CHECK(session.undo());
    CHECK(editor.lighting() == authored);
    fixture.clickUi(levelPanel::editMood);
    CHECK(sun().color == moonlight.sunColor);
    CHECK(sun().direction == direction);
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(session.loadDraft(drafts, "Other screen"));
    CHECK(sun().color == moonlight.sunColor);
    CHECK(
        sun().direction ==
        fixture.settings.renderLighting(otherScreen).sun.direction);
}

void testEditsReachTheRecoveryJournal(const FontAtlas& font)
{
    TEST("editsReachTheRecoveryJournal");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    const fs::path journal =
        fixture.directory.root / "maker-recovery" / "puzzle.autosave.json";
    maker.updateAutosave();
    CHECK(!fs::exists(journal));

    maker.session().selectTile(TileType::Wall);
    fixture.click({ 6, 5 });
    // The write happens on the autosave writer's thread.
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!fs::exists(journal) &&
           std::chrono::steady_clock::now() < deadline) {
        maker.updateAutosave();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(fs::exists(journal));
}

void testEditSoundsCommitOncePerStroke(const FontAtlas& font)
{
    TEST("editSoundsCommitOncePerStroke");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    CHECK(maker.takeSounds().empty());
    maker.session().selectTile(TileType::Wall);
    InputRouter::Frame held;
    held.makerEditor.primaryPressed = true;
    held.makerEditor.primaryDown = true;
    Vec2 position = FakeHost::cellCenter(fixture.scene(), { 6, 5 });
    fixture.frame(
        held, { .position = position, .down = true, .pressedAt = position });
    CHECK(maker.session().strokeActive());
    CHECK(maker.takeSounds().empty());
    held.makerEditor.primaryPressed = false;
    for (const int x : { 7, 8, 9 }) {
        position = FakeHost::cellCenter(fixture.scene(), { x, 5 });
        fixture.frame(held, { .position = position, .down = true });
        CHECK(maker.takeSounds().empty());
    }
    fixture.frame({}, { .position = position, .releasedAt = position });
    CHECK((maker.takeSounds() == std::vector { UiSound::Adjust }));
    CHECK(maker.takeSounds().empty());
    fixture.frame({});
    CHECK(maker.takeSounds().empty());
    fixture.click({ 6, 5 }); // Painting the same tile is a no-op.
    CHECK(maker.takeSounds().empty());
    fixture.host.sceneReady = false;
    fixture.click({ 6, 6 });
    CHECK(maker.takeSounds().empty());
}

void testSaveLoadAndFailureSounds(const FontAtlas& font)
{
    TEST("saveLoadAndFailureSounds");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    InputRouter::Frame save;
    save.makerEditor.savePressed = true;
    fixture.frame(save);
    CHECK((maker.takeSounds() == std::vector { UiSound::Navigate }));
    CHECK(maker.activeTextEdit() != nullptr);
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText("invalid/name");
    SDL_Event submit {};
    submit.type = SDL_EVENT_KEY_DOWN;
    submit.key.key = SDLK_RETURN;
    CHECK(maker.handleTextResult(submit, SdlTextInputResult::Submit)
              .value_or(false));
    fixture.frame({});
    CHECK(maker.dialogOpen());
    CHECK((maker.takeSounds() == std::vector { UiSound::Error }));
    fixture.frame({});
    CHECK(maker.takeSounds().empty());
    CHECK(maker.activeTextEdit() != nullptr);
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText("Audio test draft");
    CHECK(maker.handleTextResult(submit, SdlTextInputResult::Submit)
              .value_or(false));
    fixture.frame({});
    CHECK(!maker.dialogOpen());
    CHECK((maker.takeSounds() == std::vector { UiSound::Confirm }));

    // The Load button's center in this fixture's compact toolbar.
    fixture.clickUi({ viewportSize.x - 306.0f, 31.0f });
    CHECK(maker.dialogOpen());
    CHECK((maker.takeSounds() == std::vector { UiSound::Navigate }));
    CHECK(maker.handleTextResult(submit, SdlTextInputResult::Submit)
              .value_or(false));
    fixture.frame({});
    CHECK(!maker.dialogOpen());
    CHECK((maker.takeSounds() == std::vector { UiSound::Confirm }));
}

void testLoadFiltersPuzzlesByTile(const FontAtlas& font)
{
    TEST("Load combines the puzzle name with the tiles on the saved board");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    // Each filter on its own would select an earlier draft.
    store.save("Bypass", { .layers = { { "..." }, { "C>E" } } });
    store.save("Conveyor Workshop", { .layers = { { "..." }, { "C E" } } });
    const auto target =
        store.save("West Workshop", { .layers = { { "..." }, { "E<C" } } });

    fixture.clickUi({ viewportSize.x - 306.0f, 31.0f }); // Load
    CHECK(maker.activeTextEdit());
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText("workshop");
    fixture.frame({ });
    const auto dialog =
        UiDialogLayout::centered(viewportSize, 1.0f, { 510, 472 }, 502);
    const Vec2 filter = dialog.content.position +
        Vec2 { dialog.content.size.x - 55.0f * dialog.scale,
               58.0f * dialog.scale };
    fixture.clickUi(filter);
    CHECK(maker.handleBack());
    fixture.frame({ });
    CHECK(maker.dialogOpen());
    fixture.clickUi(filter);
    auto* search = maker.activeTextEdit();
    CHECK(search && search->text().empty());
    if (!search) return;
    search->setText("conveyor");
    SDL_Event enter { };
    enter.type = SDL_EVENT_KEY_DOWN;
    enter.key.key = SDLK_RETURN;
    CHECK(maker.handleTextResult(enter, SdlTextInputResult::Submit)
              .value_or(false));
    fixture.frame({ }); // Toggle the matching tile.
    const auto submit = dialog.footerButton(126);
    const auto center = submit.position + submit.size * 0.5f;
    fixture.clickUi(center); // Apply
    CHECK(maker.dialogOpen());
    const auto row = dialog.content.position + Vec2 { 100, 130 } * dialog.scale;
    fixture.clickUi(row);
    CHECK(maker.dialogOpen());
    fixture.clickUi(row, 2);
    CHECK(!maker.dialogOpen());
    CHECK(maker.session().draftId() == target.id);
    CHECK(tileAt(maker.session(), { 1, 0, 1 }) == TileType::ConveyorLeft);

    // Another puzzle that matches the name only. The tile filter has to hide
    // it when Load opens again.
    store.save("A Workshop", { .layers = { { "..." }, { "C E" } } });
    fixture.clickUi({ viewportSize.x - 306.0f, 31.0f });
    search = maker.activeTextEdit();
    CHECK(search && search->text() == "workshop");
    fixture.clickUi(row);
    fixture.clickUi(row, 2);
    CHECK(!maker.dialogOpen());
    CHECK(maker.session().draftId() == target.id);
}

void testLoadKeepsItsScrollOffset(const FontAtlas& font)
{
    TEST("Load opens where it was scrolled to, and other lists do not disturb it");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    std::vector<std::string> ids;
    for (int i = 10; i < 50; ++i)
        ids.push_back(store.save("Room " + std::to_string(i), { .layers = { { ".." }, { "EC" } } }).id);
    const Vec2 load { viewportSize.x - 306.0f, 31.0f };
    const auto dialog = UiDialogLayout::centered(viewportSize, 1.0f, { 510, 472 }, 502);
    const auto row = dialog.content.position + Vec2 { 100, 150 } * dialog.scale;
    fixture.clickUi(load);
    InputRouter::Frame wheel;
    wheel.pointer.wheel = { 0.0f, -10.0f };
    fixture.frame(wheel, { .position = row }, row);
    fixture.clickUi(row);
    fixture.clickUi(row, 2);
    CHECK(!maker.dialogOpen());
    const auto first = maker.session().draftId();
    CHECK(first && *first != ids[0] && *first != ids[1] && *first != ids[2]);

    fixture.clickUi(load);
    const auto archived = dialog.footerButton(150, 242);
    fixture.clickUi(archived.position + archived.size * 0.5f);
    CHECK(maker.handleBack());
    fixture.frame({ });
    CHECK(maker.dialogOpen());
    // One row further down in the same place on the screen.
    const auto next = row + Vec2 { 0, 41 } * dialog.scale;
    fixture.clickUi(next);
    fixture.clickUi(next, 2);
    CHECK(!maker.dialogOpen());
    const auto position = [&](const std::optional<std::string>& id) {
        return std::ranges::find(ids, id.value_or("")) - ids.begin();
    };
    CHECK(position(maker.session().draftId()) == position(first) + 1);
}

void testTileUsageLoadsAPuzzle(const FontAtlas& font)
{
    TEST("the tile graph of an overworld loads one of its puzzles");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    const std::array linked {
        store.save("Bridge", { .layers = { { "..." }, { "CRE" } } }),
        store.save("Canal", { .layers = { { "..." }, { "C>E" } } }),
    };
    // Not in the overworld, so not in the graph.
    store.save("Spare", { .layers = { { "..." }, { "CRE" } } });
    // The puzzle that is open has edits that loading another would lose.
    fixture.click({ 2, 2 });
    CHECK(maker.session().hasUnsavedChanges());
    openOverworldWithPuzzles(fixture, linked);

    const auto showRockPuzzles = [&] {
        fixture.clickUi(textPosition(fixture, font, "Rock"));
        fixture.frame({});
    };
    fixture.clickUi(tileUsageButton);
    CHECK(maker.dialogOpen());
    showRockPuzzles();
    // The first press goes back to all the tiles, the second to the board.
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(maker.dialogOpen());
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(!maker.dialogOpen() && maker.session().overworld());

    fixture.clickUi(tileUsageButton);
    showRockPuzzles();
    CHECK(!uiTextSearch::find(fixture.ui, font, "Spare"));
    // Of the two that are linked, one has a rock.
    CHECK(uiTextSearch::find(fixture.ui, font, "Used in 1 puzzle").has_value());
    const auto bridge = textPosition(fixture, font, "Bridge");
    fixture.clickUi(bridge);
    fixture.clickUi(textPosition(fixture, font, "Load Puzzle"));
    // Cancelling the question goes back to the graph.
    CHECK(maker.dialogOpen() && maker.session().overworld());
    CHECK(maker.handleBack());
    fixture.frame({});
    fixture.frame({});
    CHECK(maker.dialogOpen() && maker.session().overworld());
    CHECK(textPosition(fixture, font, "Bridge") == bridge);

    fixture.clickUi(bridge, 2);
    InputRouter::Frame confirm;
    confirm.maker = { .next = true, .activate = true };
    fixture.frame(confirm);
    CHECK(!maker.dialogOpen() && !maker.session().overworld());
    CHECK(maker.session().draftId() == linked[0].id);
    CHECK(!maker.session().hasUnsavedChanges());

    // The open puzzle counts as it is on its board, and choosing it goes back
    // to it with its edits.
    maker.session().selectTile(TileType::Gate);
    CHECK(maker.session().beginStroke({ 1, 0 }));
    CHECK(maker.session().endStroke());
    const auto palette = MakerView::layout(viewportSize).palette;
    fixture.clickUi(palette.position + Vec2 { palette.size.x - 40, 22 });
    CHECK(maker.session().overworld());
    fixture.clickUi(tileUsageButton);
    fixture.clickUi(textPosition(fixture, font, "Gate"));
    fixture.clickUi(textPosition(fixture, font, "Bridge"));
    fixture.clickUi(textPosition(fixture, font, "Load Puzzle"));
    CHECK(!maker.dialogOpen() && !maker.session().overworld());
    CHECK(maker.session().draftId() == linked[0].id);
    CHECK(maker.session().hasUnsavedChanges());

    // One that was deleted since the graph was opened is not loaded.
    fixture.clickUi(palette.position + Vec2 { palette.size.x - 40, 22 });
    fixture.clickUi(tileUsageButton);
    CHECK(maker.handleBack()); // The selection it kept.
    fixture.frame({});
    fixture.clickUi(textPosition(fixture, font, "Conveyor"));
    store.deletePuzzle(linked[1].id);
    fixture.clickUi(textPosition(fixture, font, "Canal"));
    fixture.clickUi(textPosition(fixture, font, "Load Puzzle"));
    fixture.frame({});
    CHECK(maker.dialogOpen() && maker.session().overworld());
    (void)textPosition(fixture, font, "This saved puzzle is no longer available.");
}

void testDoubleClickLoadConfirmsUnsavedEdits(const FontAtlas& font)
{
    TEST("double-clicking a draft still asks before discarding edits");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    const auto saved =
        store.save("Bridge", { .layers = { { ".." }, { "CE" } } });
    fixture.click({ 2, 2 });
    CHECK(maker.session().hasUnsavedChanges());
    fixture.clickUi({ viewportSize.x - 306.0f, 31.0f });
    const auto dialog =
        UiDialogLayout::centered(viewportSize, 1.0f, { 510, 472 }, 502);
    const auto row = dialog.content.position + Vec2 { 100, 106 } * dialog.scale;
    fixture.clickUi(row);
    fixture.clickUi(row, 2);
    CHECK(maker.dialogOpen() && maker.session().hasUnsavedChanges());
    InputRouter::Frame confirm;
    confirm.maker = { .next = true, .activate = true };
    fixture.frame(confirm);
    CHECK(!maker.dialogOpen());
    CHECK(maker.session().draftId() == saved.id);
}

void testOfficialSourcePublishConfirmation(const FontAtlas& font)
{
    TEST("official source publish requires a developer destination and confirmation");
    TemporaryDirectory scratch;
    const CampaignLibrary seed(scratch.root / "seed", {});
    const auto starter = seed.create("Test package");
    const auto source = scratch.root / "source";
    const auto runtime = scratch.root / "runtime";
    fs::copy(starter.contentRoot, source, fs::copy_options::recursive);
    fs::copy(source, runtime, fs::copy_options::recursive);
    Fixture fixture(font, runtime);
    auto& maker = fixture.maker;
    constexpr Vec2 campaigns {700, 31};
    const auto menuRow = [&](int index, bool developerMenu) {
        const auto dialog = UiDialogLayout::centered(viewportSize, 1.0f,
            developerMenu ? Vec2{500, 630} : Vec2{500, 589}, developerMenu ? 658.0f : 617.0f);
        fixture.clickUi(dialog.content.position + Vec2{110, 51.0f + 41.0f * index} * dialog.scale);
    };
    fixture.clickUi(campaigns);
    menuRow(2, false); // Open Campaign
    auto* search = maker.activeTextEdit();
    CHECK(search);
    if (!search) return;
    search->setText("Official Campaign");
    SDL_Event submit{};
    submit.type = SDL_EVENT_KEY_DOWN;
    submit.key.key = SDLK_RETURN;
    CHECK(maker.handleTextResult(submit, SdlTextInputResult::Submit).value_or(false));
    fixture.frame({});
    CHECK(!maker.dialogOpen() && maker.session().overworld());
    const auto layout = MakerView::layout(viewportSize);
    fixture.clickUi(layout.palette.position + Vec2{layout.palette.size.x - 40, 22});
    CHECK(!maker.session().overworld());
    const auto file = fs::path("puzzles/puzzle0.scr");
    const auto before = Puzzle::loadDefinitionFromFile(source / file);
    const CameraAngles angles{ .pitchDegrees = 44, .yawDegrees = 71 };
    CHECK(maker.session().setCameraAngles(angles));

    // Without a source destination, the repository row cannot open another dialog.
    fixture.clickUi(campaigns);
    menuRow(8, true);
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(!maker.dialogOpen());

    fixture.host.repositoryRoot = source;
    fixture.clickUi(campaigns);
    menuRow(8, true);
    CHECK(maker.dialogOpen() && maker.session().hasUnsavedChanges());
    InputRouter::Frame accept;
    accept.navigationKeys.activatePressed = true;
    fixture.frame(accept); // The initial selection cancels publication.
    CHECK(maker.session().hasUnsavedChanges());
    CHECK(Puzzle::loadDefinitionFromFile(source / file) == before);
    menuRow(8, true);
    accept.navigationKeys.right.pressed = true;
    fixture.frame(accept);
    CHECK(!maker.session().hasUnsavedChanges());
    CHECK(Puzzle::loadDefinitionFromFile(source / file).cameraAngles == angles);
    CHECK(Puzzle::loadDefinitionFromFile(runtime / file).cameraAngles == angles);
}

void testRecoverSharedPuzzleThroughMaker(const FontAtlas& font)
{
    TEST("restore a deleted shared draft from the puzzle library");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    const auto saved = store.save("Old Orchard", { .layers = { { ".." }, { "EC" } } });
    store.deletePuzzle(saved.id);
    fixture.clickUi({ viewportSize.x - 306.0f, 31.0f }); // Load
    const auto load = UiDialogLayout::centered(viewportSize, 1.0f, {510, 472}, 502);
    const auto archived = load.footerButton(150, 242);
    fixture.clickUi(archived.position + archived.size * 0.5f);
    const auto picker = UiDialogLayout::centered(viewportSize, 1.0f, {510, 432}, 462);
    const auto deleteButton = picker.content.position + Vec2{430, 65} * picker.scale;
    fixture.clickUi(deleteButton);
    InputRouter::Frame accept;
    accept.navigationKeys.activatePressed = true;
    fixture.frame(accept); // Purge defaults to Cancel.
    CHECK(store.archivedPuzzles().size() == 1);
    fixture.frame(accept); // Restore
    CHECK(store.archivedPuzzles().empty());
    CHECK(store.findPuzzleById(saved.id) == saved);
    fixture.frame(accept); // Load the restored selection.
    CHECK(!maker.dialogOpen());
    CHECK(maker.session().draftId() == saved.id && maker.session().draftName() == saved.name);
}

void testRecoverOverworldScreenThroughMap(const FontAtlas& font)
{
    TEST("choose a destination in the map for an archived screen");
    Fixture fixture(font);
    const auto layout = MakerView::layout(viewportSize);
    fixture.clickUi(layout.palette.position + Vec2{layout.palette.size.x - 40, 22});
    auto& world = fixture.maker.session();
    CHECK(world.newOverworldDraft(3, 3));
    world.selectTile(TileType::Wall);
    CHECK(world.beginStroke({3, 1}) && world.endStroke());
    const auto east = world.overworldLayout().screens.back().id;
    CHECK(world.deleteOverworldScreen(east));
    fixture.clickUi(layout.footer.position + Vec2{100, 17});
    const Vec2 recover{952, 636};
    fixture.clickUi(recover);
    CHECK(fixture.maker.activeTextEdit());
    CHECK(fixture.maker.handleBack());
    fixture.frame({});
    CHECK(fixture.maker.dialogOpen());
    fixture.clickUi(recover);
    InputRouter::Frame accept;
    accept.navigationKeys.activatePressed = true;
    fixture.frame(accept); // Choose screen.
    fixture.clickUi({640, 365}); // Occupied origin.
    CHECK(world.archivedOverworldScreens() == std::vector<OverworldScreenId>{east});
    fixture.clickUi({640, 297}); // Free northern neighbor.
    CHECK(world.archivedOverworldScreens().empty());
    CHECK(world.currentScreenId() == east && (world.currentScreenSlot() == OverworldSlot{0, -1}));
    CHECK(world.undo() && world.archivedOverworldScreens() == std::vector<OverworldScreenId>{east});
}

void testRepositoryScreenRecoveryCanRetry(const FontAtlas& font)
{
    TEST("a missing repository archive only interrupts the selected screen restore");
    TemporaryDirectory scratch;
    const CampaignLibrary seed(scratch.root / "seed", {});
    const auto starter = seed.create("Test package");
    const auto source = scratch.root / "source";
    fs::copy(starter.contentRoot, source, fs::copy_options::recursive);
    const auto archive = source / "overworld/Deleted/screen33.scr";
    fs::create_directories(archive.parent_path());
    std::ofstream(archive) << "broken archive";

    Fixture fixture(font, starter.contentRoot);
    fixture.host.repositoryRoot = source;
    fixture.clickUi({700, 31}); // Campaigns
    const auto menu = UiDialogLayout::centered(viewportSize, 1.0f, {500, 589}, 617);
    fixture.clickUi(menu.content.position + Vec2{110, 51 + 41 * 2} * menu.scale);
    InputRouter::Frame accept;
    accept.navigationKeys.activatePressed = true;
    fixture.frame(accept); // Open the official campaign despite the damaged file.
    auto& world = fixture.maker.session();
    CHECK(world.overworld() && !fixture.maker.dialogOpen());
    if (!world.overworld()) return;
    CHECK(world.archivedOverworldScreens() == std::vector<OverworldScreenId>{33});
    fixture.clickUi(MakerView::layout(viewportSize).footer.position + Vec2{100, 17});
    fixture.clickUi({952, 636});
    fixture.frame(accept); // Pick screen 33.
    fs::rename(archive, archive.parent_path() / "broken.scr");
    fixture.clickUi({640, 297});
    CHECK(fixture.maker.activeTextEdit()); // Returned to the refreshed picker with an error.
    CHECK(!world.overworldDefinition(33));
    CHECK(fixture.maker.handleBack());
    fixture.frame({});

    MakerSession empty;
    CHECK(empty.newOverworldDraft(world.overworldLayout().screenWidth, world.overworldLayout().screenHeight));
    {
        std::ofstream file(archive);
        for (const auto& line : Puzzle::serializeDefinition(*empty.overworldDefinition(1))) file << line << '\n';
    }
    fixture.clickUi({952, 636});
    fixture.frame(accept);
    fixture.clickUi({640, 297});
    CHECK(world.currentScreenId() == 33 && (world.currentScreenSlot() == OverworldSlot{0, -1}));
    CHECK(fs::exists(archive));
}

void testCampaignAuthoringKeepsBothWorkspaces(const FontAtlas& font)
{
    TEST("campaignAuthoringKeepsBothWorkspaces");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    fixture.click({ 2, 2 });
    CHECK(maker.session().hasUnsavedChanges());

    const auto manager =
        UiDialogLayout::centered(viewportSize, 1.0f, { 500, 589 }, 617);
    const auto choose = [&](int row) {
        fixture.clickUi(
            manager.content.position + Vec2 { 110, 51.0f + 41.0f * row });
    };
    const auto submitText = [&](std::string_view text) {
        auto* field = maker.activeTextEdit();
        CHECK(field != nullptr);
        if (!field) return;
        field->setText(std::string(text));
        SDL_Event submit {};
        submit.type = SDL_EVENT_KEY_DOWN;
        submit.key.key = SDLK_RETURN;
        CHECK(maker.handleTextResult(submit, SdlTextInputResult::Submit)
                  .value_or(false));
        fixture.frame({});
    };
    constexpr Vec2 campaigns { 700, 31 };
    fixture.clickUi(campaigns);
    CHECK(maker.dialogOpen());
    choose(0);
    auto* campaignName = maker.activeTextEdit();
    CHECK(campaignName);
    if (!campaignName) return;
    campaignName->setText("Moon Garden");
    const auto tab = [&] {
        SDL_Event key {};
        key.type = SDL_EVENT_KEY_DOWN;
        key.key.key = SDLK_TAB;
        const auto result = maker.textFocused() ? SdlTextInputResult::Blur : SdlTextInputResult::Ignored;
        CHECK(maker.handleTextResult(key, result).value_or(false));
        fixture.frame({});
    };
    InputRouter::Frame enter;
    enter.navigationKeys.activatePressed = true;
    tab(); // Width minus
    tab(); // Width plus
    fixture.frame(enter);
    tab(); // Height minus
    fixture.frame(enter);
    tab(); // Height plus
    tab(); // Cancel
    tab(); // Create
    fixture.frame(enter);
    CHECK(!maker.dialogOpen());
    CHECK(maker.session().overworld());
    if (!maker.session().overworld()) return;
    CHECK(maker.session().draftName() == "Overworld");
    CHECK(maker.session().overworldLayout().screenWidth == 6);
    CHECK(maker.session().overworldLayout().screenHeight == 2);

    CampaignLibrary library(fixture.directory.root, {});
    const auto created = library.list().back();
    fixture.host.repositoryRoot = fixture.directory.root / "source";
    fixture.clickUi(campaigns);
    const auto repositoryMenu = UiDialogLayout::centered(viewportSize, 1.0f, {500, 630}, 658);
    // Even in a developer build, a custom campaign cannot open the source confirmation.
    fixture.clickUi(repositoryMenu.content.position + Vec2{110, 51 + 41 * 8} * repositoryMenu.scale);
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(!maker.dialogOpen());
    fixture.host.repositoryRoot.clear();
    fixture.host.renameInLibrary = [&](std::string_view id, std::string_view name) {
        CHECK(id == created.id);
        return library.rename(id, name);
    };
    const auto layout = MakerView::layout(viewportSize);
    const Vec2 switchMode =
        layout.palette.position + Vec2 { layout.palette.size.x - 40, 22 };
    fixture.clickUi(switchMode);
    CHECK(!maker.session().overworld());
    CHECK(maker.session().newDraft(3, 3));
    maker.session().selectTile(TileType::Knight);
    CHECK(maker.session().beginStroke({ 0, 0 }));
    maker.session().endStroke();
    maker.session().selectTile(TileType::End);
    CHECK(maker.session().beginStroke({ 2, 2 }));
    maker.session().endStroke();

    const auto puzzleRevision = maker.session().editRevision();
    fixture.clickUi(campaigns);
    choose(6); // Rename the campaign while the puzzle has unsaved edits.
    auto* name = maker.activeTextEdit();
    CHECK(name && name->text() == "Moon Garden");
    if (!name) return;
    name->setText("Canceled name");
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(library.get(created.id).name == "Moon Garden");
    choose(6);
    submitText("Official Campaign");
    CHECK(library.get(created.id).name == "Moon Garden");
    name = maker.activeTextEdit();
    CHECK(name && name->text() == "Official Campaign");
    submitText("Moon Orchid");
    CHECK(library.get(created.id).name == "Moon Orchid");
    choose(6);
    name = maker.activeTextEdit();
    CHECK(name && name->text() == "Moon Orchid");
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(!maker.dialogOpen());
    CHECK(maker.session().editRevision() == puzzleRevision);
    CHECK(maker.session().hasUnsavedChanges());
    CHECK(maker.session().draftName().empty());
    fixture.clickUi(switchMode);
    CHECK(maker.session().overworld());

    fixture.clickUi(campaigns);
    choose(3); // Publishing leaves the unrelated, unnamed puzzle in the editor.
    CHECK(loadPuzzleCatalog(library.get(created.id).contentRoot).puzzles.size() == 1);
    CHECK(maker.handleBack());
    fixture.frame({});
    fixture.clickUi(switchMode);
    CHECK(maker.session().hasUnsavedChanges());
    InputRouter::Frame savePuzzle;
    savePuzzle.makerEditor.savePressed = true;
    fixture.frame(savePuzzle);
    submitText("Second Room");
    const MakerDraftStore shared(fixture.directory.root / "maker-drafts");
    const auto secondRoom = shared.findPuzzleByName("Second Room");
    CHECK(secondRoom.has_value());
    if (!secondRoom) return;
    CHECK(library.puzzleIds(created).size() == 1);
    const auto lastSaved = shared.loadById(secondRoom->id);
    maker.session().selectTile(TileType::Wall);
    CHECK(maker.session().beginStroke({ 1, 0 }));
    maker.session().endStroke();
    const auto edited = maker.session().editor().documentDefinition();
    CHECK(lastSaved != edited);
    fixture.clickUi(switchMode);
    fixture.clickUi(campaigns);
    choose(3); // An unlinked shared puzzle retains its pending changes.
    CHECK(shared.loadById(secondRoom->id) == lastSaved);
    CHECK(maker.handleBack());
    fixture.frame({});

    constexpr GridPosition3 flag { 4, 1, 1 };
    maker.session().selectLayer(flag.z);
    maker.session().selectPuzzleSelectorBrush();
    CHECK(maker.session().beginStroke(flag, MakerSession::StrokeMode::Brush));
    CHECK(maker.session().endStroke());
    fixture.rightClick({flag.x, flag.y});
    const auto flagProperties = maker.session().tileProperties();
    CHECK(!maker.dialogOpen() && flagProperties && flagProperties->selector);
    if (!flagProperties) return;
    fixture.clickUi(MakerView::layout(viewportSize).palette.position +
        Vec2 { 100, flagProperties->stack.size() > 1 ? 136.0f : 101.0f });
    CHECK(maker.dialogOpen());
    submitText("Second Room");
    CHECK(!maker.dialogOpen());
    const auto* attached = maker.session().puzzleSelectorAt(flag);
    CHECK(attached && attached->draftId == secondRoom->id);
    InputRouter::Frame play;
    play.toggleMakerPlaytestPressed = true;
    fixture.frame(play);
    CHECK(maker.playtest() && std::ranges::any_of(maker.playtest()->selectorTargets,
        [&](const auto& target) { return target.second.id == secondRoom->id; }));
    CHECK(maker.handleBack());
    fixture.frame({});
    fixture.clickUi(campaigns);
    choose(3);
    CHECK(shared.loadById(secondRoom->id) == edited);
    const auto campaignsOnDisk = library.list();
    CHECK(campaignsOnDisk.size() == 2);
    const auto saved =
        std::ranges::find(campaignsOnDisk, "Moon Orchid", &CampaignInfo::name);
    if (saved == campaignsOnDisk.end()) return;
    CHECK(loadPuzzleCatalog(saved->contentRoot).puzzles.size() == 2);
    const auto playableRoot = saved->contentRoot;
    choose(4); // Online submission only displays its availability.
    CHECK(library.get(saved->id).contentRoot == playableRoot);
    CHECK(maker.dialogOpen());
    choose(5); // Standalone working edits are offered for recovery.
    CHECK(maker.dialogOpen());
    InputRouter::Frame accept;
    accept.maker.activate = true;
    fixture.frame(accept);
    CHECK(!maker.dialogOpen());
    CHECK(!maker.session().overworld());
    CHECK(maker.session().hasUnsavedChanges());
    CHECK(tileAt(maker.session(), { 2, 2, 1 }) == TileType::Wall);

    fixture.clickUi(campaigns);
    choose(2);
    submitText("Moon Orchid");
    CHECK(!maker.dialogOpen());
    CHECK(maker.session().overworld());
    if (!maker.session().overworld()) return;
    CHECK(maker.session().draftName() == "Overworld");

    int removalAttempts = 0;
    fixture.host.removeFromLibrary = [&](std::string_view id) {
        CHECK(id == saved->id);
        if (++removalAttempts == 1) throw std::runtime_error("Campaign files are busy.");
        library.remove(id);
    };
    fixture.clickUi(campaigns);
    choose(7);
    fixture.frame(accept); // Confirm defaults to Cancel.
    CHECK(removalAttempts == 0);
    CHECK(library.get(saved->id).contentRoot == playableRoot);

    choose(7);
    InputRouter::Frame confirm;
    confirm.navigationKeys.right.pressed = true;
    confirm.navigationKeys.activatePressed = true;
    fixture.frame(confirm);
    CHECK(removalAttempts == 1);
    CHECK(maker.dialogOpen());
    CHECK(!maker.session().overworld());
    CHECK(library.get(saved->id).contentRoot == playableRoot);
    fixture.frame(confirm); // Retry the same ID after detaching its workspace.
    CHECK(removalAttempts == 2);
    CHECK(library.list().size() == 1);
    CHECK(library.list().front().id == CampaignLibrary::defaultId);
    CHECK(maker.dialogOpen());
    fixture.frame(accept); // The standalone recovery journal is still available.
    CHECK(!maker.dialogOpen());
    CHECK(tileAt(maker.session(), { 2, 2, 1 }) == TileType::Wall);
    CHECK(!fs::exists(fixture.directory.root / "campaign-workspaces" / saved->id));
    CHECK(shared.findPuzzleById(secondRoom->id) == secondRoom);

    // Browser deletion can detach a closed Maker with no campaign dialog.
    fixture.clickUi(campaigns);
    choose(0);
    submitText("Harbor");
    CHECK(maker.session().overworld());
    CHECK(maker.session().overworldLayout().screenWidth == CampaignLibrary::defaultScreenWidth);
    CHECK(maker.session().overworldLayout().screenHeight == CampaignLibrary::defaultScreenHeight);
    const auto harbor = library.list().back();
    CHECK(harbor.name == "Harbor");
    maker.close();
    const auto renamed = library.rename(harbor.id, "New Harbor");
    maker.campaignRenamed(renamed.id, renamed.name);
    maker.open();
    fixture.frame({});
    fixture.clickUi(campaigns);
    choose(6);
    name = maker.activeTextEdit();
    CHECK(name && name->text() == "New Harbor");
    maker.close();
    maker.leaveCampaignForRemoval(harbor.id);
    CHECK(!maker.dialogOpen());
    library.remove(harbor.id);
    maker.open();
    CHECK(maker.dialogOpen());
    fixture.frame(accept);
    CHECK(!maker.session().overworld());
    CHECK(tileAt(maker.session(), { 2, 2, 1 }) == TileType::Wall);
    maker.shutdown();
    CHECK(!fs::exists(fixture.directory.root / "campaign-workspaces" / harbor.id));
}

void testPlaytestPanelAndBackSounds(const FontAtlas& font)
{
    TEST("playtestPanelAndBackSounds");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    CHECK(!maker.handleBack());
    CHECK(maker.takeSounds().empty());
    const auto layout = MakerView::layout(viewportSize, 1.0f);
    fixture.clickUi(
        layout.palette.position +
        Vec2 { 70.0f, layout.palette.size.y - 19.5f });
    CHECK((maker.takeSounds() == std::vector { UiSound::Navigate }));
    CHECK(maker.handleBack());
    CHECK((maker.takeSounds() == std::vector { UiSound::Back }));
    CHECK(!maker.handleBack());
    CHECK(maker.takeSounds().empty());

    InputRouter::Frame play;
    play.toggleMakerPlaytestPressed = true;
    fixture.frame(play);
    CHECK(maker.playing());
    CHECK((maker.takeSounds() == std::vector { UiSound::Confirm }));
    CHECK(maker.handleBack());
    CHECK((maker.takeSounds() == std::vector { UiSound::Back }));
    CHECK(
        maker.session().newDraft(9, 7)); // A valid edit, but no playable hero.
    fixture.frame(play);
    CHECK(!maker.playing());
    CHECK((maker.takeSounds() == std::vector { UiSound::Error }));
}

void testBackUnwindsOneLevelAtATime(const FontAtlas& font)
{
    TEST("backUnwindsOneLevelAtATime");
    Fixture fixture(font);
    auto& maker = fixture.maker;

    // Nothing to unwind: the shell gets the press.
    CHECK(!maker.handleBack());

    InputRouter::Frame save;
    save.makerEditor.savePressed = true;
    fixture.frame(save);
    CHECK(maker.dialogOpen());
    CHECK(maker.handleBack());
    // The dialog closes when it next draws.
    fixture.frame({});
    CHECK(!maker.dialogOpen());

    InputRouter::Frame focus;
    focus.makerBoard.togglePressed = true;
    fixture.frame(focus);
    CHECK(maker.boardCursorFocused());
    CHECK(maker.handleBack());
    CHECK(!maker.boardCursorFocused());

    fixture.frame({});
    maker.session().setTool(MakerSession::Tool::SelectArea);
    CHECK(maker.handleBack());
    CHECK(maker.session().tool() == MakerSession::Tool::Paint);
    CHECK(!maker.handleBack());

    // With the options menu open the press belongs to the menu.
    fixture.frame(focus);
    CHECK(maker.boardCursorFocused());
    fixture.host.options = true;
    CHECK(!maker.handleBack());
    CHECK(maker.boardCursorFocused());
    CHECK(fixture.host.backRequests == 0);
}

void testPuzzleLecternAndWardrobeThroughMaker(const FontAtlas& font)
{
    TEST("puzzleLecternAndWardrobeThroughMaker");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    CHECK(session.newDraft(5, 5));
    const auto panel = MakerView::layout(viewportSize).palette;
    const auto choose = [&](std::string_view name) {
        CHECK(maker.focusSearch());
        auto* search = maker.activeTextEdit();
        CHECK(search);
        if (!search) return;
        search->setText(std::string(name));
        fixture.frame({});
        fixture.clickUi(panel.position + Vec2 {60, 132});
    };

    choose("Wardrobe Engineer");
    fixture.click({1, 2});
    CHECK(tileAt(session, {1, 2, 1}) == TileType::WardrobeEngineer);
    choose("Lectern");
    InputRouter::Frame rotate;
    rotate.makerEditor.rotateTilePressed = true;
    fixture.frame(rotate);
    fixture.click({2, 2});
    CHECK(tileAt(session, {2, 2, 1}) == TileType::LecternEast);

    const auto editText = panel.position + Vec2 { 100, 101 };
    const auto center = FakeHost::cellCenter(fixture.scene(), {2, 2});
    fixture.rightClick({2, 2});
    CHECK(!maker.dialogOpen() && session.tileProperties() && session.tileProperties()->lectern);
    fixture.clickUi(editText);
    CHECK(maker.dialogOpen() && maker.activeTextEdit());
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText(R"(Find the wardrobe.\nThen return.)");
    SDL_Event enter {};
    enter.type = SDL_EVENT_KEY_DOWN;
    enter.key.key = SDLK_RETURN;
    CHECK(maker.handleTextResult(enter, SdlTextInputResult::Submit).value_or(false));
    fixture.frame({});
    CHECK(!maker.dialogOpen());
    const auto* lectern = session.lecternAt({2, 2, 1});
    CHECK(lectern && lectern->text == "Find the wardrobe.\nThen return.");

    // The keyboard/controller context action opens the same Properties panel.
    InputRouter::Frame focus;
    focus.makerBoard.togglePressed = true;
    fixture.frame(focus, {.position = center});
    InputRouter::Frame context;
    context.makerBoard.contextPressed = true;
    fixture.frame(context);
    CHECK(!maker.dialogOpen() && session.tileProperties() && session.tileProperties()->lectern);
    fixture.clickUi(editText);
    CHECK(maker.dialogOpen() && maker.activeTextEdit());
    if (maker.activeTextEdit())
        CHECK(maker.activeTextEdit()->text() == R"(Find the wardrobe.\nThen return.)");
}

void testBoardCursorMovesAndUsesTheTool(const FontAtlas& font)
{
    TEST("boardCursorMovesAndUsesTheTool");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    const auto& editor = maker.session().editor();
    maker.session().selectTile(TileType::Wall);
    const int layer = static_cast<int>(editor.activeLayer());
    const GridPosition center {
        static_cast<int>(editor.documentWidth() / 2),
        static_cast<int>(editor.documentHeight() / 2),
    };

    InputRouter::Frame focus;
    focus.makerBoard.togglePressed = true;
    fixture.frame(focus);
    CHECK(maker.boardCursorFocused());

    // The fake camera's right vector is +x, so Right moves one column over.
    InputRouter::Frame right;
    right.makerBoard.direction = { 1, 0 };
    fixture.frame(right);
    fixture.frame({});
    const GridPosition3 target { center.x + 1, center.y, layer };
    CHECK(tileAt(maker.session(), target) == TileType::Air);

    InputRouter::Frame activate;
    activate.makerBoard.activatePressed = true;
    fixture.frame(activate);
    CHECK(tileAt(maker.session(), target) == TileType::Wall);
    CHECK(
        tileAt(maker.session(), { center.x, center.y, layer }) ==
        TileType::Air);
    CHECK(maker.boardCursorFocused());
}

void testTestPlayBorrowsTheHostAndReturns(const FontAtlas& font)
{
    TEST("testPlayBorrowsTheHostAndReturns");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& host = fixture.host;

    InputRouter::Frame play;
    play.toggleMakerPlaytestPressed = true;
    fixture.frame(play);
    CHECK(maker.playing() && !maker.editing());
    CHECK(maker.playtest() != nullptr);
    CHECK(
        host.playtestsConfigured == 1 && host.assetRequests == 1 &&
        host.atmospheresSet == 1);
    if (maker.playtest()) {
        const auto& board = maker.playtest()->activeBoard();
        CHECK(board.puzzle.width() == maker.session().editor().documentWidth());
        CHECK(!board.solved);
    }

    // Back leaves Test Play before it touches the editing state.
    CHECK(maker.handleBack());
    CHECK(!maker.playing() && maker.editing());
    CHECK(host.atmospheresRestored == 1);

    maker.close();
    CHECK(!maker.isOpen());
    CHECK(host.textBlurs > 0);
}

void startSolutionPlaytest(Fixture& fixture)
{
    InputRouter::Frame play;
    play.toggleMakerPlaytestPressed = true;
    fixture.frame(play);
    CHECK(fixture.maker.playing());
}

std::vector<solution::TimedFrame> playOneStepPuzzle(
    MakerController& maker, GameplayLoop::InputFrame step)
{
    std::vector<solution::TimedFrame> frames;
    const auto advance = [&](GameplayLoop::InputFrame input, float dt) {
        frames.push_back({ input, dt });
        return maker.updatePlaytestGameplay(input, dt).draftSolved;
    };
    // Input and timing before the move matter to boards with automatic motion.
    CHECK(!advance({}, 0.0f));
    CHECK(!advance({ .restartPressed = true }, 0.025f));
    bool solved = advance(step, 0.03125f);
    for (int i = 0; i < 40 && !solved; ++i)
        solved = advance({}, 0.05f);
    CHECK(solved);
    return frames;
}

void checkPlaytestSolution(const solution::SolveToStore& solve,
    const Puzzle::Definition& definition, const std::vector<solution::TimedFrame>& frames)
{
    CHECK(solve.definition == definition);
    CHECK(solve.frames == frames);
    CHECK(solve.playingDraft);
    const auto board = Puzzle::loadFromDefinition(definition, solve.name);
    const auto recorded = solution::recordTimed(board, definition, solve.frames,
        solve.name, nullptr, solve.playingDraft);
    CHECK_MESSAGE(recorded.solved, recorded.error.c_str());
    if (!recorded.solved) return;
    const auto replay = solution::replay(board, recorded.solution);
    CHECK_MESSAGE(replay.passed, replay.message.c_str());
}

void testPuzzlePlaytestRecordsTheEditedDefinition(const FontAtlas& font)
{
    TEST("puzzle playtest records the edited definition once and produces a passing proof");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    const auto saved = store.save("Short Walk",
        { .layers = { { "..", ".." }, { "CE", "  " } } });
    CHECK(maker.session().loadDraft(store, saved.name, saved.id));
    maker.session().selectLayer(1);
    maker.session().selectTile(TileType::Wall);
    CHECK(maker.session().beginStroke({ 1, 1 }));
    CHECK(maker.session().endStroke());
    const auto edited = maker.session().editor().documentDefinition();
    CHECK(edited != store.loadById(saved.id));

    const GameplayLoop::InputFrame right { .right = { .pressed = true, .down = true } };
    startSolutionPlaytest(fixture);
    if (!maker.playing()) return;
    (void)playOneStepPuzzle(maker, right);
    CHECK(fixture.host.playtestSolutions.empty());
    CHECK(maker.handleBack());

    const auto campaign = fixture.directory.root / "source" / "campaign";
    fixture.host.recording = true;
    startSolutionPlaytest(fixture);
    if (!maker.playing()) return;
    (void)maker.updatePlaytestGameplay({ .left = { .pressed = true } }, 0.0625f);
    CHECK(maker.handleBack());
    CHECK(fixture.host.playtestSolutions.empty());

    startSolutionPlaytest(fixture);
    if (!maker.playing()) return;
    const auto frames = playOneStepPuzzle(maker, right);
    (void)maker.updatePlaytestGameplay({}, 0.05f);
    CHECK(fixture.host.playtestSolutions.size() == 1);
    if (fixture.host.playtestSolutions.size() != 1) return;
    const auto& solve = fixture.host.playtestSolutions.front();
    CHECK(solve.name == saved.name);
    checkPlaytestSolution(solve, edited, frames);

    const auto solutions = fixture.directory.root / "source" / "solutions";
    const auto draftFile = solutions / "drafts" /
        (solution::digestText(solution::puzzleDigest(edited)) + ".solution");
    const auto savedChanges = solution::reconcileStore(campaign, solutions, solve);
    CHECK(std::ranges::any_of(savedChanges, [](const solution::StoreChange& change) {
        return change.kind == solution::StoreChange::Kind::Saved;
    }));
    CHECK(fs::is_regular_file(draftFile));

    // Publishing this content later should promote the proof without a second solve.
    const auto file = puzzleFilePath(campaign, { 7 });
    fs::create_directories(file.parent_path());
    {
        std::ofstream output(file, std::ios::binary);
        for (const auto& line : Puzzle::serializeDefinition(edited)) output << line << '\n';
        CHECK(output.good());
    }
    const auto publishedChanges = solution::reconcileStore(campaign, solutions);
    CHECK(std::ranges::any_of(publishedChanges, [](const solution::StoreChange& change) {
        return change.kind == solution::StoreChange::Kind::Moved;
    }));
    CHECK(!fs::exists(draftFile));
    CHECK(fs::is_regular_file(solutions / solution::fileNameFor({ 7 })));
    const auto report = solution::auditCoverage(campaign, solutions);
    CHECK(report.passed() && report.puzzles == 1 && report.replayed == 1);
}

void testPlaySolutionShowsTheRecordedSolve(const FontAtlas& font)
{
    TEST("Play Solution plays the recorded solve of the open puzzle");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& host = fixture.host;
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    const Puzzle::Definition definition { .layers = { { "...." }, { "C  E" } } };
    const auto saved = store.save("Straight On", definition);
    CHECK(maker.session().loadDraft(store, saved.name, saved.id));
    const Vec2 button = toolbarButton(font, MakerCommand::PlaySolution);

    // A host that records nothing has no button there.
    fixture.clickUi(button);
    CHECK(!maker.playing());
    CHECK(maker.handleBack());
    host.recording = true;
    fixture.frame({});
    fixture.clickUi(button);
    CHECK(!maker.playing());
    CHECK(maker.session().status() == tr(MakerText::NoSolutionRecordedYet));

    // The solve goes back once, which nobody has to see again.
    const auto board = Puzzle::loadFromDefinition(definition, saved.name);
    std::vector<solution::TimedFrame> frames;
    for (const char key : std::string_view("RLRRR")) {
        solution::TimedFrame frame { .elapsedSeconds = 1.0f };
        (key == 'R' ? frame.input.right : frame.input.left).pressed = true;
        frames.push_back(frame);
        frames.push_back({ .input = {}, .elapsedSeconds = 1.0f });
    }
    auto recorded = solution::recordTimed(board, definition, frames, saved.name);
    CHECK_MESSAGE(recorded.solved, recorded.error.c_str());
    solution::Solution outdated;
    outdated.run.frames.push_back({ .input = {}, .elapsedSeconds = 1.0f });
    host.recordings = { outdated };
    fixture.clickUi(button);
    CHECK(!maker.playing());
    CHECK(maker.session().status() == tr(MakerText::RecordedSolutionNoLongerWorks));

    host.recordings.push_back(std::move(recorded.solution));
    fixture.clickUi(button);
    CHECK(maker.playing());
    if (!maker.playing()) return;
    const auto watch = [&](GameplayLoop::InputFrame player) {
        for (int frame = 0; frame < 600; ++frame) {
            float seconds = 1.0f / 60.0f;
            maker.playSolution(player, {}, seconds);
            if (maker.updatePlaytestGameplay(player, seconds).draftSolved) return true;
            // Nobody else walks the hero.
            player = { .up = { .pressed = true, .down = true }, .cycleHeroPressed = true };
        }
        return false;
    };
    CHECK(watch({}));
    CHECK(maker.playtest()->board.session.playerMoveCount() == 3);
    CHECK(watch({ .restartPressed = true }));
    CHECK(maker.playtest()->board.session.playerMoveCount() == 3);
    // Watching is not solving.
    CHECK(host.playtestSolutions.empty());

    // Its keys. A step ends by itself, and a held key goes on.
    const auto& shown = *maker.playtest()->solution;
    const auto& session = maker.playtest()->board.session;
    const auto play = [&](GameplayLoop::InputFrame player, int frames, InputRouter::NavigationKeys keys = {}) {
        for (int frame = 0; frame < frames; ++frame) {
            float seconds = 1.0f / 60.0f;
            auto input = player;
            maker.playSolution(input, keys, seconds);
            if (maker.updatePlaytestGameplay(input, seconds).draftSolved) maker.playtest()->board.solved = true;
            player.left.pressed = player.right.pressed = player.interactPressed = false;
            keys.left.pressed = keys.right.pressed = keys.activatePressed = false;
        }
    };
    const auto heroAt = [&] { return session.state().players.front().cell.x; };
    maker.playtest()->board.solved = true;
    play({ .left = { .pressed = true } }, 60);
    CHECK(shown.made() == 2 && heroAt() == 2 && !maker.playtest()->board.solved);
    play({ .left = { .pressed = true, .down = true } }, 60);
    CHECK(shown.made() == 0 && heroAt() == 0);
    play({ .right = { .pressed = true } }, 60);
    CHECK(shown.made() == 1 && heroAt() == 1);
    // The arrow keys and Enter do the same, whatever the hero walks with.
    play({}, 60, { .right = { .pressed = true } });
    CHECK(shown.made() == 2 && heroAt() == 2);
    play({}, 60, { .left = { .pressed = true, .down = true } });
    CHECK(shown.made() == 0 && heroAt() == 0);
    play({}, 5, { .activatePressed = true });
    CHECK(shown.playing());
    play({}, 60, { .activatePressed = true });
    // From the start, it waits a moment before the first move.
    CHECK(!shown.playing() && shown.made() == 0 && heroAt() == 0);
    play({ .right = { .pressed = true } }, 60);
    play({ .interactPressed = true }, 5);
    CHECK(shown.playing());
    play({ .interactPressed = true }, 60);
    CHECK(!shown.playing() && shown.made() == 2 && heroAt() == 2);

    // Its timeline: a cell for the start and one for each move, and the
    // buttons below them.
    fixture.frame({});
    const auto bar = MakerView::playtestLayout(viewportSize, 1.0f, true).footer;
    const float middle = bar.position.x + bar.size.x * 0.5f;
    const auto clickCell = [&](float cell) {
        fixture.clickUi({ middle + (cell - 1.5f) * 34.0f, bar.position.y + 25.0f });
    };
    const auto clickButton = [&](float button) {
        fixture.clickUi({ middle + (button - 2.0f) * 50.0f, bar.position.y + 63.0f });
    };
    clickCell(3);
    CHECK(shown.made() == 3 && heroAt() == 3 && maker.playtest()->board.solved);
    clickCell(1);
    CHECK(shown.made() == 1 && heroAt() == 1 && !maker.playtest()->board.solved);
    clickButton(3);
    play({}, 60);
    CHECK(shown.made() == 2 && heroAt() == 2);
    clickButton(1);
    play({}, 60);
    CHECK(shown.made() == 1 && heroAt() == 1);
    clickButton(4);
    CHECK(shown.made() == 3 && heroAt() == 3);
    clickButton(0);
    CHECK(shown.made() == 0 && heroAt() == 0);
    clickButton(2);
    CHECK(shown.playing());
    play({}, 600);
    CHECK(!shown.playing() && heroAt() == 3 && maker.playtest()->board.solved);

    fixture.frame({});
    CHECK(maker.handleBack());
    CHECK(!maker.playing() && maker.editing());
}

void testSelectorPlaytestRecordsOnlyTheAttachedPuzzle(const FontAtlas& font)
{
    TEST("selector playtest records the attached puzzle from each entry");
    Fixture fixture(font);
    fixture.host.recording = true;
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    const auto saved = store.save("West Exit", { .layers = { { ".." }, { "EC" } } });
    auto& maker = fixture.maker;
    auto& world = maker.session();
    CHECK(world.newOverworldDraft(3, 3));
    constexpr GridPosition3 start { 0, 1, 1 };
    constexpr GridPosition3 selector { 1, 1, 1 };
    world.selectTile(TileType::Player);
    CHECK(world.beginStroke(start, MakerSession::StrokeMode::Brush));
    CHECK(world.endStroke());
    world.selectPuzzleSelectorBrush();
    CHECK(world.beginStroke(selector, MakerSession::StrokeMode::Brush));
    CHECK(world.endStroke());
    CHECK(world.attachSelectorPuzzle(selector, saved.name, saved.id));
    startSolutionPlaytest(fixture);
    if (!maker.playing()) return;

    (void)maker.updatePlaytestGameplay({ .right = { .pressed = true } }, 0.05f);
    for (int i = 0; i < 40 && !maker.tryEnterPlaytestSelector(); ++i)
        (void)maker.updatePlaytestGameplay({}, 0.05f);
    CHECK(maker.playtest()->puzzle.has_value());
    if (!maker.playtest()->puzzle) return;
    (void)maker.updatePlaytestGameplay({ .up = { .pressed = true } }, 0.0625f);
    CHECK(maker.handleBack());
    CHECK(maker.playing() && !maker.playtest()->puzzle);
    CHECK(fixture.host.playtestSolutions.empty());
    const bool reentered = maker.tryEnterPlaytestSelector();
    CHECK(reentered);
    if (!reentered) return;

    const auto frames = playOneStepPuzzle(maker, { .left = { .pressed = true } });
    CHECK(fixture.host.playtestSolutions.size() == 1);
    if (fixture.host.playtestSolutions.size() != 1) return;
    const auto& solve = fixture.host.playtestSolutions.front();
    CHECK(solve.name == saved.name);
    checkPlaytestSolution(solve, store.loadById(saved.id), frames);
    CHECK(maker.handleBack());
    (void)maker.updatePlaytestGameplay({}, 0.1f);
    CHECK(fixture.host.playtestSolutions.size() == 1);
}

void testDecorationPalettePaintAndErase(const FontAtlas& font)
{
    TEST("decorationPalettePaintAndErase");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto palette = MakerView::layout(viewportSize).palette;
    CHECK(maker.focusSearch());
    CHECK(maker.activeTextEdit() != nullptr);
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText("fallen leaves");
    fixture.frame({});
    fixture.clickUi(palette.position + Vec2 { 60.0f, 132.0f });
    CHECK(session.placingTileDecoration());
    CHECK(
        session.editor().tileDecorationBrush().style ==
        TileDecorations::Style::Leaves);
    maker.blurTextFields();

    InputRouter::Frame rotate;
    rotate.makerEditor.rotateTilePressed = true;
    fixture.frame(rotate);
    CHECK(session.editor().tileDecorationBrush().quarterTurns == 1);

    fixture.clickUi(palette.position + Vec2 { palette.size.x - 31.0f, 135.0f });
    CHECK(maker.dialogOpen());
    const auto popup = fixture.variationPanel();
    CHECK(popup.has_value());
    if (!popup) return;
    fixture.clickUi(popup->position + Vec2 { 87, 81 });
    CHECK(
        session.editor().tileDecorationBrush().layout ==
        TileDecorations::Layout::Corner);
    CHECK(session.editor().tileDecorationBrush().quarterTurns == 1);
    fixture.clickUi(popup->position + Vec2 { 228, 148 });
    CHECK(session.editor().tileDecorationBrush().randomVariation);
    fixture.clickUi(popup->position + Vec2 { 132, 148 });
    CHECK(!session.editor().tileDecorationBrush().randomVariation);
    CHECK(session.editor().tileDecorationBrush().variant == 2);
    CHECK(maker.handleBack());
    CHECK(!maker.dialogOpen());
    fixture.frame(rotate);
    CHECK(session.editor().tileDecorationBrush().quarterTurns == 2);

    constexpr GridPosition cell { 2, 2 };
    const TileType before = tileAt(session, { cell.x, cell.y, 1 });
    fixture.click(cell);
    CHECK(session.editor().decorations().size() == 1);
    CHECK(tileAt(session, { cell.x, cell.y, 1 }) == before);
    InputRouter::Frame erase;
    erase.makerEditor.cycleToolPressed = true;
    fixture.frame(erase);
    CHECK(session.tool() == MakerSession::Tool::Erase);
    CHECK(session.placingTileDecoration());
    fixture.click(cell);
    CHECK(session.editor().decorations().empty());
    CHECK(tileAt(session, { cell.x, cell.y, 1 }) == before);
    CHECK(session.undo());
    CHECK(session.editor().decorations().size() == 1);
}

void testUnderwaterDecorationPopupHasNoLayout(const FontAtlas& font)
{
    TEST("underwaterDecorationPopupHasNoLayout");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto palette = MakerView::layout(viewportSize).palette;
    CHECK(maker.focusSearch());
    if (!maker.activeTextEdit()) return;
    maker.activeTextEdit()->setText("giant clams");
    fixture.frame({});
    fixture.clickUi(palette.position + Vec2 { palette.size.x - 31.0f, 135.0f });
    const auto& brush = session.editor().tileDecorationBrush();
    CHECK(session.placingTileDecoration() && brush.style == TileDecorations::Style::GiantClam);
    const auto popup = fixture.variationPanel();
    CHECK(popup.has_value());
    if (!popup) return;
    // The variations stand where another style's layouts would.
    fixture.clickUi(popup->position + Vec2 { 132, 80 });
    CHECK(brush.variant == 2 && brush.layout == TileDecorations::Layout::Edge);
    CHECK(maker.handleBack());
    maker.blurTextFields();

    constexpr GridPosition cell { 2, 2 };
    CHECK(session.setWaterLayer(true));
    fixture.click(cell);
    CHECK(session.editor().decorations().size() == 1);
    if (session.editor().decorations().empty()) return;
    CHECK(session.editor().decorations().front().model == "TileDecorationGiantClam03");
    InputRouter::Frame erase;
    erase.makerEditor.cycleToolPressed = true;
    fixture.frame(erase);
    fixture.click(cell);
    CHECK(session.editor().decorations().empty());
}

void testTileVariationPopupOwnsBoardInput(const FontAtlas& font)
{
    TEST("tileVariationPopupOwnsBoardInput");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    session.selectTile(TileType::Ground);
    InputRouter::Frame rotate;
    rotate.makerEditor.rotateTilePressed = true;
    fixture.frame(rotate);
    CHECK(session.editor().selectedTileQuarterTurns() == 1);
    InputRouter::Frame focus;
    focus.makerBoard.togglePressed = true;
    fixture.frame(focus);
    CHECK(maker.boardCursorFocused());
    const auto layout = MakerView::layout(viewportSize);
    const Vec2 dot = layout.palette.position +
        Vec2 { layout.palette.size.x - 31.0f, 135.0f };
    fixture.clickUi(dot);
    CHECK(maker.dialogOpen());
    CHECK(session.editor().selectedTile() == TileType::Ground);
    const auto popup = fixture.variationPanel();
    CHECK(popup.has_value());
    if (!popup) return;
    const auto revision = session.editRevision();
    InputRouter::Frame activate;
    activate.makerBoard.activatePressed = true;
    fixture.frame(activate);
    CHECK(session.editRevision() == revision);
    fixture.frame(rotate);
    CHECK(maker.dialogOpen());
    CHECK(session.editor().selectedTileQuarterTurns() == 2);
    fixture.clickUi(popup->position + Vec2 { 187, 195 });
    CHECK(session.editor().selectedTile() == TileType::GroundRock04);
    fixture.clickUi(popup->position + Vec2 { 137, 195 });
    CHECK(session.editor().selectedTile() == TileType::GroundRock03);
    CHECK(session.editor().selectedTileQuarterTurns() == 2);
    fixture.clickUi(popup->position + Vec2 { 187, 195 });
    CHECK(session.editor().selectedTile() == TileType::GroundRock04);
    CHECK(session.editor().selectedTileQuarterTurns() == 2);
    fixture.clickUi(popup->position + Vec2 { 137, 295 });
    CHECK(session.randomTileVariation());
    CHECK(session.editor().selectedTileQuarterTurns() == 2);
    fixture.clickUi(popup->position + Vec2 { 187, 195 });
    CHECK(!session.randomTileVariation());
    CHECK(maker.handleBack());
    CHECK(!maker.dialogOpen() && maker.boardCursorFocused());
    CHECK(maker.handleBack());
    CHECK(!maker.boardCursorFocused());

    fixture.clickUi(dot);
    CHECK(maker.dialogOpen());
    // Dismissing on the board owns the entire gesture, including release.
    fixture.clickUi(fixture.scene().position + fixture.scene().size * 0.9f);
    CHECK(!maker.dialogOpen());
    CHECK(session.editRevision() == revision);
    fixture.click({ 8, 6 });
    CHECK(tileAt(session, { 8, 6, 1 }) == TileType::GroundRock04);
    CHECK(session.editor().tileRotationQuarterTurns({ 8, 6, 1 }) == 2);
}

void testRockIsChosenInTheTileMenu(const FontAtlas& font)
{
    TEST("rockIsChosenInTheTileMenu");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    session.selectTile(TileType::Ground);
    fixture.frame({});
    const auto layout = MakerView::layout(viewportSize);
    const Vec2 dot = layout.palette.position + Vec2 { layout.palette.size.x - 31.0f, 135.0f };
    fixture.clickUi(dot);
    const auto panel = [&] { return fixture.variationPanel().value_or(UiRect {}).position; };
    fixture.clickUi(panel() + Vec2 { 137, 81 });
    CHECK(session.editor().selectedGroundRock().body == GroundBodySet::Crags);
    CHECK(session.editor().selectedTile() == TileType::Ground && maker.dialogOpen());
    // The third tint, slate, then the button below the tints.
    fixture.clickUi(panel() + Vec2 { 116, 146 });
    CHECK((session.editor().selectedGroundRock() == GroundRock { GroundBodySet::Crags, groundRockColors[2].color }));
    CHECK(session.editor().groundPaint().empty());
    fixture.clickUi(panel() + Vec2 { 137, 228 });
    CHECK(session.editor().groundRockAt({ 0, 0, 0 }).sameLook(session.editor().selectedGroundRock()));
    CHECK(session.undo());
    CHECK(session.editor().groundPaint().empty());
    // Mixing a tint takes the menu's place, and leaving it keeps the tint.
    fixture.clickUi(panel() + Vec2 { 200, 186 });
    CHECK(maker.dialogOpen() && !maker.variationMenuOpen());
    CHECK(maker.handleBack());
    fixture.frame({});
    CHECK(!maker.dialogOpen());
    CHECK(session.editor().selectedGroundRock().color == groundRockColors[2].color);
}

void testConnectButtonPistonsDisconnectAndDeselectThroughNativeControls(const FontAtlas& font)
{
    TEST("native Connect controls disconnect a button from all pistons or one piston independently");
    using Kind = PuzzleEditor::LinkEndpointKind;
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto& editor = session.editor();
    CHECK(session.newDraft(12, 8));
    constexpr GridPosition3 button { 2, 4, 1 }, first { 6, 4, 1 }, second { 9, 4, 1 };
    const auto paint = [&](GridPosition3 cell, TileType tile) {
        session.selectTile(tile);
        fixture.click({ cell.x, cell.y });
    };
    paint(button, TileType::ButtonNorth);
    paint(first, TileType::PistonEast);
    paint(second, TileType::PistonEast);
    session.setTool(MakerSession::Tool::Connect);
    fixture.frame({});
    for (const auto piston : { first, second }) {
        fixture.click({ piston.x, piston.y });
        fixture.click({ button.x, button.y });
    }
    CHECK(editor.linkSourcesForDevice(first) == std::vector<GridPosition3> { button });
    CHECK(editor.linkSourcesForDevice(second) == std::vector<GridPosition3> { button });
    const auto connected = editor.documentDefinition();
    // Clicking an existing connection selects that endpoint, so the button
    // can be inspected after adding it as a source to several pistons.
    fixture.click({ button.x, button.y });
    CHECK(session.selectedLinkEndpoint() == PuzzleEditor::LinkEndpoint({ button, Kind::Source }));
    auto controls = connectInspectorButtons(fixture);
    CHECK(controls.size() == 5); // New, Rename, Color, Disconnect, Deselect.
    if (controls.size() != 5) return;
    fixture.clickUi(controls[3].position + controls[3].size * 0.5f);
    CHECK(editor.linkSourcesForDevice(first).empty());
    CHECK(editor.linkSourcesForDevice(second).empty());
    CHECK(session.selectedLinkEndpoint() == PuzzleEditor::LinkEndpoint({ button, Kind::Source }));
    fixture.frame({});
    CHECK(editor.devicesDrivenBy(button).empty());
    CHECK(session.undo());
    CHECK(editor.documentDefinition() == connected);
    fixture.frame({});

    fixture.click({ first.x, first.y });
    CHECK(session.selectedLinkEndpoint() == PuzzleEditor::LinkEndpoint({ first, Kind::Device }));
    controls = connectInspectorButtons(fixture);
    CHECK(controls.size() == 5);
    if (controls.size() != 5) return;
    fixture.clickUi(controls[3].position + controls[3].size * 0.5f);
    CHECK(editor.linkSourcesForDevice(first).empty());
    CHECK(editor.linkSourcesForDevice(second) == std::vector<GridPosition3> { button });
    fixture.frame({});
    CHECK(editor.linkSourcesForDevice(first).empty());
    CHECK(session.undo());
    CHECK(editor.documentDefinition() == connected);
    fixture.frame({});
    controls = connectInspectorButtons(fixture);
    CHECK(controls.size() == 5);
    if (controls.size() != 5) return;
    const auto revision = session.editRevision();
    fixture.clickUi(controls[4].position + controls[4].size * 0.5f);
    CHECK(!session.selectedLinkEndpoint());
    CHECK(editor.documentDefinition() == connected && session.editRevision() == revision);
    fixture.frame({});
    CHECK(!session.selectedLinkEndpoint());
    fixture.rightClick({ first.x, first.y });
    CHECK(session.tileProperties() && session.tileProperties()->cell == first);
    CHECK(!session.selectedLinkEndpoint());
}

void testConnectInspectorCommandsConsumeSimultaneousBoardActivation(const FontAtlas& font)
{
    TEST("Disconnect and Deselect consume their frame before the board cursor can reconnect or reselect");
    Fixture fixture(font);
    auto& session = fixture.maker.session();
    CHECK(session.newDraft(10, 8));
    constexpr GridPosition3 button { 2, 4, 1 }, piston { 6, 4, 1 };
    session.selectTile(TileType::ButtonNorth);
    fixture.click({ button.x, button.y });
    session.selectTile(TileType::PistonEast);
    fixture.click({ piston.x, piston.y });
    session.setTool(MakerSession::Tool::Connect);
    fixture.frame({});
    fixture.click({ piston.x, piston.y });
    fixture.click({ button.x, button.y });
    InputRouter::Frame focusBoard;
    focusBoard.makerBoard.togglePressed = true;
    fixture.frame(focusBoard, { .position = FakeHost::cellCenter(fixture.scene(), { button.x, button.y }) });
    fixture.frame({});
    CHECK(fixture.maker.boardCursorFocused());
    const auto clickWithBoardActivation = [&](UiRect bounds) {
        const auto point = bounds.position + bounds.size * 0.5f;
        fixture.frame({}, { .position = point, .down = true, .pressedAt = point });
        InputRouter::Frame release;
        release.makerBoard.activatePressed = true;
        fixture.frame(release, { .position = point, .releasedAt = point });
        fixture.frame({}, { .position = point });
    };
    auto controls = connectInspectorButtons(fixture);
    CHECK(controls.size() == 5);
    if (controls.size() != 5) return;
    clickWithBoardActivation(controls[3]);
    CHECK(session.editor().linkSourcesForDevice(piston).empty());
    CHECK(session.undo());
    fixture.frame({});
    controls = connectInspectorButtons(fixture);
    CHECK(controls.size() == 5);
    if (controls.size() != 5) return;
    clickWithBoardActivation(controls[4]);
    CHECK(!session.selectedLinkEndpoint());
    CHECK(session.editor().linkSourcesForDevice(piston) == std::vector<GridPosition3> { button });
}

void testConnectRedEmitterColorsGatesInEitherOrder(const FontAtlas& font)
{
    TEST("connectRedEmitterColorsGatesInEitherOrder");
    using Kind = PuzzleEditor::LinkEndpointKind;
    Fixture fixture(font);
    auto& session = fixture.maker.session();
    auto& editor = session.editor();
    const GridPosition3 emitter { 4, 4, 1 }, first { 6, 4, 1 }, second { 8, 4, 1 };
    const auto paint = [&](GridPosition3 cell, TileType tile) {
        session.selectTile(tile);
        CHECK(session.beginStroke({ cell.x, cell.y }));
        CHECK(session.endStroke());
    };
    paint(emitter, TileType::PressurePlate);
    paint(emitter, TileType::BeamEmitterRedEast);
    paint(first, TileType::Gate);
    paint(second, TileType::Gate);
    session.setTool(MakerSession::Tool::Connect);
    fixture.frame({});
    fixture.click({ emitter.x, emitter.y });
    CHECK(session.selectedLinkEndpoint() == PuzzleEditor::LinkEndpoint({ emitter, Kind::GateColor }));
    fixture.click({ first.x, first.y });
    const Vec3 red = config::beamLightColor(BeamColor::Red);
    CHECK(editor.linkEndpointColor({ first, Kind::Device }) == red);
    CHECK(editor.linkSourcesForDevice(first).empty());
    CHECK(session.selectedLinkEndpoint() == PuzzleEditor::LinkEndpoint({ emitter, Kind::GateColor }));
    CHECK(session.undo());
    CHECK(editor.linkEndpointColor({ first, Kind::Device }) != red);
    CHECK(session.redo());
    CHECK(editor.linkEndpointColor({ first, Kind::Device }) == red);
    session.clearLinkSelection();
    fixture.click({ second.x, second.y });
    CHECK(session.selectedLinkEndpoint() == PuzzleEditor::LinkEndpoint({ second, Kind::Device }));
    fixture.click({ emitter.x, emitter.y });
    CHECK(editor.linkEndpointColor({ second, Kind::Device }) == red);
    CHECK(editor.linkSourcesForDevice(second).empty());
    CHECK(editor.objectLinks().empty());
    CHECK(!fixture.maker.dialogOpen());
}

void testDecorationGhostDoesNotPreviewTerrainDeletion(const FontAtlas& font)
{
    TEST("decorationGhostDoesNotPreviewTerrainDeletion");
    Fixture fixture(font);
    fixture.manifest = AssetManifest::loadFromFile(
        fs::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    auto& maker = fixture.maker;
    auto& session = maker.session();
    session.selectTileDecoration({ .style = TileDecorations::Style::Leaves });
    const Vec2 position = FakeHost::cellCenter(fixture.scene(), { 2, 2 });
    fixture.frame({}, { .position = position });
    FrameArena arena("decoration preview test frame", 32U * 1024U * 1024U);
    const auto model = fixture.manifest.findModelIdByName(
        TileDecorations::modelName(session.editor().tileDecorationBrush()));
    CHECK(model.has_value());
    if (!model) return;
    const auto paintedFrame = maker.buildEditFrame({}, arena, {});
    CHECK(std::ranges::count_if(paintedFrame.tiles, [&](const auto& tile) {
              return tile.isEditorPreview && tile.model == *model;
          }) == 1);

    InputRouter::Frame deleting;
    deleting.makerEditor.deleting = true;
    fixture.frame(deleting, { .position = position });
    const auto shortcutEraseFrame = maker.buildEditFrame(deleting, arena, {});
    CHECK(std::ranges::none_of(shortcutEraseFrame.tiles, [](const auto& tile) {
        return tile.isEditorPreview;
    }));
    session.setTool(MakerSession::Tool::Erase);
    fixture.frame({}, { .position = position });
    const auto eraseFrame = maker.buildEditFrame({}, arena, {});
    CHECK(std::ranges::none_of(eraseFrame.tiles, [](const auto& tile) {
        return tile.isEditorPreview;
    }));
}

void testEditFrameShowsTheBoardBeingEdited(const FontAtlas& font)
{
    TEST("editFrameShowsTheBoardBeingEdited");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    FrameArena arena("maker controller test frame", 32U * 1024U * 1024U);
    GroundGeometryCache groundGeometry;
    const MakerEditFrameEnvironment environment {
        .selectorState =
            [](PuzzleId) { return PuzzleSelectorViewState {}; },
        .groundGeometryCache = &groundGeometry,
    };
    const RenderFrameData frame = maker.buildEditFrame({}, arena, environment);
    const auto& editor = maker.session().editor();
    CHECK(frame.boardWidth == editor.documentWidth());
    CHECK(frame.boardHeight == editor.documentHeight());
    // A puzzle is framed with a one-cell margin around the board.
    CHECK(frame.cameraExtent.has_value());
    if (frame.cameraExtent) {
        CHECK(
            frame.cameraExtent->originX == -1 &&
            frame.cameraExtent->originY == -1);
        CHECK(frame.cameraExtent->width == editor.documentWidth() + 2);
        CHECK(frame.cameraExtent->height == editor.documentHeight() + 2);
    }
}

void testResizePanelChangesTheChosenSides(const FontAtlas& font)
{
    TEST("resizePanelChangesTheChosenSides");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto& editor = session.editor();
    const auto width = editor.documentWidth();
    const auto height = editor.documentHeight();
    session.selectTile(TileType::Rock);
    CHECK(session.beginStroke({ 0, 1 }) && session.endStroke());
    const auto original = editor.documentDefinition();
    const auto rockAt = [&](int x, int y) {
        return editor.documentLayers()[1][static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] ==
            tileTypeToChar(TileType::Rock);
    };
    CHECK(rockAt(0, 1));

    const auto layout = MakerView::layout(viewportSize);
    const Vec2 resizeButton = toolbarButton(font, MakerCommand::ResizeBoard);
    // Spots in the panel, from the left or (when negative) the right of it.
    const auto panel = [&](float x, float y, float panelHeight = 400.0f) {
        const float scale =
            std::min({ layout.scale, layout.palette.size.x / 190.0f, layout.palette.size.y / panelHeight });
        fixture.clickUi(layout.palette.position +
            Vec2 { x < 0.0f ? layout.palette.size.x + x * scale : x * scale, y * scale });
    };
    const auto left = [&] { panel(30.0f, 138.0f); };
    const auto widthLess = [&] { panel(-104.0f, 78.0f); };
    const auto widthMore = [&] { panel(-28.0f, 78.0f); };
    const auto resize = [&] { panel(-40.0f, 363.0f); };
    FrameArena arena("maker controller resize frame", 32U * 1024U * 1024U);
    const auto previewsFrom = [&] {
        arena.reset();
        const auto frame = maker.buildEditFrame({}, arena, {});
        return frame.cameraExtent ? frame.cameraExtent->originX : 0;
    };

    fixture.clickUi(resizeButton);
    CHECK(maker.dialogOpen() && previewsFrom() == -1);
    left();
    widthMore();
    CHECK(previewsFrom() == -2 && editor.documentWidth() == width);
    resize();
    CHECK(!maker.dialogOpen());
    CHECK(editor.documentWidth() == width + 1 && editor.documentHeight() == height);
    CHECK(rockAt(1, 1) && !rockAt(0, 1));

    // Taking two columns from the left takes the rock too, so it asks first.
    fixture.clickUi(resizeButton);
    left();
    widthLess();
    widthLess();
    resize();
    CHECK(maker.dialogOpen() && editor.documentWidth() == width + 1);
    panel(-40.0f, 263.0f, 300.0f);
    CHECK(!maker.dialogOpen() && editor.documentWidth() == width - 1);
    CHECK(!rockAt(0, 1));
    CHECK(session.undo() && session.undo());
    CHECK(editor.documentDefinition() == original);
}

void testZoomFramesTheBoard(const FontAtlas& font)
{
    TEST("zoomFramesTheBoard");
    Fixture fixture(font);
    auto& maker = fixture.maker;
    auto& session = maker.session();
    const auto& editor = session.editor();
    FrameArena arena("maker controller zoom frame", 32U * 1024U * 1024U);
    const auto framed = [&] {
        arena.reset();
        const auto frame = maker.buildEditFrame({}, arena, {});
        CHECK(frame.cameraExtent.has_value());
        return frame.cameraExtent.value_or(RenderFrameData::CameraExtent {});
    };
    const auto shows = [&](const BoardZoom& zoom) {
        const auto extent = framed();
        return extent.originX == zoom.cell.x && extent.originY == zoom.cell.y && extent.originZ == zoom.cell.z &&
            extent.width == zoom.width && extent.height == zoom.height && extent.depth == zoom.depth &&
            std::abs(extent.scale - zoom.scale) < 0.0001f;
    };
    const auto layout = MakerView::layout(viewportSize);
    const Vec2 cameraButton = toolbarButton(font, MakerCommand::Camera);
    const auto openCamera = [&] {
        fixture.clickUi(cameraButton);
        CHECK(maker.dialogOpen());
    };
    // Rows of the camera panel, from its top left corner.
    const auto panel = [&](Vec2 position) {
        const float scale = std::min({ layout.scale, layout.palette.size.x / 190.0f, layout.palette.size.y / 481.0f });
        const float width = layout.palette.size.x - 24.0f * scale;
        fixture.clickUi(layout.palette.position +
            Vec2 { 12.0f * scale + position.x * width, position.y * scale });
    };
    constexpr Vec2 more { 0.96f, 231.0f };
    constexpr Vec2 automatic { 0.25f, 266.0f };
    constexpr Vec2 fixed { 0.75f, 266.0f };
    constexpr Vec2 fitSelection { 0.5f, 300.0f };
    constexpr Vec2 detach { 0.25f, 346.0f };
    constexpr Vec2 cancel { 0.25f, 455.0f };
    constexpr Vec2 apply { 0.75f, 455.0f };
    const BoardZoom board = editor.automaticZoom();

    // The panel shows what players see before anything is set.
    openCamera();
    CHECK(shows(board));
    panel(fixed);
    CHECK(shows(board) && !editor.zoom());
    panel(more);
    auto wider = board;
    wider.setFramedTiles(board.framedTiles() + 1.0f);
    CHECK(shows(wider) && !editor.zoom());
    panel(cancel);
    CHECK(!maker.dialogOpen() && !editor.zoom());

    // The camera comes loose while the panel, a dialog itself, is open.
    const auto detached = [&] {
        arena.reset();
        return maker.buildEditFrame({}, arena, {}).cameraOverride.has_value();
    };
    openCamera();
    CHECK(!detached());
    panel(detach);
    CHECK(maker.dialogOpen() && detached());
    panel(detach);
    CHECK(!detached());
    panel(cancel);
    CHECK(!maker.dialogOpen());
    openCamera();
    panel(more);
    panel(apply);
    CHECK(!maker.dialogOpen() && editor.zoom() == wider);
    CHECK(shows(wider));
    // A bigger board stays framed as it was, and Frame Board comes back here.
    CHECK(session.resizeDraft(editor.documentWidth() + 4, editor.documentHeight() + 4));
    CHECK(shows(wider));
    CHECK(editor.automaticZoom().width == board.width + 4);
    const auto moved = [&] {
        arena.reset();
        return maker.buildEditFrame({}, arena, {}).viewportCamera.has_value();
    };
    InputRouter::Frame wheel;
    wheel.pointer.wheel.y = -2.0f;
    fixture.frame(wheel, {}, fixture.scene().position + fixture.scene().size * 0.5f);
    CHECK(moved());
    InputRouter::Frame frameBoard;
    frameBoard.makerFrameSelectionPressed = true;
    fixture.frame(frameBoard);
    CHECK(!moved() && shows(wider));

    // An area selected beforehand can be framed, on every layer.
    session.setTool(MakerSession::Tool::SelectArea);
    CHECK(session.selectArea({ 1, 1, 1 }, { 3, 2, 1 }));
    openCamera();
    panel(fitSelection);
    panel(apply);
    CHECK((editor.zoom() == BoardZoom { .cell = { 1, 1, 0 }, .width = 3, .height = 2, .depth = board.depth }));
    openCamera();
    panel(automatic);
    panel(apply);
    CHECK(!editor.zoom());
    CHECK(session.undo() && editor.zoom());
}

void testViewportPanLimit()
{
    TEST("viewportPanLimit");
    using Footprint = MakerViewportCamera::Footprint;
    // The inner rectangle of this viewport runs from (220, 110) to (980, 490).
    const UiRect viewport { { 100.0f, 50.0f }, { 1000.0f, 500.0f } };
    const Footprint board { Vec2 { 300.0f, 200.0f },
                            Vec2 { 700.0f, 200.0f },
                            Vec2 { 700.0f, 400.0f },
                            Vec2 { 300.0f, 400.0f } };
    const auto limit = [&](Vec2 delta) {
        return MakerViewportCamera::limitPan(delta, board, viewport);
    };
    const auto same = [](Vec2 left, Vec2 right) {
        return std::abs(left.x - right.x) < 0.01f &&
            std::abs(left.y - right.y) < 0.01f;
    };
    // A pan that leaves the board reaching the inner rectangle is not
    // touched.
    CHECK(same(limit({ 150.0f, -80.0f }), { 150.0f, -80.0f }));
    CHECK(same(limit({}), {}));
    // Past that, the board stops with its edge on the inner rectangle.
    CHECK(same(limit({ -5000.0f, 0.0f }), { 220.0f - 700.0f, 0.0f }));
    CHECK(same(limit({ 5000.0f, 0.0f }), { 980.0f - 300.0f, 0.0f }));
    CHECK(same(limit({ 0.0f, -5000.0f }), { 0.0f, 110.0f - 400.0f }));
    CHECK(same(limit({ 0.0f, 5000.0f }), { 0.0f, 490.0f - 200.0f }));
    CHECK(same(
        limit({ -5000.0f, -5000.0f }), { 220.0f - 700.0f, 110.0f - 400.0f }));
    // A board that is already out of reach comes back on the next gesture.
    Footprint lost = board;
    for (Vec2& corner : lost)
        corner.x -= 1200.0f;
    CHECK(same(
        MakerViewportCamera::limitPan({ -10.0f, 0.0f }, lost, viewport),
        { 220.0f + 500.0f, 0.0f }));

    // A board seen at an angle is a diamond, and the corners of its bounding
    // box are empty. Dragged up and to the left, it must stop with its lower
    // right edge on the corner of the inner rectangle, not with only an empty
    // corner of the box in view.
    const Footprint diamond { Vec2 { 300.0f, 300.0f },
                              Vec2 { 500.0f, 100.0f },
                              Vec2 { 700.0f, 300.0f },
                              Vec2 { 500.0f, 500.0f } };
    const Vec2 limited = MakerViewportCamera::limitPan(
        { -5000.0f, -5000.0f }, diamond, viewport);
    // The edge from (700, 300) to (500, 500) is x + y = 1000, and the corner
    // it has to reach is (220, 110).
    CHECK(std::abs(1000.0f + limited.x + limited.y - 330.0f) < 0.01f);
    // The shortest way back to that corner is square to the edge.
    CHECK(std::abs(limited.x - limited.y) < 0.01f);
    // The bounding box alone would have stopped 100 px later on each axis.
    CHECK(same(limited, { 220.0f - 700.0f + 145.0f, 110.0f - 500.0f + 55.0f }));

    // A footprint that is not finite limits nothing.
    Footprint broken = board;
    broken[2].x = std::numeric_limits<float>::quiet_NaN();
    CHECK(
        MakerViewportCamera::limitPan({ -5000.0f, 0.0f }, broken, viewport).x ==
        -5000.0f);

    // zoom() reports what it did, so a caller can tell where things went.
    MakerViewportCamera camera;
    CHECK(
        std::abs(camera.zoom(1.0f, { 600.0f, 300.0f }, viewport) - 1.2f) <
        0.0001f);
    CHECK(camera.zoom(100.0f, { 600.0f, 300.0f }, viewport) > 1.0f);
    CHECK(camera.zoom(1.0f, { 600.0f, 300.0f }, viewport) == 1.0f);
}

void testPanningAndZoomingKeepTheBoardOnScreen(const FontAtlas& font)
{
    TEST("panningAndZoomingKeepTheBoardOnScreen");
    FrameArena arena("maker controller test frame", 32U * 1024U * 1024U);
    GroundGeometryCache groundGeometry;
    const MakerEditFrameEnvironment environment {
        .selectorState =
            [](PuzzleId) { return PuzzleSelectorViewState {}; },
        .groundGeometryCache = &groundGeometry,
    };
    // FakeHost draws the board from the scene's top-left corner at 24 px a
    // cell, whatever the camera does, so each test makes one gesture and reads
    // where the camera would put the board's far corner.
    const auto farCorner = [](const Fixture& fixture) {
        const auto& editor = fixture.maker.session().editor();
        return fixture.scene().position +
            Vec2 { static_cast<float>(editor.documentWidth()),
                   static_cast<float>(editor.documentHeight()) } *
            FakeHost::cellSize;
    };
    const auto afterCamera =
        [](const RenderFrameData& frame, UiRect scene, Vec2 pixel) {
            const auto camera = frame.viewportCamera.value_or(
                RenderFrameData::ViewportCameraTransform {});
            const Vec2 clip {
                2.0f * (pixel.x - scene.position.x) / scene.size.x - 1.0f,
                1.0f - 2.0f * (pixel.y - scene.position.y) / scene.size.y
            };
            const Vec2 moved = clip * camera.zoom + camera.clipOffset;
            return scene.position +
                Vec2 { (moved.x + 1.0f) * 0.5f * scene.size.x,
                       (1.0f - moved.y) * 0.5f * scene.size.y };
        };
    const auto near = [](float left, float right) {
        return std::abs(left - right) < 0.05f;
    };

    {
        Fixture fixture(font);
        auto& maker = fixture.maker;
        (void)maker.buildEditFrame({}, arena, environment);
        const UiRect scene = fixture.scene();
        const Vec2 inset = scene.size * MakerViewportCamera::keepInViewFraction;
        // A middle-button drag from the bottom-right of the scene to its
        // top-left corner: far more than the board is wide or tall.
        const Vec2 start = scene.position + scene.size * 0.95f;
        const Vec2 end = scene.position + scene.size * 0.02f;
        InputRouter::Frame press;
        press.pointer.position = start;
        press.pointer.middleDown = true;
        press.pointer.middlePressedAt = start;
        fixture.frame(press, { .position = start });
        InputRouter::Frame drag;
        drag.pointer.position = end;
        drag.pointer.middleDown = true;
        fixture.frame(drag, { .position = end });
        InputRouter::Frame release;
        release.pointer.position = end;
        release.pointer.middleReleasedAt = end;
        fixture.frame(release, { .position = end });

        const RenderFrameData frame =
            maker.buildEditFrame({}, arena, environment);
        CHECK(frame.viewportCamera.has_value());
        const Vec2 corner = afterCamera(frame, scene, farCorner(fixture));
        // Unlimited, the corner would be far outside the top-left corner.
        CHECK(near(corner.x, scene.position.x + inset.x));
        CHECK(near(corner.y, scene.position.y + inset.y));
    }
    {
        Fixture fixture(font);
        auto& maker = fixture.maker;
        (void)maker.buildEditFrame({}, arena, environment);
        const UiRect scene = fixture.scene();
        const Vec2 inset = scene.size * MakerViewportCamera::keepInViewFraction;
        // Zooming all the way in on empty space at the far side of the scene
        // pushes the board away from the pointer and off the screen.
        const Vec2 pointer = scene.position + scene.size * 0.95f;
        InputRouter::Frame wheel;
        wheel.pointer.position = pointer;
        wheel.pointer.wheel = { 0.0f, 100.0f };
        wheel.pointer.wheelPosition = pointer;
        fixture.frame(wheel, { .position = pointer }, pointer);

        const RenderFrameData frame =
            maker.buildEditFrame({}, arena, environment);
        CHECK(frame.viewportCamera.has_value());
        CHECK(frame.viewportCamera && frame.viewportCamera->zoom == 8.0f);
        const Vec2 corner = afterCamera(frame, scene, farCorner(fixture));
        CHECK(near(corner.x, scene.position.x + inset.x));
        CHECK(near(corner.y, scene.position.y + inset.y));
    }
}

} // namespace

int main()
{
    const auto font = sokoban::FontAtlas::loadDefault(
        std::filesystem::path(SOKOBAN_TEST_ASSET_DIR));
    testOpeningCreatesAnEditableSession(font);
    testWorkspaceScale(font);
    testMakerRestoresTheGameOverlayStyle(font);
    testMakerOptions(font);
    testCompactWorkspaceScale(font);
    testFullOverworldFraming(font);
    testScreenBoundariesAreAnOverworldViewSetting(font);
    testDebugViewTogglesEditorOverlays(font);
    testPointerPaintsThePickedCell(font);
    testGroundBrushKeysAndTools(font);
    testGroundPaintThroughMaker(font);
    testRightClickProperties(font);
    testPlaceElevatorStopsOnTheBoard(font);
    testMeshAndLightThroughMaker(font);
    testEditPlacedFenceThroughMaker(font);
    testBulkVariationsThroughPalette(font);
    testLevelAndTilePropertiesStaySeparate(font);
    testBoardLightingFromLevel(font);
    testLevelSlidersRecordOneEdit(font);
    testLevelTypeFromLevel(font);
    testNamedMoodEditor(font);
    testLinkedMoodTracksLibrary(font);
    testEditsReachTheRecoveryJournal(font);
    testEditSoundsCommitOncePerStroke(font);
    testSaveLoadAndFailureSounds(font);
    testLoadFiltersPuzzlesByTile(font);
    testLoadKeepsItsScrollOffset(font);
    testDoubleClickLoadConfirmsUnsavedEdits(font);
    testTileUsageLoadsAPuzzle(font);
    testOfficialSourcePublishConfirmation(font);
    testRecoverSharedPuzzleThroughMaker(font);
    testRecoverOverworldScreenThroughMap(font);
    testRepositoryScreenRecoveryCanRetry(font);
    testCampaignAuthoringKeepsBothWorkspaces(font);
    testPlaytestPanelAndBackSounds(font);
    testBackUnwindsOneLevelAtATime(font);
    testPuzzleLecternAndWardrobeThroughMaker(font);
    testBoardCursorMovesAndUsesTheTool(font);
    testTestPlayBorrowsTheHostAndReturns(font);
    testPuzzlePlaytestRecordsTheEditedDefinition(font);
    testPlaySolutionShowsTheRecordedSolve(font);
    testSelectorPlaytestRecordsOnlyTheAttachedPuzzle(font);
    testEditFrameShowsTheBoardBeingEdited(font);
    testResizePanelChangesTheChosenSides(font);
    testZoomFramesTheBoard(font);
    testDecorationPalettePaintAndErase(font);
    testUnderwaterDecorationPopupHasNoLayout(font);
    testTileVariationPopupOwnsBoardInput(font);
    testRockIsChosenInTheTileMenu(font);
    testConnectRedEmitterColorsGatesInEitherOrder(font);
    testConnectButtonPistonsDisconnectAndDeselectThroughNativeControls(font);
    testConnectInspectorCommandsConsumeSimultaneousBoardActivation(font);
    testDecorationGhostDoesNotPreviewTerrainDeletion(font);
    testViewportPanLimit();
    testPanningAndZoomingKeepTheBoardOnScreen(font);
    std::cout << "MakerControllerTests: " << checks - failures << " of "
              << checks << " checks passed\n";
    return failures != 0 ? 1 : 0;
}
