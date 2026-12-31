#pragma once

// The Maker's controller with a host that has no window and no GPU, shared by
// the suites that drive whole Maker frames.

#include "TestHarness.hpp"
#include "UiTextSearch.hpp"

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
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// Each suite includes this once, in its only source file.
namespace {

using namespace sokoban;
namespace fs = std::filesystem;

constexpr Vec2 viewportSize { 1280.0f, 720.0f };

struct TemporaryDirectory {
    fs::path root = fs::temp_directory_path() /
        ("sokoban_maker_controller_tests_" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));

    ~TemporaryDirectory()
    {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

[[maybe_unused]] TileType tileAt(const MakerSession& session, GridPosition3 cell)
{
    return charToTileType(session.editor()
                              .documentLayers()
                              .at(static_cast<std::size_t>(cell.z))
                              .at(static_cast<std::size_t>(cell.y))
                              .at(static_cast<std::size_t>(cell.x)))
        .value();
}

// A host with no window and no renderer. The scene is a flat grid of square
// cells whose origin is the top-left corner of the board viewport, which is
// enough for the controller to pick, project and paint.
struct FakeHost final : MakerHost {
    static constexpr float cellSize = 24.0f;

    MakerController* maker = nullptr;
    std::function<void(std::string_view)> removeFromLibrary;
    std::function<CampaignInfo(std::string_view, std::string_view)> renameInLibrary;
    fs::path repositoryRoot;
    bool recording = false;
    std::vector<solution::SolveToStore> playtestSolutions;
    std::vector<solution::Solution> recordings;
    Vec2 pixelSize = viewportSize;
    float pixelDensity = 1.0f;
    bool sceneReady = true;
    float pixelsPerElevation = 0.0f;
    std::optional<std::size_t> pickedDecoration;
    bool options = false;
    int backRequests = 0;
    int textBlurs = 0;
    int playtestsConfigured = 0;
    int assetRequests = 0;
    int atmospheresSet = 0;
    int atmospheresRestored = 0;

    [[nodiscard]] static Vec2 cellCenter(UiRect scene, GridPosition cell)
    {
        return scene.position +
            Vec2 {
                (static_cast<float>(cell.x) + 0.5f) * cellSize,
                (static_cast<float>(cell.y) + 0.5f) * cellSize,
            };
    }

    std::optional<MakerSceneCamera> sceneCamera() override
    {
        if (!sceneReady) return std::nullopt;
        return MakerSceneCamera { .forward = { 0.0f, 0.0f, -1.0f },
                                  .right = { 1.0f, 0.0f, 0.0f },
                                  .valid = true };
    }
    std::optional<GridPosition3> pickCell(Vec2 position, UiRect scene) override
    {
        const auto& editor = maker->session().editor();
        const int x = static_cast<int>(
            std::floor((position.x - scene.position.x) / cellSize));
        const int y = static_cast<int>(
            std::floor((position.y - scene.position.y) / cellSize));
        if (!sceneReady || x < 0 || y < 0 ||
            std::cmp_greater_equal(x, editor.documentWidth()) ||
            std::cmp_greater_equal(y, editor.documentHeight())) {
            return std::nullopt;
        }
        return GridPosition3 { x, y, static_cast<int>(editor.activeLayer()) };
    }
    std::optional<Vec3> pickGroundPoint(Vec2 position, UiRect scene) override
    {
        if (!pickCell(position, scene)) return std::nullopt;
        const Vec2 point = (position - scene.position) * (1.0f / cellSize);
        return Vec3 { point.x, point.y, 1.0f };
    }
    std::optional<ImageData> loadGroundMask(std::string_view) override
    {
        return SplatCanvas::createForBoard(1, 1, 97).toImage();
    }
    std::optional<GridPosition3> pickPortalCell(Vec2, UiRect) override
    {
        return std::nullopt;
    }
    std::optional<std::size_t> pickMeshDecoration(Vec2, UiRect) override
    {
        return pickedDecoration;
    }
    std::optional<GridPosition3> pickCellOnPlane(
        Vec2 position,
        UiRect scene,
        int layer) override
    {
        auto cell = pickCell(position, scene);
        if (cell) cell->z = layer;
        return cell;
    }
    std::optional<Vec2> projectToScene(Vec3 worldPoint, UiRect scene) override
    {
        if (!sceneReady) return std::nullopt;
        return scene.position +
            Vec2 { worldPoint.x * cellSize, worldPoint.y * cellSize - worldPoint.z * pixelsPerElevation };
    }
    std::optional<UiRect> primaryPlayerBounds() override
    {
        return std::nullopt;
    }
    void drawHeroPrompts(const Puzzle&, const GameplaySession&, UiRect, Vec2) override { ++heroPromptsDrawn; }
    int heroPromptsDrawn = 0;
    bool boardAssetsLoading() override { return false; }
    RenderTexture tileThumbnail(TileType) override { return {}; }
    RenderTexture rockThumbnail(GroundBodySet) override { return {}; }

    SDL_Window* window() override { return nullptr; }
    Vec2 windowSize() override { return pixelSize / pixelDensity; }
    Vec2 windowPixelSize() override { return pixelSize; }
    float displayScale() override { return pixelDensity; }

    bool optionsOpen() override { return options; }
    std::vector<int> savedMakerScales;
    void saveMakerUiScale(int percent) override { savedMakerScales.push_back(percent); }
    void requestBack() override { ++backRequests; }
    fs::path sourceCampaignPublishRoot() const override { return repositoryRoot; }
    bool recordsSolutions() const override { return recording; }
    std::vector<solution::Solution> recordedSolutions(const Puzzle::Definition&, std::string_view) override
    {
        return recordings;
    }
    void savePlaytestSolution(solution::SolveToStore solve) override
    {
        playtestSolutions.push_back(std::move(solve));
    }
    void removeCampaign(std::string_view id) override
    {
        maker->leaveCampaignForRemoval(id);
        removeFromLibrary(id);
    }
    void renameCampaign(std::string_view id, std::string_view name) override
    {
        const auto renamed = renameInLibrary(id, name);
        maker->campaignRenamed(renamed.id, renamed.name);
    }
    bool textInputFocused() const override
    {
        return maker->editing() && maker->textFocused();
    }
    void blurTextInput() override
    {
        ++textBlurs;
        maker->blurTextFields();
    }
    void refreshTextInput() override { }

    void configurePlaytest(GameplaySession&, GameplayPresentation&) override
    {
        ++playtestsConfigured;
    }
    void ensurePuzzleAssets(const Puzzle&) override { ++assetRequests; }
    void setAtmosphere(const Puzzle&) override { ++atmospheresSet; }
    void restoreAtmosphere() override { ++atmospheresRestored; }
    void drawLectern(LecternDialog&, const Puzzle&, GridPosition3, Vec2) override
    {
    }
};

// The pieces Application wires together, without the window and the GPU.
struct Fixture {
    explicit Fixture(const FontAtlas& font, const fs::path& bundledCampaign = {})
        : ui(font)
        , maker(host, ui, input, manifest, settings, directory.root, bundledCampaign)
    {
        host.maker = &maker;
        maker.open();
        // The first frame lays the workspace out; picking needs a scene
        // that was already drawn with the same layout.
        frame({});
    }

    // One UI frame around the workspace, as Application::drawUiFrame runs it.
    void frame(
        const InputRouter::Frame& routed,
        UiPointerInput pointer = {},
        std::optional<Vec2> wheelPosition = std::nullopt)
    {
        ui.beginFrame(host.pixelSize, pointer);
        const auto saves = host.savedMakerScales.size();
        maker.drawWorkspace(host.pixelSize, routed, wheelPosition, userScale, 1.0f);
        if (host.savedMakerScales.size() != saves)
            userScale = static_cast<float>(host.savedMakerScales.back()) / 100.0f;
        ui.endFrame();
    }

    // A press and a release on one board cell, two frames apart.
    void click(GridPosition cell, InputRouter::Frame routed = {})
    {
        const Vec2 position = FakeHost::cellCenter(scene(), cell);
        routed.makerEditor.primaryPressed = true;
        routed.makerEditor.primaryDown = true;
        frame(
            routed,
            { .position = position, .down = true, .pressedAt = position });
        frame({}, { .position = position, .releasedAt = position });
        frame({}, { .position = position });
    }

    void rightClick(GridPosition cell)
    {
        const Vec2 position = FakeHost::cellCenter(scene(), cell);
        InputRouter::Frame routed;
        routed.makerEditor.secondaryPressed = true;
        frame(routed, { .position = position });
        frame({}, { .position = position });
    }

    void clickUi(Vec2 position, std::uint8_t clicks = 1)
    {
        frame(
            {}, { .position = position, .down = true, .pressedAt = position });
        InputRouter::Frame release;
        release.pointer.primaryReleaseClicks = clicks;
        frame(release, { .position = position, .releasedAt = position });
        frame({}, { .position = position });
    }

    [[nodiscard]] UiRect scene() const { return *ui.drawData().sceneViewport; }

    [[nodiscard]] std::optional<UiRect> variationPanel() const
    {
        if (!maker.variationMenuOpen()) return std::nullopt;
        for (const auto& command : ui.drawData().commands | std::views::reverse) {
            if (command.kind == UiDrawKind::PanelPaper)
                return command.rect;
        }
        return std::nullopt;
    }

    TemporaryDirectory directory;
    AssetManifest manifest;
    PresentationSettings settings;
    InputState input { false };
    FakeHost host;
    float userScale = 1.0f;
    UiContext ui;
    MakerController maker;
};

// Where the toolbar has the button for `command`.
[[maybe_unused]] Vec2 toolbarButton(const FontAtlas& font, MakerCommand command)
{
    const auto layout = MakerView::layout(viewportSize, 1.0f, command == MakerCommand::PlaySolution);
    UiContext ui(font);
    MakerView view;
    for (float y = 8.0f; y < layout.toolbar.size.y; y += 12.0f) {
        for (float x = 8.0f; x < layout.toolbar.size.x; x += 12.0f) {
            const Vec2 position = layout.toolbar.position + Vec2 { x, y };
            ui.beginFrame(viewportSize, { .position = position, .pressedAt = position, .releasedAt = position });
            const bool found = view.draw(ui, layout, {}).command == command;
            ui.endFrame();
            if (found) return position;
        }
    }
    CHECK(false);
    return {};
}

// An overworld of one screen, on screen in the Maker, with a selector for each
// of `puzzles`.
[[maybe_unused]] void openOverworldWithPuzzles(
    Fixture& fixture,
    std::span<const MakerDraftStore::SavedPuzzle> puzzles)
{
    const auto palette = MakerView::layout(viewportSize).palette;
    fixture.clickUi(palette.position + Vec2 { palette.size.x - 40, 22 });
    auto& world = fixture.maker.session();
    CHECK(world.overworld());
    CHECK(world.newOverworldDraft(9, 7));
    world.selectPuzzleSelectorBrush();
    int x = 0;
    for (const auto& puzzle : puzzles) {
        const GridPosition3 cell { x++, 1, 1 };
        CHECK(world.beginStroke(cell, MakerSession::StrokeMode::Brush));
        CHECK(world.endStroke());
        CHECK(world.attachSelectorPuzzle(cell, puzzle.name, puzzle.id));
    }
    fixture.frame({});
}

// Tile Usage in the footer, and the rows of the list beside its graph.
[[maybe_unused]] constexpr Vec2 tileUsageButton {
    340.0f, viewportSize.y - 17.0f
};

[[maybe_unused]] Vec2 textPosition(
    const Fixture& fixture,
    const FontAtlas& font,
    std::string_view text)
{
    const auto found = uiTextSearch::find(fixture.ui, font, text);
    CHECK_MESSAGE(found.has_value(), std::string(text).c_str());
    return found.value_or(Vec2 {});
}

} // namespace
