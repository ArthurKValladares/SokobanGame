#include "MakerTestFixture.hpp"

#include "engine/AllocationTracker.hpp"

#include <chrono>
#include <thread>

// Holds the Maker's frames to no heap allocation once they are warm: the
// workspace a player edits in, drawn and built the way Application does it.
// A failure prints the call stacks that allocated.

namespace {

void checkFrames(const char* name, Fixture& fixture, const InputRouter::Frame& input = {},
    UiPointerInput pointer = {})
{
    static FrameArena arena("maker frame allocations", renderFrameArenaBytes());
    static GroundGeometryCache geometry;
    const auto run = [&] {
        fixture.frame(input, pointer);
        if (fixture.maker.playing()) return;
        arena.reset();
        const auto frame = fixture.maker.buildEditFrame(input, arena, { .groundGeometryCache = &geometry });
        CHECK(frame.tiles.arenaBacked());
        CHECK(!arena.exhausted());
        CHECK(!fixture.ui.frameArena().exhausted());
    };
    for (int index = 0; index < 8; ++index) run();
    allocationTracker::reset();
    for (std::uint64_t index = 1; index <= 32; ++index) {
        allocationTracker::beginFrame(index);
        run();
        allocationTracker::endFrame();
    }
    const auto totals = allocationTracker::totals();
    std::cout << name << " count=" << totals.count << " bytes=" << totals.bytes << '\n';
    CHECK_MESSAGE(totals.count == 0, name);
    if (totals.count != 0) allocationTracker::writeReport(stdout);
}

void paint(MakerSession& session, GridPosition cell, TileType tile)
{
    session.selectTile(tile);
    CHECK(session.beginStroke(cell));
    CHECK(session.endStroke());
}

void furnish(MakerSession& session)
{
    paint(session, { 2, 2 }, TileType::PressurePlate);
    paint(session, { 4, 2 }, TileType::Gate);
    paint(session, { 6, 2 }, TileType::TurretEast);
    paint(session, { 2, 4 }, TileType::Wall);
    paint(session, { 4, 4 }, TileType::Rock);
    paint(session, { 2, 6 }, TileType::BeamEmitterRedEast);
}

void testPuzzleWorkspace(const FontAtlas& font)
{
    Fixture fixture(font);
    fixture.manifest = AssetManifest::loadFromFile(fs::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    auto& session = fixture.maker.session();
    furnish(session);
    const Vec2 overBoard = FakeHost::cellCenter(fixture.scene(), { 5, 5 });
    const auto tool = [&](MakerCommand command) { fixture.clickUi(toolbarButton(font, command)); };

    session.selectTile(TileType::Wall);
    checkFrames("maker_paint", fixture);
    checkFrames("maker_paint_hover", fixture, {}, { .position = overBoard });
    session.selectTileDecoration({ .style = TileDecorations::Style::Leaves });
    checkFrames("maker_tile_decoration_hover", fixture, {}, { .position = overBoard });
    session.selectTile(TileType::Wall);

    session.setTool(MakerSession::Tool::Connect);
    checkFrames("maker_connect", fixture);
    fixture.click({ 2, 2 });
    CHECK(session.selectedLinkEndpoint().has_value());
    checkFrames("maker_connect_selected", fixture, {}, { .position = FakeHost::cellCenter(fixture.scene(), { 4, 2 }) });
    session.clearLinkSelection();
    session.setTool(MakerSession::Tool::Paint);

    fixture.maker.session().setTool(MakerSession::Tool::SelectArea);
    checkFrames("maker_select_area", fixture, {}, { .position = overBoard });
    session.setTool(MakerSession::Tool::Paint);

    fixture.rightClick({ 4, 2 });
    CHECK(session.tileProperties().has_value());
    checkFrames("maker_tile_properties", fixture);
    fixture.rightClick({ 2, 4 });
    checkFrames("maker_wall_properties", fixture);

    // The four tabs of the side panel.
    const auto panel = MakerView::layout(viewportSize).palette;
    std::vector<MakerCommand> tabs { MakerCommand::ShowLayers, MakerCommand::ShowLevelProperties,
        MakerCommand::ShowProblems, MakerCommand::ShowPalette };
    for (const auto tab : tabs) {
        UiContext ui(font);
        MakerView view;
        bool found = false;
        for (float y = 4.0f; y < panel.size.y && !found; y += 10.0f) {
            for (float x = 8.0f; x < panel.size.x && !found; x += 12.0f) {
                const Vec2 position = panel.position + Vec2 { x, y };
                ui.beginFrame(viewportSize, { .position = position, .pressedAt = position, .releasedAt = position });
                found = view.draw(ui, MakerView::layout(viewportSize), {}).command == tab;
                ui.endFrame();
                if (found) fixture.clickUi(position);
            }
        }
        if (!found) fixture.clickUi(toolbarButton(font, tab));
        const std::string name = "maker_tab_" + std::to_string(static_cast<int>(tab));
        checkFrames(name.c_str(), fixture);
        if (tab == MakerCommand::ShowLevelProperties) {
            // With weather the panel has its four sliders as well.
            CHECK(session.setWeather(BoardWeather::standard(WeatherKind::Rain)));
            checkFrames("maker_level_weather", fixture);
            CHECK(session.undo());
        }
        if (tab != MakerCommand::ShowProblems) continue;
        // The panel keeps its list while the board stays the same, and follows
        // it when it does not.
        const auto drawn = [&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            fixture.frame({});
            return fixture.ui.drawData().commands.size();
        };
        const auto before = drawn();
        CHECK(drawn() == before);
        paint(session, { 7, 7 }, TileType::LeverNorth);
        const auto withProblem = drawn();
        CHECK(session.undo());
        const auto undone = drawn();
        CHECK(withProblem > before);
        CHECK(undone < withProblem);
        // The board is back; only Redo in the toolbar is drawn differently.
        CHECK(session.redo());
        CHECK(drawn() == withProblem);
        CHECK(session.undo());
        CHECK(drawn() == undone);
    }

    for (const auto command : { MakerCommand::ResizeBoard, MakerCommand::Camera, MakerCommand::Load,
             MakerCommand::NewDraft, MakerCommand::Help, MakerCommand::Options }) {
        tool(command);
        CHECK(fixture.maker.dialogOpen());
        const std::string name = "maker_dialog_" + std::to_string(static_cast<int>(command));
        checkFrames(name.c_str(), fixture);
        CHECK(fixture.maker.handleBack());
        fixture.frame({});
        fixture.frame({});
    }
}

void testMeshAndGroundPanels(const FontAtlas& font)
{
    Fixture fixture(font);
    fixture.manifest = AssetManifest::loadFromFile(fs::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    auto& maker = fixture.maker;
    furnish(maker.session());
    const auto panel = MakerView::layout(viewportSize).palette;
    const auto open = [&](const char* search) {
        CHECK(maker.focusSearch());
        if (!maker.activeTextEdit()) return;
        maker.activeTextEdit()->setText(search);
        fixture.frame({});
        fixture.clickUi(panel.position + Vec2 { 86.0f, 132.0f });
    };
    const Vec2 overBoard = FakeHost::cellCenter(fixture.scene(), { 5, 5 });
    CHECK(maker.focusSearch());
    maker.activeTextEdit()->setText("wall");
    checkFrames("maker_palette_search", fixture);
    open("mesh gizmo");
    checkFrames("maker_mesh_panel", fixture, {}, { .position = overBoard });
    fixture.clickUi(panel.position + Vec2 { 100, 54 });
    CHECK(maker.dialogOpen());
    checkFrames("maker_browse_meshes", fixture);
    CHECK(maker.handleBack());

    Fixture ground(font);
    ground.manifest = fixture.manifest;
    furnish(ground.maker.session());
    CHECK(ground.maker.focusSearch());
    ground.maker.activeTextEdit()->setText("splat mask");
    ground.frame({});
    ground.clickUi(panel.position + Vec2 { 86.0f, 132.0f });
    checkFrames("maker_ground_panel", ground, {}, { .position = overBoard });
    ground.clickUi(panel.position + Vec2 { 86.0f, 89.0f });
    ground.click({ 4, 4 });
    checkFrames("maker_ground_mask", ground, {}, { .position = overBoard });

    // The fill tool's panel is short enough to reach the button on it.
    const auto press = [&](const auto& change) {
        InputRouter::Frame input;
        change(input.makerEditor);
        ground.frame(input);
        ground.frame({});
    };
    using Keys = InputRouter::EditorInput;
    const auto nextTool = [&] { press([](Keys& keys) { keys.cycleToolPressed = true; }); };
    nextTool();
    checkFrames("maker_ground_smooth", ground, {}, { .position = overBoard });
    nextTool();
    ground.clickUi(textPosition(ground, font, "Brush options"));
    checkFrames("maker_ground_fill", ground, {}, { .position = overBoard });
    nextTool();
    checkFrames("maker_ground_brush_options", ground, {}, { .position = overBoard });
    InputRouter::Frame picking;
    picking.makerEditor.pickModifier = true;
    checkFrames("maker_ground_eyedropper", ground, picking, { .position = overBoard });
    // The sample stroke is worked out again in every one of these frames.
    InputRouter::Frame turning;
    turning.makerEditor.rotateTilePressed = true;
    checkFrames("maker_ground_brush_turning", ground, turning, { .position = overBoard });
}

// The dabs of a stroke that is under way, for every brush and tool.
void testBrushDabs()
{
    using Tool = SplatBrush::Tool;
    for (const auto& preset : splatBrushPresets) {
        for (const Tool tool : { Tool::Paint, Tool::Smooth }) {
            auto brush = withSplatPreset({ .color = SplatBrush::Color::Layer2, .tool = tool, .smoothing = 0.2f }, preset);
            brush.scatter = 0.3f;
            brush.sizeJitter = 0.3f;
            auto canvas = SplatCanvas::createForBoard(9, 7);
            CHECK(canvas.stamp({ 4, 3 }, {}));
            canvas.beginStroke();
            SplatStroke stroke(brush, 1);
            bool changed = false;
            const auto paint = [&](const SplatDab& dab) { changed |= canvas.stampDab(dab, brush); };
            stroke.moveTo({ 1, 3 }, paint);
            stroke.moveTo({ 2, 3 }, paint);
            allocationTracker::reset();
            allocationTracker::beginFrame(1);
            for (int step = 0; step < 32; ++step) stroke.moveTo({ 2.0f + 0.2f * static_cast<float>(step), 3 }, paint);
            stroke.lift(paint);
            allocationTracker::endFrame();
            CHECK(changed);
            CHECK_MESSAGE(allocationTracker::totals().count == 0, std::string(preset.name).c_str());
        }
    }
}

void testOverworldWorkspace(const FontAtlas& font)
{
    Fixture fixture(font);
    fixture.manifest = AssetManifest::loadFromFile(fs::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    const auto palette = MakerView::layout(viewportSize).palette;
    fixture.clickUi(palette.position + Vec2 { palette.size.x - 40, 22 });
    auto& world = fixture.maker.session();
    CHECK(world.overworld());
    CHECK(world.newOverworldDraft(5, 5));
    CHECK(world.showFullOverworld());
    world.selectTile(TileType::Wall);
    for (int screen = 0; screen < 4; ++screen) {
        CHECK(world.beginStroke({ 5 * screen, 1 }));
        CHECK(world.endStroke());
    }
    const Vec2 overBoard = FakeHost::cellCenter(fixture.scene(), { 2, 2 });
    checkFrames("maker_overworld", fixture, {}, { .position = overBoard });
    fixture.clickUi({ 215, viewportSize.y - 17 });
    checkFrames("maker_overworld_boundaries", fixture, {}, { .position = overBoard });
    world.setTool(MakerSession::Tool::ConnectSelectors);
    checkFrames("maker_overworld_order", fixture, {}, { .position = overBoard });
}

void testTileUsage(const FontAtlas& font)
{
    Fixture fixture(font);
    fixture.manifest = AssetManifest::loadFromFile(fs::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    std::vector<MakerDraftStore::SavedPuzzle> linked;
    for (int index = 0; index < 9; ++index) {
        linked.push_back(store.save("Puzzle with a name past any small string " + std::to_string(index),
            { .layers = { { "....." }, { index % 2 ? "CR> E" : "CRR E" } } }));
    }
    openOverworldWithPuzzles(fixture, linked);
    fixture.clickUi(tileUsageButton);
    CHECK(fixture.maker.dialogOpen());
    checkFrames("maker_tile_usage", fixture);
    const auto row = textPosition(fixture, font, "Rock");
    checkFrames("maker_tile_usage_row_hover", fixture, {}, { .position = row });
    // Across the graph, over tiles and lines as well as beside them.
    for (int step = 0; step < 6; ++step)
        checkFrames("maker_tile_usage_hover", fixture, {}, { .position = { 200.0f + 100.0f * step, 380.0f } });
    fixture.clickUi(row);
    const auto name = textPosition(fixture, font, linked.front().name);
    checkFrames("maker_tile_usage_selected", fixture, {}, { .position = name });
    fixture.clickUi(textPosition(fixture, font, "Only With"));
    checkFrames("maker_tile_usage_filtered", fixture, {}, { .position = name });
    fixture.clickUi(textPosition(fixture, font, "List"));
    checkFrames("maker_tile_usage_list", fixture, {}, { .position = { 200.0f, 200.0f } });
    checkFrames("maker_tile_usage_list_pair", fixture, {}, { .position = { 600.0f, 200.0f } });
}

void testPlaytest(const FontAtlas& font)
{
    Fixture fixture(font);
    fixture.manifest = AssetManifest::loadFromFile(fs::path(SOKOBAN_TEST_ASSET_DIR) / "manifest.json");
    InputRouter::Frame play;
    play.toggleMakerPlaytestPressed = true;
    fixture.frame(play);
    fixture.frame({});
    CHECK(fixture.maker.playing());
    checkFrames("maker_playtest", fixture);
}

void testSolution(const FontAtlas& font)
{
    Fixture fixture(font);
    auto& maker = fixture.maker;
    const MakerDraftStore store(fixture.directory.root / "maker-drafts");
    const Puzzle::Definition definition { .layers = { { "......" }, { "C    E" } } };
    const auto saved = store.save("Straight On", definition);
    CHECK(maker.session().loadDraft(store, saved.name, saved.id));
    const auto board = Puzzle::loadFromDefinition(definition, saved.name);
    std::vector<solution::TimedFrame> frames(10, { .elapsedSeconds = 1.0f });
    for (std::size_t i = 0; i < frames.size(); i += 2) frames[i].input.right.pressed = true;
    auto recorded = solution::recordTimed(board, definition, frames, saved.name);
    CHECK_MESSAGE(recorded.solved, recorded.error.c_str());
    fixture.host.recording = true;
    fixture.host.recordings.push_back(std::move(recorded.solution));
    fixture.frame({});
    fixture.clickUi(toolbarButton(font, MakerCommand::PlaySolution));
    CHECK(maker.playing());
    if (!maker.playing()) return;
    checkFrames("maker_solution", fixture);
    // Deciding what to press, from the first key to the last. A move itself
    // is an event of the game, and not looked at here.
    allocationTracker::reset();
    bool solved = false;
    for (std::uint64_t index = 1; index <= 600 && !solved; ++index) {
        GameplayLoop::InputFrame input;
        float seconds = 1.0f / 60.0f;
        allocationTracker::beginFrame(index);
        maker.playSolution(input, {}, seconds);
        allocationTracker::endFrame();
        solved = maker.updatePlaytestGameplay(input, seconds).draftSolved;
    }
    CHECK(solved);
    CHECK_MESSAGE(allocationTracker::totals().count == 0, "maker_solution_keys");
}

} // namespace

int main()
{
    allocationTracker::setWarmup(0);
    const auto font = sokoban::FontAtlas::loadDefault(std::filesystem::path(SOKOBAN_TEST_ASSET_DIR));
    testPuzzleWorkspace(font);
    testBrushDabs();
    testMeshAndGroundPanels(font);
    testOverworldWorkspace(font);
    testTileUsage(font);
    testPlaytest(font);
    testSolution(font);
    std::cout << "MakerFrameAllocationTests: " << checks - failures << " of " << checks << " checks passed\n";
    return failures != 0 ? 1 : 0;
}
