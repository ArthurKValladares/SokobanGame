// Headless tests for editor document commands and project filesystem behavior.
// No SDL, Vulkan, ImGui, rendering, or window dependencies.

#include "TestHarness.hpp"

#include "engine/LinkColors.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/SplatCanvas.hpp"
#include "engine/MoodLibrary.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/BeamConfig.hpp"
#include "engine/OverworldMapEditor.hpp"
#include "engine/OverworldMap.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace sokoban;

struct TemporaryProject {
    TemporaryProject()
    {
        const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() /
            ("sokoban_puzzle_editor_tests_" + std::to_string(unique));
        source = root / "source";
        runtime = root / "runtime";
        std::filesystem::create_directories(source);
        std::filesystem::create_directories(runtime);
    }

    ~TemporaryProject()
    {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    std::filesystem::path root;
    std::filesystem::path source;
    std::filesystem::path runtime;
};

PuzzleEditor makeEditor(const TemporaryProject& project)
{
    PuzzleEditor editor;
    editor.initialize(project.source, project.runtime, {});
    return editor;
}

using TreeSnapshot =
    std::vector<std::pair<std::filesystem::path, std::string>>;

std::string readFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return {
        std::istreambuf_iterator<char>(file),
        std::istreambuf_iterator<char>(),
    };
}

TreeSnapshot snapshotTree(const std::filesystem::path& root)
{
    TreeSnapshot snapshot;
    if (!std::filesystem::exists(root)) {
        return snapshot;
    }

    for (const std::filesystem::directory_entry& entry :
         std::filesystem::recursive_directory_iterator(root)) {
        const std::filesystem::path relative =
            entry.path().lexically_relative(root);
        if (entry.is_directory()) {
            snapshot.emplace_back(relative, "<directory>");
            continue;
        }

        snapshot.emplace_back(relative, readFile(entry.path()));
    }
    std::ranges::sort(snapshot, {}, &TreeSnapshot::value_type::first);
    return snapshot;
}

void testPerPuzzleCameraEditingAndPersistence()
{
    TEST("perPuzzleCameraEditingAndPersistence");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    const auto first = project.source / "puzzles/puzzle0.scr";
    const auto second = project.source / "puzzles/puzzle1.scr";
    const CameraAngles firstAngles { 45.0f, 90.0f };
    const CameraAngles secondAngles { 60.0f, -135.0f };
    editor.newDocument(4, 3, false);
    CHECK(!editor.cameraAngles());
    editor.setCameraAngles(firstAngles);
    CHECK(editor.cameraAngles() == firstAngles);
    CHECK(editor.documentDefinition().cameraAngles == firstAngles);
    CHECK(editor.tryUndoEdit());
    CHECK(!editor.cameraAngles());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.saveDocument(first));
    CHECK(Puzzle::loadFromFile(first).cameraAngles() == firstAngles);
    CHECK(Puzzle::loadFromFile(project.runtime / "puzzles/puzzle0.scr").cameraAngles() == firstAngles);
    CHECK(!editor.reloadFromDisk());

    editor.newDocument(4, 3, false);
    CHECK(!editor.cameraAngles());
    editor.setCameraAngles(secondAngles);
    CHECK(editor.saveDocument(second));
    CHECK(editor.openDocument(first));
    CHECK(editor.cameraAngles() == firstAngles);
    (void)editor.beginStroke();
    editor.setCameraAngles(CameraAngles { 46.0f, 91.0f });
    editor.setCameraAngles(CameraAngles { 50.0f, 100.0f });
    editor.endStroke();
    CHECK(editor.openDocument(second));
    CHECK(editor.cameraAngles() == secondAngles);
    CHECK(editor.openDocument(first));
    CHECK(editor.cameraAngles() == (CameraAngles { 50.0f, 100.0f }));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.cameraAngles() == firstAngles);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.cameraAngles() == (CameraAngles { 50.0f, 100.0f }));
    editor.setCameraAngles(CameraAngles { std::numeric_limits<float>::quiet_NaN(), 0.0f });
    CHECK(editor.cameraAngles() == (CameraAngles { 50.0f, 100.0f }));
    editor.setCameraAngles(std::nullopt);
    CHECK(!editor.cameraAngles());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.cameraAngles() == (CameraAngles { 50.0f, 100.0f }));
    CHECK(editor.saveDocument(first));

    auto onDisk = Puzzle::loadDefinitionFromFile(first);
    onDisk.cameraAngles = CameraAngles { 20.0f, -30.0f };
    {
        std::ofstream file(first, std::ios::trunc);
        for (const auto& line : Puzzle::serializeDefinition(onDisk)) {
            file << line << '\n';
        }
    }
    CHECK(editor.reloadFromDisk());
    CHECK(editor.cameraAngles() == onDisk.cameraAngles);
    CHECK(!editor.dirty());
    CHECK(editor.openDocument(second));
    CHECK(editor.cameraAngles() == secondAngles);
}

void testPerPuzzleLightingEditingAndPersistence()
{
    TEST("perPuzzleLightingEditingAndPersistence");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    const auto first = project.source / "puzzles/puzzle0.scr";
    const auto second = project.source / "puzzles/puzzle1.scr";
    const BoardLighting dusk { -100.0f, 75.0f, LightingMood::GoldenHour,
        NamedLightingMood { "Embers", { .sunIntensity = 2.6f } } };
    const BoardLighting night { 35.0f, 45.0f, LightingMood::Moonlight };
    editor.newDocument(4, 3, false);
    editor.setLighting(dusk);
    CHECK(editor.saveDocument(first));
    CHECK(Puzzle::loadFromFile(project.runtime / "puzzles/puzzle0.scr").lighting() == dusk);
    editor.newDocument(4, 3, false);
    CHECK(!editor.lighting());
    editor.setLighting(night);
    CHECK(editor.saveDocument(second));
    CHECK(editor.openDocument(first));
    CHECK(editor.lighting() == dusk);
    editor.setLighting(std::nullopt);
    CHECK(editor.dirty());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.lighting() == dusk);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.saveDocument(first));
    CHECK(!Puzzle::loadFromFile(first).lighting());
    CHECK(editor.openDocument(second));
    CHECK(editor.lighting() == night);
}

void testSaveRefreshesLinkedMoodOnlyOnTheSavedPuzzle()
{
    TEST("saveRefreshesLinkedMoodOnlyOnTheSavedPuzzle");
    TemporaryProject project;
    MoodLibrary library(project.root / "moods.json");
    PuzzleEditor editor = makeEditor(project);
    editor.setMoodLibrary(&library);
    const auto first = project.source / "puzzles/puzzle0.scr";
    const auto other = project.source / "puzzles/puzzle1.scr";
    const BoardLighting original { 32, -41, LightingMood::Daylight,
        NamedLightingMood { "Aurora", { .sunIntensity = 1.2f } } };
    auto revised = original;
    revised.customMood->palette.sunIntensity = 2.7f;
    editor.newDocument(4, 3, false);
    editor.setLighting(original);
    CHECK(editor.saveDocument(other));
    CHECK(editor.saveDocument(first));
    CHECK(library.save(*revised.customMood));
    CHECK(!editor.dirty());
    editor.setWaterLayer(0);
    CHECK(editor.saveDocument(first));
    CHECK(editor.lighting() == revised);
    CHECK(Puzzle::loadFromFile(first).lighting() == revised);
    CHECK(Puzzle::loadFromFile(project.runtime / "puzzles/puzzle0.scr").lighting() == revised);
    CHECK(Puzzle::loadFromFile(other).lighting() == original);
    CHECK(!editor.reloadFromDisk());
    CHECK(editor.tryUndoEdit());
    CHECK(!editor.waterLayer());
    CHECK(editor.lighting() == revised);
    CHECK(editor.tryRedoEdit());
    CHECK(!editor.dirty());
}

void testDocumentCommandsAndUndo()
{
    TEST("documentCommandsAndUndo");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);

    editor.newDocument(4, 3, false);
    CHECK(editor.documentWidth() == 4);
    CHECK(editor.documentHeight() == 3);
    CHECK(editor.documentDepth() == 2);
    CHECK(editor.activeLayer() == 1);
    CHECK(editor.dirty());

    editor.setSelectedTile(TileType::Wall);
    editor.paintCell({ 2, 1, 1 });
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Wall));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Air));

    editor.setSelectedTile(TileType::CliffWall);
    editor.paintCell({ 3, 1, 1 });
    CHECK(editor.documentLayers()[1][1][3] ==
        tileTypeToChar(TileType::CliffWall));
    CHECK(editor.documentToPuzzle().tileAt({ 3, 1, 1 }) ==
        TileType::CliffWall);

    const std::array mirrorTypes {
        TileType::MagicMirrorNorthWest,
        TileType::MagicMirrorNorthEast,
        TileType::MagicMirrorSouthWest,
        TileType::MagicMirrorSouthEast,
    };
    for (std::size_t x = 0; x < mirrorTypes.size(); ++x) {
        editor.setSelectedTile(mirrorTypes[x]);
        editor.paintCell({ static_cast<int>(x), 0, 1 });
        CHECK(editor.documentLayers()[1][0][x] ==
            tileTypeToChar(mirrorTypes[x]));
    }

    editor.setActiveLayer(100);
    CHECK(editor.activeLayer() == editor.documentDepth() - 1);
    editor.setLayerLocked(true);
    CHECK(editor.layerLocked());

    editor.addLayerAbove();
    CHECK(editor.documentDepth() == 3);
    CHECK(editor.activeLayer() == 2);
    editor.deleteActiveLayer();
    CHECK(editor.documentDepth() == 2);
}

using Plates = std::vector<GridPosition3>;

void testColorGroupsBecomeExplicitLinks()
{
    TEST("colorGroupsBecomeExplicitLinks");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(7, 3, false);

    const Vec3 orange = editor.activeLinkColor();
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    const GridPosition3 plateA { 1, 1, 1 };
    const GridPosition3 plateB { 2, 1, 1 };
    const GridPosition3 gate { 3, 1, 1 };
    const GridPosition3 rotator { 4, 1, 1 };
    const GridPosition3 secondGate { 5, 1, 1 };

    // Plates and a device painted in one color are linked.
    CHECK(editor.setCell(plateA, TileType::PressurePlate));
    CHECK(editor.setCell(plateB, TileType::PressurePlate));
    CHECK(editor.setCell(gate, TileType::Gate));
    CHECK(editor.linkColorAt(gate) == std::optional<Vec3>(orange));
    // The editor records carry colors, never plate lists.
    CHECK(editor.gates()[0].pressurePlates.empty());
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates ==
        (Plates { plateA, plateB }));

    // A rotator painted blue, and plate B repainted blue, form a second
    // group; a second blue gate shares plate B with the rotator.
    editor.setActiveLinkColor(blue);
    CHECK(editor.setCell(rotator, TileType::RotatorClockwise));
    CHECK(editor.setCell(plateB, TileType::PressurePlate));
    CHECK(editor.linkColorAt(plateB) == std::optional<Vec3>(blue));
    CHECK(!editor.setCell(plateB, TileType::PressurePlate));
    CHECK(editor.setCell(secondGate, TileType::Gate));
    {
        const Puzzle puzzle = editor.documentToPuzzle();
        CHECK(puzzle.gateAt(gate)->pressurePlates == Plates { plateA });
        CHECK(puzzle.rotatorAt(rotator)->pressurePlates == Plates { plateB });
        CHECK(puzzle.gateAt(secondGate)->pressurePlates == Plates { plateB });
    }
    const std::vector<PuzzleEditor::LinkGroup> groups = editor.linkGroups();
    CHECK(groups.size() == 2);
    if (groups.size() == 2) {
        CHECK(linkColors::same(groups[0].color, orange));
        CHECK(groups[0].pressurePlates == Plates { plateA });
        CHECK(groups[0].gates == Plates { gate });
        CHECK(groups[1].pressurePlates == Plates { plateB });
        CHECK(groups[1].gates == Plates { secondGate });
        CHECK(groups[1].rotators == Plates { rotator });
    }
    // Colors that look the same in the picker are the same group.
    CHECK(linkColors::same(blue, { 0.2001f, 0.4f, 1.0f }));
    CHECK(editor.linkedPressurePlates({ 0.2001f, 0.4f, 1.0f }) ==
        Plates { plateB });

    // Recoloring one item is one undoable command.
    CHECK(editor.setLinkColor(secondGate, orange));
    CHECK(editor.documentToPuzzle().gateAt(secondGate)->pressurePlates ==
        Plates { plateA });
    CHECK(editor.tryUndoEdit());
    CHECK(editor.linkColorAt(secondGate) == std::optional<Vec3>(blue));
    CHECK(!editor.setLinkColor({ 0, 2, 1 }, orange));
    CHECK(!editor.setLinkColor(gate, { 2.0f, 0.0f, 0.0f }));

    // Recoloring a whole group into another merges them.
    CHECK(editor.recolorLinkGroup(blue, orange));
    CHECK(editor.linkGroups().size() == 1);
    CHECK(editor.documentToPuzzle().rotatorAt(rotator)->pressurePlates ==
        (Plates { plateA, plateB }));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.linkGroups().size() == 2);

    // A plate that drives nothing keeps its color through a save as an
    // editor-only record; linked plates take theirs from their device.
    const Vec3 green { 0.1f, 0.9f, 0.2f };
    const GridPosition3 loose { 6, 1, 1 };
    editor.setActiveLinkColor(green);
    CHECK(editor.setCell(loose, TileType::PressurePlate));
    const std::filesystem::path path =
        project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    std::ifstream saved(path);
    const std::string text(
        (std::istreambuf_iterator<char>(saved)),
        std::istreambuf_iterator<char>());
    CHECK(text.find("@linkcolor {\"cell\":[6,1,1]") != std::string::npos);
    CHECK(text.find("@linkcolor {\"cell\":[1,1,1]") == std::string::npos);
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.pressurePlateColors() == editor.pressurePlateColors());
    CHECK(loaded.gates() == editor.gates());
    CHECK(loaded.rotators() == editor.rotators());
    CHECK(loaded.status().find("distinct colors") == std::string::npos);
    // Gameplay sees only the explicit links.
    const Puzzle puzzle = Puzzle::loadFromFile(path);
    CHECK(puzzle.gateAt(gate)->pressurePlates == Plates { plateA });
    CHECK(puzzle.gateAt(secondGate)->pressurePlates == Plates { plateB });

    // A moved plate keeps its color; an erased one leaves its group.
    const GridPosition3 movedPlate { 1, 2, 1 };
    CHECK(loaded.beginMove(plateA));
    CHECK(loaded.moveObject(movedPlate));
    CHECK(loaded.linkColorAt(movedPlate) == std::optional<Vec3>(orange));
    CHECK(loaded.documentToPuzzle().gateAt(gate)->pressurePlates ==
        Plates { movedPlate });
    CHECK(loaded.setCell(movedPlate, TileType::Air));
    CHECK(loaded.linkedPressurePlates(orange).empty());
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.linkedPressurePlates(orange) == Plates { movedPlate });

    // The link-color brush recolors whatever linkable tile tops the column.
    // A movable object becomes its own linked member without changing the
    // pressure plate beneath it.
    loaded.setActiveLinkColor(green);
    CHECK(loaded.paintLinkColorAt({ secondGate.x, secondGate.y, 0 }));
    CHECK(loaded.linkColorAt(secondGate) == std::optional<Vec3>(green));
    CHECK(!loaded.paintLinkColorAt({ secondGate.x, secondGate.y, 0 }));
    CHECK(!loaded.paintLinkColorAt({ 0, 2, 0 }));
    CHECK(loaded.setCell({ loose.x, loose.y, loose.z }, TileType::Rock));
    loaded.setActiveLinkColor(blue);
    CHECK(loaded.paintLinkColorAt({ loose.x, loose.y, 0 }));
    CHECK(loaded.linkColorAt(loose) == std::optional<Vec3>(blue));
    CHECK(loaded.linkedPressurePlates(green) == Plates { loose });
    // Locked to the ground layer, only ground is in reach.
    loaded.setActiveLayer(0);
    loaded.setLayerLocked(true);
    CHECK(!loaded.paintLinkColorAt({ secondGate.x, secondGate.y, 0 }));
    loaded.setLayerLocked(false);
    // Strokes fold a drag into one undo step.
    CHECK(loaded.beginStroke());
    loaded.setActiveLinkColor(orange);
    CHECK(loaded.paintLinkColorAt({ secondGate.x, secondGate.y, 0 }));
    CHECK(loaded.paintLinkColorAt({ loose.x, loose.y, 0 }));
    CHECK(loaded.endStroke());
    CHECK(loaded.linkColorAt(loose) == std::optional<Vec3>(orange));
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.linkColorAt(secondGate) == std::optional<Vec3>(green));
    CHECK(loaded.linkColorAt(loose) == std::optional<Vec3>(blue));

    // Alt-click picking a linked tile picks up its color.
    loaded.setActiveLinkColor(green);
    CHECK(loaded.pickTile({ rotator.x, rotator.y, 0 }) ==
        TileType::RotatorClockwise);
    CHECK(linkColors::same(loaded.activeLinkColor(), blue));
}

void testButtonsKeepLinksThroughStackingConversionAndSave()
{
    TEST("buttonsKeepLinksThroughStackingConversionAndSave");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(7, 3, false);
    const GridPosition3 button { 1, 1, 1 };
    const GridPosition3 pressure { 2, 1, 1 };
    const GridPosition3 gate { 3, 1, 1 };
    CHECK(editor.setCell(button, TileType::Button));
    CHECK(editor.setCell(pressure, TileType::PressurePlate));
    CHECK(editor.setCell(gate, TileType::Gate));
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates ==
        (Plates { button, pressure }));
    CHECK(editor.setCell(button, TileType::Knight));
    CHECK(editor.documentToPuzzle().plateAt(button) == TileType::Button);
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates ==
        (Plates { button, pressure }));
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    editor.setActiveLinkColor(blue);
    CHECK(editor.setCell(pressure, TileType::Button));
    // Converting a signal source preserves its existing color and links.
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates ==
        (Plates { button, pressure }));
    CHECK(editor.setCell(pressure, TileType::Button));
    CHECK(editor.linkColorAt(pressure) == std::optional<Vec3>(blue));
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates == Plates { button });
    const Puzzle puzzle = editor.documentToPuzzle();
    const auto path = project.source / "buttons.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    const Puzzle reloaded = Puzzle::loadFromFile(path);
    CHECK(reloaded.plateAt(button) == TileType::Button);
    CHECK(reloaded.gateAt(gate)->pressurePlates == puzzle.gateAt(gate)->pressurePlates);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates ==
        (Plates { button, pressure }));
}

void testButtonPlacementsKeepLinksThroughRotationStackingAndSave()
{
    TEST("buttonPlacementsKeepLinksThroughRotationStackingAndSave");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(7, 3, false);
    constexpr std::array buttons { TileType::ButtonNorth, TileType::ButtonEast,
        TileType::ButtonSouth, TileType::ButtonWest };
    const Vec3 red { 0.9f, 0.1f, 0.2f };
    const Vec3 blue { 0.1f, 0.2f, 0.9f };
    const GridPosition3 gate { 5, 1, 1 };
    Plates sources;
    editor.setActiveLinkColor(red);
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        sources.push_back({ static_cast<int>(index + 1), 1, 1 });
        CHECK(editor.setCell(sources.back(), buttons[index]));
    }
    CHECK(editor.setCell(gate, TileType::Gate));
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates == sources);
    editor.setActiveLinkColor(blue);
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        CHECK(editor.setCell(sources[index], TileType::Knight));
        CHECK(editor.setCell(sources[index], buttons[(index + 1) % buttons.size()]));
        CHECK(editor.linkColorAt(sources[index]) == std::optional<Vec3>(red));
        CHECK(editor.documentToPuzzle().plateAt(sources[index]) ==
            buttons[(index + 1) % buttons.size()]);
    }
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates == sources);
    CHECK(editor.setCell(sources.front(), TileType::Air));
    CHECK(editor.pickTile(sources.front()) == TileType::ButtonEast);
    CHECK(editor.selectedTile() == TileType::ButtonEast);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][1] == tileTypeToChar(TileType::Knight));
    CHECK(editor.documentToPuzzle().plateAt(sources.front()) == TileType::ButtonEast);
    CHECK(editor.tryRedoEdit());
    const auto path = project.source / "directional-buttons.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    const Puzzle reloaded = Puzzle::loadFromFile(path);
    CHECK(reloaded.gateAt(gate)->pressurePlates == sources);
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        CHECK(reloaded.plateAt(sources[index]) == buttons[(index + 1) % buttons.size()]);
    }
    auto loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.documentToPuzzle().gateAt(gate)->pressurePlates == sources);
}

void testLeverPlacementsKeepLinksThroughConversionRotationAndSave()
{
    TEST("leverPlacementsKeepLinksThroughConversionRotationAndSave");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(7, 3, false);
    constexpr std::array levers { TileType::LeverNorth, TileType::LeverEast,
        TileType::LeverSouth, TileType::LeverWest };
    const Vec3 red { 0.9f, 0.1f, 0.2f };
    const Vec3 blue { 0.1f, 0.2f, 0.9f };
    const GridPosition3 gate { 5, 1, 1 };
    Plates sources;
    editor.setActiveLinkColor(red);
    for (std::size_t index = 0; index < levers.size(); ++index) {
        sources.push_back({ static_cast<int>(index + 1), 1, 1 });
        CHECK(editor.setCell(sources.back(),
            index % 2 == 0 ? TileType::PressurePlate : TileType::ButtonEast));
    }
    CHECK(editor.setCell(gate, TileType::Gate));
    editor.setActiveLinkColor(blue);
    for (std::size_t index = 0; index < levers.size(); ++index) {
        CHECK(editor.setCell(sources[index], levers[index]));
        CHECK(editor.linkColorAt(sources[index]) == std::optional<Vec3>(red));
    }
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates == sources);
    CHECK(editor.setCell(sources[1], TileType::Knight));
    CHECK(editor.setCell(sources[1], TileType::LeverWest));
    CHECK(editor.documentPlateAt(sources[1]) == TileType::LeverWest);
    CHECK(editor.linkColorAt(sources[1]) == std::optional<Vec3>(red));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentPlateAt(sources[1]) == TileType::LeverEast);
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Knight));
    CHECK(editor.documentToPuzzle().gateAt(gate)->pressurePlates == sources);
    CHECK(editor.pickTile(sources[3]) == TileType::LeverWest);
    CHECK(editor.selectedTile() == TileType::LeverWest);
    const auto path = project.source / "levers.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    const Puzzle reloaded = Puzzle::loadFromFile(path);
    CHECK(reloaded.gateAt(gate)->pressurePlates == sources);
    for (std::size_t index = 0; index < levers.size(); ++index) {
        CHECK(reloaded.plateAt(sources[index]) == levers[index]);
    }
    auto loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.documentToPuzzle().gateAt(gate)->pressurePlates == sources);
}

void testExplicitLinksBecomeColorGroupsOnLoad()
{
    TEST("explicitLinksBecomeColorGroupsOnLoad");
    TemporaryProject project;
    std::filesystem::create_directories(project.source / "puzzles");
    const std::filesystem::path path =
        project.source / "puzzles/puzzle0.scr";
    const auto write = [&](const std::string& records) {
        std::ofstream file(path);
        file << records << "\n@layer 0\n.......\n\n@layer 1\nQPPGG..\n";
    };
    const GridPosition3 first { 1, 0, 1 };
    const GridPosition3 second { 2, 0, 1 };
    const GridPosition3 gateA { 3, 0, 1 };
    const GridPosition3 gateB { 4, 0, 1 };

    // Two gates authored with the same color but different plates get
    // distinct colors, so the links survive a save unchanged.
    write(
        "@gate {\"cell\":[3,0,1],\"color\":[1.0,0.72,0.12],\"plates\":[[1,0,1]]}\n"
        "@gate {\"cell\":[4,0,1],\"color\":[1.0,0.72,0.12],\"plates\":[[2,0,1]]}");
    PuzzleEditor editor = makeEditor(project);
    CHECK(editor.loadDocument(path, false));
    CHECK(editor.status().find("distinct colors") != std::string::npos);
    CHECK(!linkColors::same(
        editor.gates()[0].color, editor.gates()[1].color));
    CHECK(editor.linkColorAt(first) == editor.linkColorAt(gateA));
    CHECK(editor.linkColorAt(second) == editor.linkColorAt(gateB));
    {
        const Puzzle puzzle = editor.documentToPuzzle();
        CHECK(puzzle.gateAt(gateA)->pressurePlates == Plates { first });
        CHECK(puzzle.gateAt(gateB)->pressurePlates == Plates { second });
    }

    // Links colors cannot express are regrouped, and the editor says so.
    write(
        "@gate {\"cell\":[3,0,1],\"color\":[1.0,0.72,0.12],\"plates\":[[1,0,1],[2,0,1]]}\n"
        "@gate {\"cell\":[4,0,1],\"color\":[0.2,0.4,1.0],\"plates\":[[1,0,1]]}");
    PuzzleEditor regrouped = makeEditor(project);
    CHECK(regrouped.loadDocument(path, false));
    CHECK(regrouped.status().find("Check the links") != std::string::npos);

    // Links that already match their colors load untouched.
    write(
        "@gate {\"cell\":[3,0,1],\"color\":[1.0,0.72,0.12],\"plates\":[[1,0,1],[2,0,1]]}\n"
        "@gate {\"cell\":[4,0,1],\"color\":[1.0,0.72,0.12],\"plates\":[[1,0,1],[2,0,1]]}");
    PuzzleEditor shared = makeEditor(project);
    CHECK(shared.loadDocument(path, false));
    CHECK(shared.status().find("distinct colors") == std::string::npos);
    CHECK(shared.linkGroups().size() == 1);
    CHECK(shared.gates()[0].color == Vec3({ 1.0f, 0.72f, 0.12f }));
}

void testMovableObjectsJoinColorGroupsAndKeepLinksWhenMoved()
{
    TEST("movableObjectsJoinColorGroupsAndKeepLinksWhenMoved");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(5, 2, false);

    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    const GridPosition3 first { 1, 0, 1 };
    const GridPosition3 second { 3, 0, 1 };
    const GridPosition3 movedFirst { 1, 1, 1 };
    CHECK(editor.setCell(first, TileType::Rock));
    CHECK(editor.setCell(second, TileType::Ice));
    CHECK(!editor.objectLinkColorAt(first));

    editor.setActiveLinkColor(blue);
    CHECK(editor.paintLinkColorAt({ first.x, first.y, 0 }));
    CHECK(editor.paintLinkColorAt({ second.x, second.y, 0 }));
    CHECK(editor.objectLinks().size() == 2);
    CHECK(editor.objectLinkColorAt(first) == std::optional<Vec3>(blue));
    CHECK(editor.objectLinkColorAt(second) == std::optional<Vec3>(blue));
    CHECK(editor.linkGroups().size() == 1);
    if (!editor.linkGroups().empty()) {
        CHECK(editor.linkGroups()[0].objects == (Plates { first, second }));
    }
    CHECK(editor.documentToPuzzle().movablesAreLinked(0, 1));

    CHECK(editor.beginMove(first));
    CHECK(editor.moveObject(movedFirst));
    CHECK(!editor.objectLinkColorAt(first));
    CHECK(editor.objectLinkColorAt(movedFirst) == std::optional<Vec3>(blue));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.objectLinkColorAt(first) == std::optional<Vec3>(blue));
    CHECK(!editor.objectLinkColorAt(movedFirst));

    const std::filesystem::path path =
        project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    CHECK(readFile(path).find("@objectlink ") != std::string::npos);
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.objectLinks() == editor.objectLinks());
    CHECK(loaded.documentToPuzzle().movablesAreLinked(0, 1));

    CHECK(loaded.setCell(first, TileType::Air));
    CHECK(!loaded.objectLinkColorAt(first));
    CHECK(loaded.objectLinks().size() == 1);
}

void testHeroesOfOneKindJoinAGroup()
{
    TEST("heroesOfOneKindJoinAGroup");
    using Kind = PuzzleEditor::LinkEndpointKind;
    TemporaryProject project;
    PuzzleEditor editor;
    editor.enableExplicitLinkEditing();
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(6, 3, false);
    const GridPosition3 first { 1, 0, 1 }, second { 3, 0, 1 }, thief { 4, 0, 1 }, rock { 5, 0, 1 };
    const GridPosition3 plate { 1, 2, 1 };
    CHECK(editor.setCell(first, TileType::Rogue));
    CHECK(editor.setCell(second, TileType::Rogue));
    CHECK(editor.setCell(thief, TileType::Thief));
    CHECK(editor.setCell(rock, TileType::Rock));
    CHECK(!editor.connectLinkEndpoints({ first, Kind::Object }, { thief, Kind::Object }));
    CHECK(!editor.connectLinkEndpoints({ first, Kind::Object }, { rock, Kind::Object }));
    CHECK(editor.objectLinks().empty());
    CHECK(editor.connectLinkEndpoints({ first, Kind::Object }, { second, Kind::Object }));
    CHECK(editor.objectLinks().size() == 2);
    const Vec3 group = editor.objectLinkColorAt(first).value_or(Vec3 {});
    CHECK(!editor.assignLinkEndpoint({ rock, Kind::Object }, group));

    const auto path = project.source / "puzzles/puzzle0.scr";
    CHECK_MESSAGE(editor.saveDocument(path), editor.status().c_str());
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.objectLinks() == editor.objectLinks());

    // A move and a resize take the link along; another hero in its place ends it.
    CHECK(editor.beginMove(second));
    CHECK(editor.moveObject({ 3, 1, 1 }));
    CHECK(editor.objectLinkColorAt({ 3, 1, 1 }) == std::optional<Vec3>(group));
    CHECK(editor.tryUndoEdit());
    // The plate under a hero is what a click links first.
    CHECK(editor.setCell(plate, TileType::PressurePlate));
    CHECK(editor.setCell(plate, TileType::Rogue));
    CHECK(editor.linkEndpointAt(plate) == PuzzleEditor::LinkEndpoint({ plate, Kind::Source }));
    CHECK(editor.linkEndpointAt(first) == PuzzleEditor::LinkEndpoint({ first, Kind::Object }));
    CHECK(editor.setCell(first, TileType::Thief));
    CHECK(!editor.objectLinkColorAt(first));
    CHECK(editor.setCell(second, TileType::Air));
    CHECK(editor.objectLinks().empty());
}

void testUnitsAndMirrorsStackOnPlates()
{
    TEST("unitsAndMirrorsStackOnPlates");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(6, 3, false);
    const auto top = [&](GridPosition3 cell) {
        return charToTileType(editor.documentLayers()
            [static_cast<std::size_t>(cell.z)]
            [static_cast<std::size_t>(cell.y)]
            [static_cast<std::size_t>(cell.x)]).value_or(TileType::Air);
    };

    // Unit painted onto a rotator: the rotator (and its record) stay beneath.
    const GridPosition3 rotatorCell { 2, 1, 1 };
    const GridPosition3 plate { 1, 1, 1 };
    CHECK(editor.setCell(plate, TileType::PressurePlate));
    CHECK(editor.setCell(rotatorCell, TileType::RotatorClockwise));
    const Vec3 linkColor = editor.rotators()[0].color;
    CHECK(editor.linkedPressurePlates(linkColor) == Plates { plate });
    CHECK(editor.setCell(rotatorCell, TileType::MagicMirrorNorthWest));
    CHECK(top(rotatorCell) == TileType::MagicMirrorNorthWest);
    const std::vector<Puzzle::Plate> expectedPlates {
        { .cell = rotatorCell, .tile = TileType::RotatorClockwise },
    };
    CHECK(editor.coveredPlates() == expectedPlates);
    CHECK(editor.documentPlateAt(rotatorCell) == TileType::RotatorClockwise);
    CHECK(editor.rotators().size() == 1);
    CHECK(editor.rotators()[0].color == linkColor);
    // Repainting a movable mirror gives it the active object link color.
    CHECK(editor.setCell(rotatorCell, TileType::MagicMirrorNorthWest));
    // Once linked, painting the same stack again changes nothing.
    CHECK(!editor.setCell(rotatorCell, TileType::MagicMirrorNorthWest));
    // Replacing the occupant keeps the plate.
    CHECK(editor.setCell(rotatorCell, TileType::Rock));
    CHECK(top(rotatorCell) == TileType::Rock);
    CHECK(editor.documentPlateAt(rotatorCell) == TileType::RotatorClockwise);
    // Swapping the plate beneath keeps the occupant and the rotator record.
    CHECK(editor.setCell(rotatorCell, TileType::RotatorCounterClockwise));
    CHECK(top(rotatorCell) == TileType::Rock);
    CHECK(editor.documentPlateAt(rotatorCell) ==
        TileType::RotatorCounterClockwise);
    CHECK(editor.rotators().size() == 1);

    // A plate painted under an existing unit slides beneath it, and a covered
    // pressure plate can still be linked.
    const GridPosition3 heroCell { 4, 1, 1 };
    CHECK(editor.setCell(heroCell, TileType::Rogue));
    CHECK(editor.setCell(heroCell, TileType::PressurePlate));
    CHECK(top(heroCell) == TileType::Rogue);
    CHECK(editor.documentPlateAt(heroCell) == TileType::PressurePlate);
    CHECK(editor.linkedPressurePlates(linkColor) == (Plates { plate, heroCell }));

    const Puzzle puzzle = editor.documentToPuzzle();
    CHECK(puzzle.coveredPlates().size() == 2);
    CHECK(puzzle.tileAt({ 4, 1, 1 }) == TileType::PressurePlate);
    CHECK(puzzle.tileAt({ 2, 1, 1 }) == TileType::RotatorCounterClockwise);

    const std::filesystem::path path =
        project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.coveredPlates() == editor.coveredPlates());
    CHECK(loaded.rotators() == editor.rotators());

    // Erasing lifts the unit off and leaves the plate; erasing again removes
    // the plate and its links.
    CHECK(loaded.setCell(heroCell, TileType::Air));
    CHECK(loaded.coveredPlates().size() == 1);
    CHECK(loaded.documentLayers()[1][1][4] ==
        tileTypeToChar(TileType::PressurePlate));
    CHECK(loaded.linkedPressurePlates(linkColor).size() == 2);
    CHECK(loaded.setCell(heroCell, TileType::Air));
    CHECK(loaded.linkedPressurePlates(linkColor) == Plates { plate });
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.coveredPlates() == editor.coveredPlates());

    // Painting a non-stacking tile replaces the whole stack.
    CHECK(loaded.setCell(rotatorCell, TileType::Wall));
    CHECK(loaded.coveredPlates().size() == 1);
    CHECK(loaded.rotators().empty());

    // Moving a unit onto a free plate stacks it; moving it off again leaves
    // the plate behind.
    PuzzleEditor mover = makeEditor(project);
    mover.newDocument(6, 3, false);
    CHECK(mover.setCell({ 1, 1, 1 }, TileType::Rock));
    CHECK(mover.setCell({ 3, 1, 1 }, TileType::End));
    CHECK(mover.beginMove({ 1, 1, 1 }));
    CHECK(mover.moveObject({ 3, 1, 1 }));
    CHECK(mover.documentPlateAt({ 3, 1, 1 }) == TileType::End);
    CHECK(mover.coveredPlates().size() == 1);
    CHECK(mover.beginMove({ 3, 1, 1 }));
    CHECK(mover.moveObject({ 4, 1, 1 }));
    CHECK(mover.coveredPlates().empty());
    CHECK(mover.documentLayers()[1][1][3] == tileTypeToChar(TileType::End));
    CHECK(mover.documentLayers()[1][1][4] == tileTypeToChar(TileType::Rock));
    // Plates cannot be moved on top of anything.
    CHECK(mover.beginMove({ 3, 1, 1 }));
    CHECK(!mover.moveObject({ 4, 1, 1 }));
}

void testUnitsGoUnderGrates()
{
    TEST("unitsGoUnderGrates");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(6, 3, false);
    const GridPosition3 cell { 2, 1, 1 }, other { 4, 1, 1 };
    const auto top = [&](GridPosition3 at) { return Puzzle::authoredTile(editor.documentLayers(), at); };
    const auto barred = [&](GridPosition3 at) {
        return top(at) == TileType::GrateFloor ||
            contains(editor.fences(), Puzzle::Fence { at, TileType::GrateFloor });
    };
    // In either order, and with a plate below the unit.
    CHECK(editor.setCell(cell, TileType::GrateFloor));
    CHECK(top(cell) == TileType::GrateFloor && editor.fences().empty());
    CHECK(editor.setCell(cell, TileType::Rock));
    CHECK(top(cell) == TileType::Rock && barred(cell));
    CHECK(editor.setCell(cell, TileType::PressurePlate));
    CHECK(top(cell) == TileType::Rock && barred(cell) && editor.documentPlateAt(cell) == TileType::PressurePlate);
    CHECK(editor.setCell(other, TileType::Crystal));
    CHECK(editor.setCell(other, TileType::GrateFloor));
    CHECK(top(other) == TileType::Crystal && barred(other));
    CHECK(!editor.setCell(other, TileType::GrateFloor));
    CHECK(editor.documentToPuzzle().hasGrate(cell));

    // Saving keeps them, and undo takes one step at a time.
    const std::filesystem::path path = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.fences() == editor.fences() && loaded.coveredPlates() == editor.coveredPlates());
    CHECK(editor.tryUndoEdit());
    CHECK(top(other) == TileType::Crystal && !barred(other));
    CHECK(editor.tryRedoEdit());

    // A unit moves out from under one and in under another.
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::GrateFloor));
    CHECK(editor.beginMove(other));
    CHECK(editor.moveObject({ 1, 1, 1 }));
    CHECK(top(other) == TileType::GrateFloor);
    CHECK(top({ 1, 1, 1 }) == TileType::Crystal && barred({ 1, 1, 1 }));

    // Erasing takes the unit, then the plate, and the grate last. The grate
    // brush takes only the grate.
    editor.setSelectedTile(TileType::Rock);
    CHECK(editor.eraseCell(cell) && top(cell) == TileType::PressurePlate && barred(cell));
    CHECK(editor.eraseCell(cell) && top(cell) == TileType::GrateFloor && editor.fences().size() == 1);
    CHECK(editor.eraseCell(cell) && top(cell) == TileType::Air);
    editor.setSelectedTile(TileType::GrateFloor);
    CHECK(editor.eraseCell({ 1, 1, 1 }));
    CHECK(top({ 1, 1, 1 }) == TileType::Crystal && !barred({ 1, 1, 1 }));
    // Ground takes the whole cell.
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::GrateFloor));
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Ground));
    CHECK(editor.fences().empty() && top({ 1, 1, 1 }) == TileType::Ground);
}

void testGemsAndReceiversKeepStacksThroughEditingAndSaving()
{
    TEST("gemsAndReceiversKeepStacksThroughEditingAndSaving");
    TemporaryProject project;
    PuzzleEditor editor;
    editor.enableExplicitLinkEditing();
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(7, 3, false);
    const GridPosition3 first { 1, 1, 1 }, second { 3, 1, 1 }, empty { 5, 1, 1 };
    // Both painting orders preserve the receiver beneath the gem.
    CHECK(editor.setCell(first, TileType::GemReceiver));
    CHECK(editor.setCell(first, TileType::Gem));
    CHECK(editor.setCell(second, TileType::Gem));
    CHECK(editor.setCell(second, TileType::GemReceiver));
    CHECK(editor.setCell(empty, TileType::GemReceiver));
    CHECK(editor.coveredPlates().size() == 2);
    CHECK(editor.documentPlateAt(first) == TileType::GemReceiver);
    CHECK(editor.documentPlateAt(second) == TileType::GemReceiver);
    CHECK(editor.documentPlateAt(empty) == TileType::GemReceiver);
    CHECK(editor.documentLayers()[1][1][1] == tileTypeToChar(TileType::Gem));
    CHECK(editor.documentLayers()[1][1][3] == tileTypeToChar(TileType::Gem));
    CHECK(!editor.linkEndpointAt(empty));
    CHECK(editor.pressurePlateColors().empty());
    CHECK(editor.pickTile(first) == TileType::Gem);
    CHECK(editor.pickTile(empty) == TileType::GemReceiver);
    const auto authored = editor.documentDefinition();
    const auto path = project.source / "gems.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    PuzzleEditor loaded;
    loaded.enableExplicitLinkEditing();
    loaded.initialize(project.source, project.runtime, {});
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.documentDefinition() == authored);
    CHECK(loaded.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::GemReceiver);
    CHECK(loaded.documentToPuzzle().tileAt({ 3, 1, 1 }) == TileType::GemReceiver);
    CHECK(loaded.documentToPuzzle().tileAt({ 5, 1, 1 }) == TileType::GemReceiver);
    CHECK(loaded.beginMove(first));
    CHECK(loaded.moveObject(empty));
    CHECK(loaded.documentLayers()[1][1][1] == tileTypeToChar(TileType::GemReceiver));
    CHECK(loaded.documentLayers()[1][1][5] == tileTypeToChar(TileType::Gem));
    CHECK(loaded.documentPlateAt(empty) == TileType::GemReceiver);
    const auto moved = loaded.documentDefinition();
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.documentDefinition() == authored);
    CHECK(loaded.tryRedoEdit());
    CHECK(loaded.documentDefinition() == moved);
    CHECK(loaded.eraseCell(empty));
    CHECK(loaded.documentLayers()[1][1][5] == tileTypeToChar(TileType::GemReceiver));
    CHECK(loaded.eraseCell(empty));
    CHECK(loaded.documentLayers()[1][1][5] == tileTypeToChar(TileType::Air));
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.documentDefinition() == moved);
}

void testCrumblingFloorBrushReplacesGroundAndKeepsRotation()
{
    TEST("crumblingFloorBrushReplacesGroundAndKeepsRotation");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(3, 1, false);
    const GridPosition3 cell { 1, 0, 0 };
    editor.setSelectedTile(TileType::CrumblingFloor);
    editor.rotateSelectedTile(1);
    CHECK(editor.paintCell(cell));
    CHECK(editor.pickTile(cell) == TileType::CrumblingFloor);
    CHECK(editor.documentToPuzzle().isWalkable({ 1, 0, 1 }));
    CHECK(editor.tileRotationQuarterTurns(cell) == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().tileAt({ 1, 0, 0 }) == TileType::Ground);
    CHECK(editor.tryRedoEdit());
    const auto path = project.source / "bridge.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    CHECK(Puzzle::loadDefinitionFromFile(path) == editor.documentDefinition());
}

void testPowerupsKeepFloorPlacementThroughEditingAndSaving()
{
    TEST("powerupsKeepFloorPlacementThroughEditingAndSaving");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(7, 3, false);
    const GridPosition3 hero { 1, 1, 1 }, rock { 3, 1, 1 }, empty { 5, 1, 1 };
    CHECK(editor.setCell(hero, TileType::Rogue));
    CHECK(editor.setCell(hero, TileType::PowerupForcePush));
    CHECK(editor.setCell(rock, TileType::PowerupRotator));
    CHECK(editor.setCell(rock, TileType::Rock));
    CHECK(editor.setCell(empty, TileType::PowerupForcePush));
    CHECK(editor.coveredPlates().size() == 2);
    CHECK(editor.documentPlateAt(hero) == TileType::PowerupForcePush);
    CHECK(editor.documentPlateAt(rock) == TileType::PowerupRotator);
    CHECK(editor.rotators().empty());
    CHECK(editor.pickTile(empty) == TileType::PowerupForcePush);
    CHECK(!editor.linkEndpointAt(empty));
    CHECK(editor.pressurePlateColors().empty());
    const auto authored = editor.documentDefinition();
    const auto path = project.source / "powerups.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.documentDefinition() == authored);
    CHECK(loaded.documentToPuzzle().powerups().size() == 3);
    CHECK(loaded.eraseCell(hero));
    CHECK(loaded.documentLayers()[1][1][1] == tileTypeToChar(TileType::PowerupForcePush));
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.documentDefinition() == authored);
    CHECK(loaded.beginMove(rock));
    CHECK(loaded.moveObject(empty));
    CHECK(loaded.documentLayers()[1][1][3] == tileTypeToChar(TileType::PowerupRotator));
    CHECK(loaded.documentPlateAt(empty) == TileType::PowerupForcePush);
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.documentDefinition() == authored);
}

void testGateStartOpenIsAnUndoableGateSetting()
{
    TEST("gateStartOpenIsAnUndoableGateSetting");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(6, 3, false);

    const GridPosition3 plate { 1, 1, 1 };
    const GridPosition3 gate { 3, 1, 1 };
    CHECK(editor.setCell(plate, TileType::PressurePlate));
    CHECK(editor.setCell(gate, TileType::Gate));
    CHECK(editor.gates().size() == 1);
    CHECK(!editor.gates()[0].startOpen);

    CHECK(editor.setGateStartOpen(0, true));
    CHECK(editor.gates()[0].startOpen);
    CHECK(!editor.setGateStartOpen(0, true));
    CHECK(!editor.setGateStartOpen(1, true));
    CHECK(editor.documentToPuzzle().gateAt(gate)->startOpen);

    CHECK(editor.tryUndoEdit());
    CHECK(!editor.gates()[0].startOpen);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.gates()[0].startOpen);

    // Moving the gate keeps the setting.
    const GridPosition3 moved { 4, 1, 1 };
    CHECK(editor.beginMove(gate));
    CHECK(editor.moveObject(moved));
    CHECK(editor.gates().size() == 1);
    CHECK(editor.gates()[0].cell == moved);
    CHECK(editor.gates()[0].startOpen);
}

void testRedEmitterColorsGateWithoutChangingSignalWires()
{
    TEST("redEmitterColorsGateWithoutChangingSignalWires");
    using Kind = PuzzleEditor::LinkEndpointKind;
    TemporaryProject project;
    PuzzleEditor editor;
    editor.enableExplicitLinkEditing();
    editor.initialize(project.source, project.runtime, {});
    editor.newDocument(8, 3, false);
    const GridPosition3 emitter { 0, 1, 1 }, gate { 2, 1, 1 }, otherGate { 3, 1, 1 };
    const GridPosition3 source { 4, 1, 1 }, enemy { 5, 1, 1 }, elevator { 6, 1, 1 };
    const GridPosition3 otherBeam { 7, 1, 1 };
    CHECK(editor.setCell(emitter, TileType::PressurePlate));
    CHECK(editor.setCell(emitter, TileType::BeamEmitterRedEast));
    CHECK(editor.setCell(gate, TileType::Gate));
    CHECK(editor.setCell(otherGate, TileType::Gate));
    CHECK(editor.setCell(source, TileType::PressurePlate));
    CHECK(editor.setCell(enemy, TileType::EnemyGate));
    CHECK(editor.setCell(elevator, TileType::Elevator));
    CHECK(editor.setCell(otherBeam, TileType::BeamEmitterBlueEast));
    CHECK(editor.connectLinkEndpoints({ source, Kind::Source }, { gate, Kind::Device }));
    CHECK(editor.connectLinkEndpoints({ source, Kind::Source }, { otherGate, Kind::Device }));
    CHECK(!editor.connectLinkEndpoints({ source, Kind::Source }, { elevator, Kind::Device }));
    const auto before = editor.documentDefinition();
    const Vec3 red = config::beamLightColor(BeamColor::Red);
    CHECK(editor.linkEndpointAt(emitter) == PuzzleEditor::LinkEndpoint({ emitter, Kind::GateColor }));
    CHECK(editor.linkEndpointAt(otherBeam) == PuzzleEditor::LinkEndpoint({ otherBeam, Kind::Object }));
    CHECK(editor.hasLinkEndpoint({ emitter, Kind::Object }));
    CHECK(!editor.hasLinkEndpoint({ otherBeam, Kind::GateColor }));
    CHECK(editor.linkEndpointColor({ emitter, Kind::GateColor }) == red);
    CHECK(editor.connectLinkEndpoints({ emitter, Kind::GateColor }, { gate, Kind::Device }));
    auto expected = before;
    std::ranges::find(expected.gates, gate, &Puzzle::Gate::cell)->color = red;
    CHECK(editor.documentDefinition() == expected);
    CHECK(editor.linkSourcesForDevice(gate) == std::vector<GridPosition3> { source });

    // The beam is a fixed color reference, not an editable link group.
    CHECK(!editor.assignLinkEndpoint({ emitter, Kind::GateColor }, editor.gates()[1].color));
    CHECK(!editor.createLinkGroup({ emitter, Kind::GateColor }, "Beam group"));
    CHECK(!editor.recolorLinkGroup({ emitter, Kind::GateColor }, { 0.0f, 0.0f, 1.0f }));
    CHECK(!editor.disconnectLinkEndpoint({ emitter, Kind::GateColor }));
    CHECK(!editor.connectLinkEndpoints({ emitter, Kind::GateColor }, { enemy, Kind::Device }));
    CHECK(!editor.connectLinkEndpoints({ emitter, Kind::GateColor }, { elevator, Kind::Device }));
    CHECK(!editor.connectLinkEndpoints({ emitter, Kind::GateColor }, { source, Kind::Source }));
    CHECK(!editor.connectLinkEndpoints({ emitter, Kind::GateColor }, { gate, Kind::Device }));
    CHECK(editor.documentDefinition() == expected);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == before);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentDefinition() == expected);
    CHECK(editor.connectLinkEndpoints({ otherGate, Kind::Device }, { emitter, Kind::GateColor }));
    std::ranges::find(expected.gates, otherGate, &Puzzle::Gate::cell)->color = red;
    CHECK(editor.documentDefinition() == expected);
    const auto path = project.source / "red-gates.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    CHECK(Puzzle::loadDefinitionFromFile(path) == expected);
}

void testEnemyGateEditingPersistsAndIgnoresPlateColors()
{
    TEST("enemy gate editing persists and ignores plate colors");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(6, 3, false);
    const GridPosition3 gate { 3, 1, 1 };
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::PressurePlate));
    CHECK(editor.setCell(gate, TileType::EnemyGate));
    CHECK(editor.gates().size() == 1);
    CHECK(editor.gates()[0].enemyGate);
    CHECK(!editor.linkColorAt(gate));
    CHECK(!editor.setLinkColor(gate, { 0.2f, 0.3f, 0.4f }));
    CHECK(editor.linkGroups()[0].gates.empty());
    CHECK(editor.documentToPuzzle().gates()[0].pressurePlates.empty());
    CHECK(editor.setGateStartOpen(0, true));
    CHECK(editor.tryUndoEdit());
    CHECK(!editor.gates()[0].startOpen);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.gates()[0].startOpen);
    const GridPosition3 moved { 4, 1, 1 };
    CHECK(editor.beginMove(gate));
    CHECK(editor.moveObject(moved));
    CHECK(editor.gates()[0].cell == moved);
    CHECK(editor.gates()[0].enemyGate && editor.gates()[0].startOpen);
    const auto parsed = Puzzle::parseDefinition(Puzzle::serializeDefinition(editor.documentDefinition()), "enemy gate editor round trip");
    CHECK(parsed.gates == editor.gates());
    CHECK(editor.setCell(moved, TileType::Gate));
    CHECK(editor.gates().size() == 1 && !editor.gates()[0].enemyGate);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.gates()[0].enemyGate);
    CHECK(editor.setCell(moved, TileType::Air));
    CHECK(editor.gates().empty());
}

void testElevatorStopsPersistAndFollowEditorCommands()
{
    TEST("elevatorStopsPersistAndFollowEditorCommands");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(6, 3, false);

    const GridPosition3 plate { 1, 1, 1 }, lift { 3, 1, 1 };
    CHECK(editor.setCell(plate, TileType::PressurePlate));
    CHECK(editor.setCell(lift, TileType::Elevator));
    CHECK(editor.elevators().size() == 1);
    CHECK(editor.elevators()[0].cell == lift);
    CHECK(editor.elevators()[0].levels == (std::vector<int> { 1, 2 }));
    CHECK(editor.documentDepth() == 3);
    CHECK(!editor.linkEndpointAt(lift));
    CHECK(!editor.linkColorAt(lift));
    CHECK(!editor.setLinkColor(lift, editor.activeLinkColor()));
    CHECK(editor.devicesDrivenBy(plate).empty());
    CHECK(!editor.documentToPuzzle().pressurePlateLinkColor(plate));
    CHECK(!editor.setCell(lift, TileType::Elevator));

    editor.setActiveLayer(2);
    editor.addLayerAbove();
    CHECK(editor.setElevatorLevels(0, { 1, 3 }));
    CHECK(!editor.setElevatorLevels(0, { 2, 3 }));
    CHECK(!editor.setElevatorLevels(0, { 1, 4 }));
    CHECK(!editor.setElevatorLevels(0, { 1, 1 }));
    CHECK(!editor.setElevatorLevels(0, { 1, 2, 3 }));
    CHECK(!editor.setElevatorLevels(0, { 1 }));
    CHECK(!editor.setElevatorLevels(0, {}));
    CHECK(!editor.setElevatorLevels(0, { 1, 3 }));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.elevators()[0].levels == (std::vector<int> { 1, 2 }));
    CHECK(editor.tryRedoEdit());

    // The lift and its stops follow their layers. Deleting a destination
    // keeps the nearest surviving layer on that side.
    editor.setActiveLayer(0);
    editor.addLayerBelow();
    CHECK(editor.elevators()[0].cell == (GridPosition3 { 3, 1, 2 }));
    CHECK(editor.elevators()[0].levels == (std::vector<int> { 2, 4 }));
    editor.setActiveLayer(4);
    editor.deleteActiveLayer();
    CHECK(editor.elevators()[0].levels == (std::vector<int> { 2, 3 }));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.elevators()[0].cell == lift);

    // A passenger shares the lift cell. Moving the passenger away leaves
    // the lift and its authored destination in place.
    editor.setSelectedTile(TileType::Rock);
    CHECK(editor.resolveEditTarget({ 3, 1, 0 }, false, false) == lift);
    CHECK(editor.paintCell(lift));
    CHECK(editor.pickTile(lift) == TileType::Rock);
    CHECK(editor.documentPlateAt(lift) == TileType::Elevator);
    CHECK(editor.elevators()[0].levels == (std::vector<int> { 1, 3 }));
    CHECK(editor.beginMove(lift));
    CHECK(editor.moveObject({ 4, 1, 1 }));
    CHECK(editor.pickTile(lift) == TileType::Elevator);
    CHECK(editor.documentToPuzzle().elevatorAt(lift) != nullptr);
    CHECK(editor.tryUndoEdit());
    const auto copy = editor.copyRegion(lift, lift);
    CHECK(copy.has_value());
    if (!copy) return;
    CHECK(editor.pasteRegion({ 4, 1, 1 }, *copy));
    CHECK(editor.elevators().size() == 2);
    CHECK(editor.documentPlateAt({ 4, 1, 1 }) == TileType::Elevator);
    CHECK(editor.tryUndoEdit());

    const auto path = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.elevators() == editor.elevators());
    CHECK(loaded.documentPlateAt(lift) == TileType::Elevator);
    CHECK(loaded.eraseCell(lift));
    CHECK(loaded.pickTile(lift) == TileType::Elevator);
    CHECK(loaded.beginMove(lift));
    const GridPosition3 moved { 4, 1, 2 };
    CHECK(loaded.moveObject(moved));
    CHECK(loaded.elevators()[0].cell == moved);
    CHECK(loaded.elevators()[0].levels == (std::vector<int> { 2, 3 }));
    CHECK(loaded.setElevatorLevels(0, { 2, 1 }));
    CHECK(loaded.setCell(moved, TileType::Wall));
    CHECK(loaded.elevators().empty());
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.elevators()[0].levels == (std::vector<int> { 2, 1 }));

    // Painting under an existing unit preserves it, even on a one-layer
    // draft. Deleting the sole destination can only remove the platform.
    editor.loadDraft({ .layers = { { "Q " } } });
    const GridPosition3 start { 0, 0, 0 };
    editor.setSelectedTile(TileType::Elevator);
    CHECK(editor.resolveEditTarget(start, false, false) == start);
    CHECK(editor.paintCell(start));
    CHECK(editor.documentDepth() == 2);
    CHECK(editor.elevators().front().levels == (std::vector<int> { 0, 1 }));
    CHECK(editor.documentPlateAt(start) == TileType::Elevator);
    editor.setActiveLayer(1);
    editor.deleteActiveLayer();
    CHECK(editor.elevators().empty());
    CHECK(!editor.documentPlateAt(start));
    CHECK(editor.documentLayers()[0][0][0] == 'Q');
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentPlateAt(start) == TileType::Elevator);
}

void testMinecartRequiresStopAndPersistsRouteDirection()
{
    TEST("minecartRequiresStopAndPersistsRouteDirection");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(7, 3, false);

    const GridPosition3 plate { 1, 1, 1 };
    const GridPosition3 start { 3, 1, 1 };
    const GridPosition3 destination { 5, 1, 1 };
    CHECK(editor.setCell(plate, TileType::PressurePlate));
    CHECK(!editor.setCell(start, TileType::Minecart));
    CHECK(editor.setCell(start, TileType::RailStopEastWest));
    CHECK(editor.setCell(start, TileType::Minecart));
    CHECK(editor.minecarts().size() == 1);
    CHECK(editor.documentPlateAt(start) == TileType::RailStopEastWest);
    CHECK(editor.minecarts()[0].initialDirection == 1);
    CHECK(editor.setMinecartInitialDirection(0, 3));
    CHECK(!editor.setMinecartInitialDirection(0, 0));
    CHECK(editor.minecarts()[0].initialDirection == 3);
    const Vec3 color = editor.minecarts()[0].color;
    CHECK(editor.linkedPressurePlates(color) == Plates { plate });

    CHECK(editor.setCell({ 4, 1, 1 }, TileType::RailStraightEastWest));
    CHECK(editor.setCell(destination, TileType::RailStopEastWest));
    CHECK(editor.beginMove(start));
    CHECK(editor.moveObject(destination));
    CHECK(editor.minecarts()[0].cell == destination);
    CHECK(editor.minecarts()[0].initialDirection == 3);
    CHECK(editor.minecarts()[0].color == color);
    CHECK(editor.documentPlateAt(start) == TileType::RailStopEastWest);
    CHECK(editor.documentPlateAt(destination) == TileType::RailStopEastWest);

    const Puzzle puzzle = editor.documentToPuzzle();
    CHECK(puzzle.minecartAt(destination) != nullptr);
    CHECK(puzzle.minecartAt(destination)->pressurePlates == Plates { plate });

    const std::filesystem::path path =
        project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.minecarts() == editor.minecarts());

    // Moving onto a differently oriented stop keeps the cart record but
    // chooses a valid exit for the new rail orientation.
    const GridPosition3 verticalDestination { 5, 2, 1 };
    CHECK(loaded.setCell(verticalDestination, TileType::RailStopNorthSouth));
    CHECK(loaded.beginMove(destination));
    CHECK(loaded.moveObject(verticalDestination));
    CHECK(loaded.minecarts()[0].cell == verticalDestination);
    CHECK(loaded.minecarts()[0].initialDirection == 0);
    CHECK(loaded.documentToPuzzle().minecartAt(verticalDestination) != nullptr);

    // Replacing the stop beneath the cart replaces the whole invalid stack,
    // so an editor document can never retain a cart without a stop.
    CHECK(loaded.setCell(verticalDestination, TileType::PressurePlate));
    CHECK(loaded.minecarts().empty());
    CHECK(loaded.documentPlateAt(verticalDestination) == TileType::PressurePlate);
}

void testTileValidationAndMultipleHeroPlacement()
{
    TEST("tileValidationAndMultipleHeroPlacement");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(4, 3, false);

    editor.setCell({ 2, 1, 1 }, TileType::Ladder);
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Air));
    CHECK(editor.status().find("Ladders must") != std::string::npos);

    editor.setCell({ 1, 1, 1 }, TileType::Ground);
    editor.setCell({ 2, 1, 1 }, TileType::Ladder);
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Ladder));

    // Cells that the board has yet to grow to are not ground.
    CHECK(!editor.setCell({ 6, 1, 0 }, TileType::Ladder));
    CHECK(editor.documentWidth() == 4 && editor.status().find("Ladders must") != std::string::npos);
    CHECK(editor.setCell({ 4, 1, 0 }, TileType::Ladder) && editor.documentWidth() == 5);
    CHECK(editor.tryUndoEdit() && editor.documentWidth() == 4);

    editor.setCell({ 3, 2, 1 }, TileType::Rogue);
    editor.setCell({ 2, 2, 1 }, TileType::Knight);
    int heroCount = 0;
    for (const auto& layer : editor.documentLayers()) {
        for (const std::string& row : layer) {
            heroCount += static_cast<int>(std::ranges::count(
                row, tileTypeToChar(TileType::Rogue)));
            heroCount += static_cast<int>(std::ranges::count(
                row, tileTypeToChar(TileType::Knight)));
        }
    }
    CHECK(heroCount == 3);
    CHECK(editor.documentLayers()[1][2][3] == tileTypeToChar(TileType::Rogue));
    CHECK(editor.documentLayers()[1][2][2] == tileTypeToChar(TileType::Knight));
}

void testAddLayerBelowShiftsContentAndWaterAndIsUndoable()
{
    TEST("addLayerBelowShiftsContentAndWaterAndIsUndoable");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(2, 2, false);
    editor.setActiveLayer(0);
    editor.setWaterLayer(0);

    editor.addLayerBelow();
    CHECK(editor.documentDepth() == 3);
    CHECK(editor.activeLayer() == 0);
    CHECK(editor.waterLayer() == 1U);
    CHECK(editor.documentLayers()[0][0][0] ==
        tileTypeToChar(TileType::Air));
    CHECK(editor.documentLayers()[1][0][0] ==
        tileTypeToChar(TileType::Ground));
    CHECK(editor.documentLayers()[2][0][0] ==
        tileTypeToChar(TileType::Rogue));
    CHECK(editor.status() == "Added layer below.");

    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDepth() == 2);
    CHECK(editor.activeLayer() == 0);
    CHECK(editor.waterLayer() == 0U);
    CHECK(editor.documentLayers()[0][0][0] ==
        tileTypeToChar(TileType::Ground));
    CHECK(editor.documentLayers()[1][0][0] ==
        tileTypeToChar(TileType::Rogue));
}

void testNewLayerHasTheSizeOfTheBoard()
{
    TEST("newLayerHasTheSizeOfTheBoard");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(3, 2, false);
    // A size that was typed in but not applied yet.
    editor.setRequestedSize(5, 4);
    editor.addLayerAbove();
    CHECK(editor.documentLayers()[2] == std::vector<std::string>(2, std::string(3, tileTypeToChar(TileType::Air))));
}

void testDeletingALayerKeepsTheSelectedFlag()
{
    TEST("deletingALayerKeepsTheSelectedFlag");
    const char ground = tileTypeToChar(TileType::Ground);
    const char air = tileTypeToChar(TileType::Air);
    Puzzle::Definition board { .layers = { { std::string(3, ground) }, { std::string(3, ground) },
        { std::string(3, air) } } };
    board.selectors = { { .id = 1, .cell = { 0, 0, 1 } }, { .id = 2, .cell = { 1, 0, 2 } },
        { .id = 3, .cell = { 2, 0, 2 } } };
    PuzzleEditor editor;
    editor.loadDraft(board);
    CHECK(editor.selectSelector(1));
    editor.setActiveLayer(1);
    editor.deleteActiveLayer();
    CHECK((editor.selectors().size() == 2 && editor.selectedSelectorIndex() == std::size_t { 0 }));

    // The selected flag goes with its layer, and no other is selected instead.
    editor.loadDraft(board);
    CHECK(editor.selectSelector(0));
    editor.setActiveLayer(1);
    editor.deleteActiveLayer();
    CHECK(editor.selectors().size() == 2 && !editor.selectedSelectorIndex());
}

void testSaveLoadAndRuntimeMirror()
{
    TEST("saveLoadAndRuntimeMirror");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(5, 4, false);
    editor.setCell({ 2, 2, 1 }, TileType::Wall);

    const std::filesystem::path sourcePath = project.source / "puzzles/puzzle0.scr";
    const std::filesystem::path runtimePath = project.runtime / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(sourcePath));
    CHECK(std::filesystem::exists(sourcePath));
    CHECK(std::filesystem::exists(runtimePath));
    CHECK(!editor.dirty());

    editor.eraseCell({ 2, 2, 1 });
    CHECK(editor.dirty());
    CHECK(editor.loadDocument(sourcePath));
    CHECK(editor.documentLayers()[1][2][2] == tileTypeToChar(TileType::Wall));
    CHECK(!editor.dirty());

    const std::optional<Puzzle> draft = editor.beginDraftPlayback();
    CHECK(draft.has_value());
    CHECK(editor.playingDraft());
    CHECK(!editor.editingDocument());
}

void testCharacterSelectionPersistsAndIsUndoable()
{
    TEST("characterSelectionPersistsAndIsUndoable");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(3, 2, false);
    CHECK(editor.character() == CharacterType::Rogue);

    editor.setCharacter(CharacterType::Knight);
    CHECK(editor.character() == CharacterType::Knight);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.character() == CharacterType::Rogue);

    editor.setCharacter(CharacterType::Thief);
    CHECK(editor.character() == CharacterType::Thief);
    const std::filesystem::path sourcePath =
        project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(sourcePath));
    CHECK(readFile(sourcePath).find("@character") == std::string::npos);
    CHECK(readFile(sourcePath).find(tileTypeToChar(TileType::Thief)) !=
        std::string::npos);

    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(sourcePath));
    CHECK(loaded.character() == CharacterType::Thief);
    CHECK(loaded.documentToPuzzle().character() == CharacterType::Thief);

    loaded.setCharacter(CharacterType::Druid);
    CHECK(loaded.saveDocument(sourcePath));
    CHECK(readFile(sourcePath).find("@druid ") != std::string::npos);
    CHECK(loaded.loadDocument(sourcePath));
    CHECK(loaded.documentToPuzzle().character() == CharacterType::Druid);

    loaded.setCharacter(CharacterType::Witch);
    CHECK(loaded.character() == CharacterType::Witch);
    CHECK(loaded.saveDocument(sourcePath));
    PuzzleEditor witch = makeEditor(project);
    CHECK(witch.loadDocument(sourcePath));
    CHECK(witch.character() == CharacterType::Witch);
    CHECK(witch.documentToPuzzle().character() == CharacterType::Witch);

    witch.setCharacter(CharacterType::Cleric);
    CHECK(witch.character() == CharacterType::Cleric);
    CHECK(witch.saveDocument(sourcePath));
    CHECK(readFile(sourcePath).find("@cleric ") != std::string::npos);
    PuzzleEditor cleric = makeEditor(project);
    CHECK(cleric.loadDocument(sourcePath));
    CHECK(cleric.documentToPuzzle().character() == CharacterType::Cleric);
    cleric.setCharacter(CharacterType::Rogue);
    CHECK(cleric.tryUndoEdit());
    CHECK(cleric.character() == CharacterType::Cleric);
    cleric.setCharacter(CharacterType::Engineer);
    CHECK(cleric.character() == CharacterType::Engineer);
    CHECK(cleric.saveDocument(sourcePath));
    CHECK(readFile(sourcePath).find("@engineer ") != std::string::npos);
    PuzzleEditor engineer = makeEditor(project);
    CHECK(engineer.loadDocument(sourcePath));
    CHECK(engineer.documentToPuzzle().playerStarts()[0].character == CharacterType::Engineer);
    engineer.setCharacter(CharacterType::Knight);
    CHECK(engineer.tryUndoEdit());
    CHECK(engineer.character() == CharacterType::Engineer);
    engineer.setCharacter(CharacterType::Lorekeeper);
    CHECK(engineer.saveDocument(sourcePath));
    CHECK(readFile(sourcePath).find("@character lorekeeper") != std::string::npos);
    CHECK(engineer.loadDocument(sourcePath));
    CHECK(engineer.documentToPuzzle().character() == CharacterType::Lorekeeper);
}

void testAtomicSaveFailuresPreserveCommittedFilesAndExposeMirrorStaleness()
{
    TEST("atomicSaveFailuresPreserveCommittedFilesAndExposeMirrorStaleness");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(5, 4, false);

    const std::filesystem::path sourcePath =
        project.source / "puzzles/puzzle0.scr";
    const std::filesystem::path runtimePath =
        project.runtime / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(sourcePath));
    const auto initialRevision = editor.runtimePublicationRevision();
    const auto initialSourceRevision = editor.sourcePuzzleSaveRevision();
    CHECK(initialRevision > 0);
    CHECK(initialSourceRevision > 0);
    const std::string originalSource = readFile(sourcePath);
    const std::string originalMirror = readFile(runtimePath);

    editor.setCell({ 2, 2, 1 }, TileType::Wall);
    const std::filesystem::path sourceTemporary =
        sourcePath.string() + ".tmp";
    std::filesystem::create_directories(sourceTemporary);
    std::ofstream(sourceTemporary / "blocker.txt") << "blocked";

    const PuzzleEditor::SaveResult sourceFailure =
        editor.saveDocument(sourcePath);
    CHECK(sourceFailure.outcome == PuzzleEditor::SaveResult::Outcome::Failed);
    CHECK(!sourceFailure.sourceSaved());
    CHECK(!sourceFailure.mirrorStale());
    CHECK(readFile(sourcePath) == originalSource);
    CHECK(readFile(runtimePath) == originalMirror);
    CHECK(editor.runtimePublicationRevision() == initialRevision);
    CHECK(editor.sourcePuzzleSaveRevision() == initialSourceRevision);
    CHECK(editor.dirty());
    CHECK(editor.status().find("Failed to save") != std::string::npos);

    std::filesystem::remove_all(sourceTemporary);
    CHECK(editor.saveDocument(sourcePath));
    const auto revisionBeforeMirrorFailure = editor.runtimePublicationRevision();
    const auto sourceRevisionBeforeMirrorFailure = editor.sourcePuzzleSaveRevision();
    CHECK(revisionBeforeMirrorFailure == initialRevision + 1);
    CHECK(sourceRevisionBeforeMirrorFailure == initialSourceRevision + 1);
    const std::string sourceBeforeMirrorFailure = readFile(sourcePath);
    const std::string mirrorBeforeMirrorFailure = readFile(runtimePath);

    editor.setCell({ 3, 2, 1 }, TileType::CliffWall);
    const std::filesystem::path mirrorTemporary =
        runtimePath.string() + ".tmp";
    std::filesystem::create_directories(mirrorTemporary);
    std::ofstream(mirrorTemporary / "blocker.txt") << "blocked";

    const PuzzleEditor::SaveResult mirrorFailure =
        editor.saveDocument(sourcePath);
    CHECK(mirrorFailure.outcome ==
        PuzzleEditor::SaveResult::Outcome::SourceSavedMirrorStale);
    CHECK(!mirrorFailure.succeeded());
    CHECK(mirrorFailure.sourceSaved());
    CHECK(mirrorFailure.mirrorStale());
    CHECK(readFile(sourcePath) != sourceBeforeMirrorFailure);
    CHECK(readFile(runtimePath) == mirrorBeforeMirrorFailure);
    CHECK(editor.runtimePublicationRevision() == revisionBeforeMirrorFailure);
    CHECK(editor.sourcePuzzleSaveRevision() == sourceRevisionBeforeMirrorFailure + 1);
    CHECK(editor.loadedDocumentPath() == sourcePath);
    CHECK(editor.dirty());
    CHECK(editor.status().find("Saved source") != std::string::npos);

    std::filesystem::remove_all(mirrorTemporary);
    const PuzzleEditor::SaveResult retry = editor.saveDocument(sourcePath);
    CHECK(retry.succeeded());
    CHECK(!retry.mirrorStale());
    CHECK(readFile(runtimePath) == readFile(sourcePath));
    CHECK(!editor.dirty());

    std::filesystem::create_directories(mirrorTemporary);
    std::ofstream(mirrorTemporary / "blocker.txt") << "blocked";
    const PuzzleEditor::SaveResult cleanMirrorFailure =
        editor.saveDocument(sourcePath);
    CHECK(cleanMirrorFailure.mirrorStale());
    CHECK(editor.dirty());
    std::filesystem::remove_all(mirrorTemporary);
    CHECK(editor.saveDocument(sourcePath));
    CHECK(!editor.dirty());

    CHECK(editor.setCell({ 4, 2, 1 }, TileType::Wall));
    const auto index = project.runtime.parent_path() / "content.index";
    std::filesystem::create_directory(index);
    const auto revisionBeforeIndexFailure = editor.runtimePublicationRevision();
    const auto indexFailure = editor.saveDocument(sourcePath);
    CHECK(indexFailure.outcome ==
        PuzzleEditor::SaveResult::Outcome::SourceAndMirrorSavedIndexStale);
    CHECK(editor.runtimePublicationRevision() == revisionBeforeIndexFailure + 1);
    CHECK(readFile(runtimePath) == readFile(sourcePath));
    CHECK(editor.dirty());
}

void testSerializationFailurePreservesFilesDraftAndHistory()
{
    TEST("serializationFailurePreservesFilesDraftAndHistory");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(5, 3, false);
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::LecternEast));
    CHECK(editor.setLecternText(0, "Committed text"));
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(source));
    const auto committed = editor.documentDefinition();
    const auto sourceBefore = snapshotTree(project.source);
    const auto runtimeBefore = snapshotTree(project.runtime);
    const auto documentPathBefore = editor.documentPath();
    const auto loadedPathBefore = editor.loadedDocumentPath();

    // The text editor accepts bytes that JSON cannot serialize. Saving this
    // draft must report a regular failure before any files are changed.
    CHECK(editor.setLecternText(0, std::string(1, static_cast<char>(0xff))));
    CHECK(editor.setCell({ 3, 1, 1 }, TileType::Wall));
    CHECK(editor.tryUndoEdit());
    const auto invalidDraft = editor.documentDefinition();
    CHECK(editor.dirty());
    CHECK(editor.canUndo());
    CHECK(editor.canRedo());
    const auto result = editor.saveDocument(source);
    CHECK(result.outcome == PuzzleEditor::SaveResult::Outcome::Failed);
    CHECK(!result.sourceSaved());
    CHECK(!result.mirrorStale());
    CHECK(editor.status().find("Failed to save") != std::string::npos);
    CHECK(editor.documentDefinition() == invalidDraft);
    CHECK(editor.documentPath() == documentPathBefore);
    CHECK(editor.loadedDocumentPath() == loadedPathBefore);
    CHECK(editor.dirty());
    CHECK(editor.canUndo());
    CHECK(editor.canRedo());
    CHECK(snapshotTree(project.source) == sourceBefore);
    CHECK(snapshotTree(project.runtime) == runtimeBefore);

    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == committed);
    CHECK(!editor.dirty());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentDefinition() == invalidDraft);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][1][3] == tileTypeToChar(TileType::Wall));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.setLecternText(0, "Repaired text"));
    CHECK(editor.saveDocument(source));
    CHECK(!editor.dirty());
    CHECK(Puzzle::loadFromFile(source).lecternAt({ 1, 1, 1 })->text ==
        "Repaired text");
    CHECK(readFile(source) == readFile(project.runtime / "puzzles/puzzle0.scr"));
}

void testUnplayablePuzzleSavePreservesFilesAndDraft()
{
    TEST("unplayablePuzzleSavePreservesFilesAndDraft");
    TemporaryProject project;
    auto editor = makeEditor(project);
    const auto source = project.source / "puzzles/puzzle0.scr";
    const auto newTarget = project.source / "puzzles/puzzle5.scr";
    CHECK(editor.saveDocument(source));
    const auto committed = editor.documentDefinition();
    const auto sourceBefore = snapshotTree(project.source);
    const auto runtimeBefore = snapshotTree(project.runtime);

    CHECK(editor.setCell({ 0, 0, 1 }, TileType::Air));
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
    CHECK(editor.tryUndoEdit());
    const auto draft = editor.documentDefinition();
    CHECK(editor.saveLoadedDocument().outcome == PuzzleEditor::SaveResult::Outcome::Failed);
    CHECK(editor.status().find("missing a hero start") != std::string::npos);
    CHECK(!editor.saveDocument(newTarget));
    CHECK(editor.loadedDocumentPath() == source);
    CHECK(editor.documentDefinition() == draft);
    CHECK(editor.dirty());
    CHECK(editor.canUndo());
    CHECK(editor.canRedo());
    CHECK(snapshotTree(project.source) == sourceBefore);
    CHECK(snapshotTree(project.runtime) == runtimeBefore);

    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == committed);
    CHECK(!editor.dirty());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentDefinition() == draft);
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::Rogue));
    CHECK(editor.saveLoadedDocument());
    CHECK(Puzzle::loadFromFile(source).playerStarts().front().position ==
        (GridPosition3 { 2, 1, 1 }));
    CHECK(readFile(source) == readFile(project.runtime / "puzzles/puzzle0.scr"));
}

void testSelectedPathIsSeparateFromTheLoadedDocument()
{
    TEST("selectedPathIsSeparateFromTheLoadedDocument");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);

    const std::filesystem::path first =
        project.source / "puzzles/puzzle0.scr";
    const std::filesystem::path second =
        project.source / "puzzles/puzzle1.scr";
    editor.newDocument(5, 4, false);
    editor.setCell({ 2, 2, 1 }, TileType::Wall);
    CHECK(editor.saveDocument(first));
    editor.newDocument(6, 5, false);
    CHECK(editor.saveDocument(second));
    CHECK(editor.loadDocument(first));

    // Baseline: a loaded document reports the file it came from.
    CHECK(editor.documentPath() == first);
    CHECK(editor.loadedDocumentPath() == first);

    // Clicking a different puzzle in the browser only *selects* it. The
    // document in memory is untouched, so anything derived from the document -
    // notably which puzzle's ground splat map belongs to it - must keep
    // pointing at the loaded file. Keying that off documentPath() made merely
    // browsing swap the rendered splat map onto the wrong puzzle.
    editor.selectDocument(second);
    CHECK(editor.documentPath() == second);
    CHECK(editor.loadedDocumentPath() == first);
    CHECK(editor.documentWidth() == 5);

    // Actually loading it moves both.
    CHECK(editor.loadDocument(second));
    CHECK(editor.documentPath() == second);
    CHECK(editor.loadedDocumentPath() == second);

    // A new document belongs to no file until saved, so it has no puzzle ID and
    // must not inherit the previous document's map.
    editor.newDocument(4, 4, false);
    CHECK(editor.loadedDocumentPath().empty());

    // Saving to an existing puzzle path gives the draft that puzzle's identity.
    CHECK(editor.saveDocument(first));
    CHECK(editor.loadedDocumentPath() == first);
}

void testOpeningPuzzlesPreservesIndependentDraftsAndUndoHistory()
{
    TEST("openingPuzzlesPreservesIndependentDraftsAndUndoHistory");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);

    const std::filesystem::path first =
        project.source / "puzzles/puzzle0.scr";
    const std::filesystem::path second =
        project.source / "puzzles/puzzle1.scr";
    editor.newDocument(5, 4, false);
    CHECK(editor.saveDocument(first));
    editor.newDocument(6, 5, false);
    CHECK(editor.saveDocument(second));

    CHECK(editor.openDocument(first));
    CHECK(!editor.hasUnsavedDocuments());
    editor.setCell({ 2, 2, 1 }, TileType::Wall);
    CHECK(editor.dirty());
    CHECK(editor.hasUnsavedDocuments());
    CHECK(editor.hasInProgressDraft(first));

    CHECK(editor.openDocument(second));
    CHECK(editor.documentWidth() == 6);
    CHECK(editor.documentLayers()[1][2][2] ==
        tileTypeToChar(TileType::Air));
    CHECK(editor.hasInProgressDraft(first));
    CHECK(!editor.dirty());
    CHECK(editor.hasUnsavedDocuments());
    editor.setCell({ 3, 3, 1 }, TileType::CliffWall);
    CHECK(editor.hasInProgressDraft(second));

    CHECK(editor.openDocument(first));
    CHECK(editor.documentWidth() == 5);
    CHECK(editor.documentLayers()[1][2][2] ==
        tileTypeToChar(TileType::Wall));
    CHECK(editor.hasInProgressDraft(second));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][2][2] ==
        tileTypeToChar(TileType::Air));

    CHECK(editor.openDocument(second));
    CHECK(editor.documentLayers()[1][3][3] ==
        tileTypeToChar(TileType::CliffWall));
    CHECK(editor.saveDocument(second));
    CHECK(!editor.hasInProgressDraft(second));
    CHECK(!editor.hasUnsavedDocuments());
}

void testUndoAfterSaveKeepsTheRevertedBoardAsADraft()
{
    TEST("undoAfterSaveKeepsTheRevertedBoardAsADraft");
    const std::array<std::string_view, 3> startingFiles {
        "", "puzzle0.scr", "puzzle2.scr",
    };
    for (const auto startingFile : startingFiles) {
        TemporaryProject project;
        auto editor = makeEditor(project);
        const auto edited = project.source / "puzzles/puzzle0.scr";
        const auto other = project.source / "puzzles/puzzle1.scr";
        const GridPosition3 cell { 1, 1, 1 };
        CHECK(editor.saveDocument(other));
        editor.newDocument(5, 4, false);
        if (!startingFile.empty()) {
            CHECK(editor.saveDocument(project.source / "puzzles" / startingFile));
        }
        CHECK(editor.setCell(cell, TileType::Wall));
        CHECK(editor.saveDocument(edited));
        CHECK(!editor.dirty());

        CHECK(editor.tryUndoEdit());
        CHECK(editor.loadedDocumentPath() == edited);
        CHECK(editor.dirty());
        CHECK(editor.hasInProgressDraft(edited));
        CHECK(!editor.reloadFromDisk());
        CHECK(editor.openDocument(other));
        CHECK(editor.hasInProgressDraft(edited));
        CHECK(editor.openDocument(edited));
        CHECK(editor.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::Air);
        CHECK(editor.tryRedoEdit());
        CHECK(editor.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::Wall);
        CHECK(!editor.dirty());
        CHECK(!editor.hasInProgressDraft(edited));

        CHECK(editor.setCell(cell, TileType::Air));
        CHECK(editor.dirty());
        CHECK(editor.setCell(cell, TileType::Wall));
        CHECK(!editor.dirty());
    }
}

void testPuzzleIdsAndDraftHistorySurviveProjectEdits()
{
    TEST("puzzleIdsAndDraftHistorySurviveProjectEdits");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.setRequestedSize(5, 4);
    editor.addPuzzle();
    editor.addPuzzle();
    const auto puzzles = editor.collectPuzzles();
    CHECK_MESSAGE(puzzles.size() == 2, editor.status().c_str());
    if (puzzles.size() != 2) return;
    const auto first = puzzles[0];
    const auto second = puzzles[1];
    CHECK(editor.openDocument(second.path));
    CHECK(editor.setCell({1, 1, 1}, TileType::Wall));
    CHECK(editor.setCell({2, 1, 1}, TileType::Wall));
    CHECK(editor.tryUndoEdit());
    editor.addPuzzle();
    editor.deletePuzzle(first);
    CHECK(editor.hasInProgressDraft(second.path));
    CHECK(editor.openDocument(second.path));
    CHECK(editor.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::Wall);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentToPuzzle().tileAt({ 2, 1, 1 }) == TileType::Wall);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.loadedDocumentPath() == second.path);
    CHECK(!std::filesystem::exists(first.path));
}

void testStructuralChangesPublishSplatAndMusicAssociations()
{
    TEST("structuralChangesPublishSplatAndMusicAssociations");
    TemporaryProject project;
    const std::filesystem::path sourceAssets = project.root / "source-assets";
    const std::filesystem::path runtimeAssets = project.root / "runtime-assets";
    const std::filesystem::path sourceCampaign = sourceAssets / "levels";
    const std::filesystem::path runtimeCampaign = runtimeAssets / "levels";
    std::filesystem::create_directories(sourceCampaign);
    std::filesystem::create_directories(runtimeCampaign);

    PuzzleEditor bootstrap;
    bootstrap.initialize(sourceCampaign, runtimeCampaign, {});
    bootstrap.setRequestedSize(4, 3);
    bootstrap.addPuzzle();
    bootstrap.addPuzzle();

    const std::string manifestText = R"json({
      "format": 1,
      "textures": [
        { "name": "GroundSplatMapPuzzle0", "path": "maps/first.png", "colorSpace": "linear" },
        { "name": "GroundSplatMapPuzzle1", "path": "maps/second.png", "colorSpace": "linear" }
      ],
      "models": [{ "name": "Hero", "path": "hero.glb", "geometry": "skinned", "role": "player" }],
      "animations": [
        { "name": "Idle", "path": "hero.glb", "role": "player-idle" },
        { "name": "Move", "path": "hero.glb", "role": "player-move" },
        { "name": "Push", "path": "hero.glb", "role": "player-push" },
        { "name": "Death", "path": "hero.glb", "role": "player-death" },
        { "name": "DeadIdle", "path": "hero.glb", "role": "player-dead-idle" }
      ],
      "music": [{ "puzzle": 0, "file": "music/first.ogg" }]
    })json";
    const std::filesystem::path sourceManifest = sourceAssets / "manifest.json";
    const std::filesystem::path runtimeManifest = runtimeAssets / "manifest.json";
    std::ofstream(sourceManifest, std::ios::binary) << manifestText;
    std::ofstream(runtimeManifest, std::ios::binary) << manifestText;
    std::ofstream(runtimeAssets / "content.index", std::ios::binary)
        << "format 1\ngame-version editor-test\n";

    PuzzleEditor editor;
    editor.initialize(sourceCampaign, runtimeCampaign, {},
        sourceManifest, runtimeManifest);
    const auto puzzles = editor.collectPuzzles();
    CHECK(puzzles.size() == 2);
    if (puzzles.size() != 2) return;
    CHECK(editor.openDocument(puzzles[0].path));
    CHECK(editor.addGroundSplat({ "Ground", "Grass", "Rock", "GroundSplatMapPuzzle0", { 0, 1, 0 } }));
    CHECK(editor.saveLoadedDocument());
    editor.deletePuzzle(puzzles[0]);
    auto manifest = AssetManifest::loadFromFile(sourceManifest);
    CHECK(manifest.findTextureIdByName("GroundSplatMapPuzzle0").isNone());
    CHECK(!manifest.findTextureIdByName("GroundSplatMapPuzzle1").isNone());
    CHECK(manifest.musicForPuzzle(0) == nullptr);
    CHECK(readFile(sourceManifest) == readFile(runtimeManifest));
    const auto archived = editor.collectDeletedPuzzles();
    CHECK_MESSAGE(archived.size() == 1, editor.status().c_str());
    if (archived.empty()) return;
    editor.restoreDeletedPuzzle(archived[0].path);
    manifest = AssetManifest::loadFromFile(sourceManifest);
    CHECK(!manifest.findTextureIdByName("GroundSplatMapPuzzle0").isNone());
    CHECK(manifest.musicForPuzzle(0) && *manifest.musicForPuzzle(0) == "music/first.ogg");
    CHECK(readFile(sourceManifest) == readFile(runtimeManifest));
    CHECK(Puzzle::loadDefinitionFromFile(puzzles[0].path).groundSplats[0].mask == "GroundSplatMapPuzzle0");
}

void testUndoRestoresTheLoadedDocumentPath()
{
    TEST("undoRestoresTheLoadedDocumentPath");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);

    const std::filesystem::path first =
        project.source / "puzzles/puzzle0.scr";
    const std::filesystem::path second =
        project.source / "puzzles/puzzle1.scr";
    editor.newDocument(5, 4, false);
    CHECK(editor.saveDocument(first));
    editor.newDocument(6, 5, false);
    CHECK(editor.saveDocument(second));

    CHECK(editor.loadDocument(first));
    CHECK(editor.loadDocument(second));
    CHECK(editor.loadedDocumentPath() == second);

    // Undoing a load restores the previous contents, so it has to restore
    // where they came from too - otherwise the old board would be attributed
    // to the newer puzzle.
    CHECK(editor.tryUndoEdit());
    CHECK(editor.loadedDocumentPath() == first);
    CHECK(editor.documentWidth() == 5);
}

void testWaterLayerEditingPersistenceAndLayerRenumbering()
{
    TEST("waterLayerEditingPersistenceAndLayerRenumbering");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(4, 3, false);

    editor.setWaterLayer(0);
    CHECK(editor.waterLayer() == 0U);
    CHECK(editor.dirty());
    CHECK(editor.documentToPuzzle().tileAt({ 3, 2, 0 }) == TileType::Ground);

    editor.setCell({ 3, 2, 0 }, TileType::Air);
    CHECK(editor.documentToPuzzle().tileAt({ 3, 2, 0 }) == TileType::Water);

    editor.setActiveLayer(0);
    editor.addLayerAbove();
    CHECK(editor.waterLayer() == 0U);
    editor.setWaterLayer(1);
    editor.setActiveLayer(0);
    editor.addLayerAbove();
    CHECK(editor.waterLayer() == 2U);
    editor.deleteActiveLayer();
    CHECK(editor.waterLayer() == 1U);
    editor.setActiveLayer(1);
    editor.deleteActiveLayer();
    CHECK(!editor.waterLayer());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.waterLayer() == 1U);

    const std::filesystem::path sourcePath =
        project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(sourcePath));
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(sourcePath));
    CHECK(loaded.waterLayer() == 1U);
    CHECK(loaded.documentToPuzzle().waterLayer() == 1U);
}

void testBrowserSnapshotsRefreshAfterProjectChanges()
{
    TEST("browserSnapshotsRefreshAfterProjectChanges");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    const auto now = std::chrono::steady_clock::now();
    CHECK(editor.puzzleBrowserSnapshot(now).empty());
    CHECK(editor.deletedPuzzleBrowserSnapshot(now).empty());

    editor.addPuzzle();
    CHECK(editor.puzzleBrowserSnapshot(now).size() == 1);
    auto puzzle = editor.puzzleBrowserSnapshot(now).front();
    editor.renamePuzzle(puzzle, "Cached garden");
    CHECK(editor.puzzleBrowserSnapshot(now).front().name == "Cached garden");
    editor.deletePuzzle(puzzle);
    CHECK(editor.puzzleBrowserSnapshot(now).empty());
    CHECK(editor.deletedPuzzleBrowserSnapshot(now).size() == 1);
    auto deleted = editor.deletedPuzzleBrowserSnapshot(now).front().path;
    editor.restoreDeletedPuzzle(deleted);
    CHECK(editor.puzzleBrowserSnapshot(now).size() == 1);
    CHECK(editor.deletedPuzzleBrowserSnapshot(now).empty());

    // Saving a new puzzle invalidates even without a project transaction.
    CHECK(editor.saveDocument(project.source / "puzzles/puzzle1.scr"));
    CHECK(editor.puzzleBrowserSnapshot(now).size() == 2);
    // A partial save still publishes a source puzzle and must refresh the UI
    // even though SaveResult's boolean conversion reports failure.
    const auto mirrorBlocker = project.runtime / "puzzles/puzzle2.scr.tmp";
    std::filesystem::create_directories(mirrorBlocker);
    std::ofstream(mirrorBlocker / "blocker.txt") << "blocked";
    const auto partialSave = editor.saveDocument(project.source / "puzzles/puzzle2.scr");
    CHECK(partialSave.sourceSaved());
    CHECK(partialSave.mirrorStale());
    CHECK(editor.puzzleBrowserSnapshot(now).size() == 3);
    std::filesystem::remove_all(mirrorBlocker);
    puzzle = editor.puzzleBrowserSnapshot(now).front();
    editor.deletePuzzle(puzzle);
    deleted = editor.deletedPuzzleBrowserSnapshot(now).front().path;
    CHECK(editor.permanentlyDelete(deleted));
    CHECK(editor.deletedPuzzleBrowserSnapshot(now).empty());

    const auto alternate = project.root / "alternate";
    std::filesystem::create_directories(alternate / "puzzles");
    std::ofstream(alternate / "puzzles/puzzle0.scr") << "GG\nGG\n";
    CHECK(editor.setBrowserRoot(alternate));
    CHECK(editor.puzzleBrowserSnapshot(now).size() == 1);
    editor.initialize(project.source, project.runtime, {});
    CHECK(editor.puzzleBrowserSnapshot(now).size() == 2);
}

void testBrowserSnapshotsBoundExternalRefresh()
{
    TEST("browserSnapshotsBoundExternalRefresh");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.addPuzzle();
    const auto now = std::chrono::steady_clock::now();
    CHECK(editor.puzzleBrowserSnapshot(now).front().name.empty());
    const auto* retained = editor.puzzleBrowserSnapshot(now).data();

    const auto first = puzzleFilePath(project.source, {0});
    const auto other = puzzleFilePath(project.source, {17});
    writePuzzleName(first, "Outside rename");
    std::filesystem::copy_file(first, other);
    const auto beforeRefresh = now + PuzzleEditor::browserRefreshInterval - std::chrono::milliseconds(1);
    CHECK(editor.puzzleBrowserSnapshot(beforeRefresh).data() == retained);
    CHECK(editor.puzzleBrowserSnapshot(beforeRefresh).front().name.empty());
    CHECK(editor.puzzleBrowserSnapshot(beforeRefresh).size() == 1);
    CHECK(editor.collectPuzzles().size() == 2);
    const auto refresh = now + PuzzleEditor::browserRefreshInterval;
    CHECK(editor.puzzleBrowserSnapshot(refresh).front().name == "Outside rename");
    CHECK(editor.puzzleBrowserSnapshot(refresh).size() == 2);
    std::filesystem::remove(other);
    CHECK(editor.puzzleBrowserSnapshot(refresh).size() == 2);
    CHECK(editor.puzzleBrowserSnapshot(refresh + PuzzleEditor::browserRefreshInterval).size() == 1);
}

void testEditingAnImportedPuzzleMigratesItsOpenDrafts()
{
    TEST("editingAnImportedPuzzleMigratesItsOpenDrafts");
    TemporaryProject project;
    const auto oldDirectory = project.source / "level0";
    std::filesystem::create_directories(oldDirectory);
    const auto oldFirst = oldDirectory / "screen0.scr";
    const auto oldSecond = oldDirectory / "screen1.scr";
    const auto rows = "@layer 0\n...\n...\n@layer 1\nC  \n  E\n";
    std::ofstream(oldFirst) << rows;
    std::ofstream(oldSecond) << rows;
    std::ofstream(oldDirectory / "metadata.json")
        << R"({"format":1,"name":"Garden","screens":["Path","Gate"]})";
    auto editor = makeEditor(project);
    CHECK(editor.loadedDocumentPath() == oldFirst);
    CHECK(editor.setCell({1, 0, 1}, TileType::Wall));
    CHECK(editor.openDocument(oldSecond));
    CHECK(editor.setCell({1, 1, 1}, TileType::Wall));
    CHECK_MESSAGE(editor.saveLoadedDocument(), editor.status().c_str());
    const auto puzzles = editor.collectPuzzles();
    CHECK(puzzles.size() == 2);
    if (puzzles.size() != 2) return;
    CHECK(puzzles[0].name == "Path");
    CHECK(puzzles[1].name == "Gate");
    CHECK(editor.loadedDocumentPath() == puzzles[1].path);
    CHECK(std::filesystem::is_regular_file(puzzleFilePath(project.runtime, puzzles[1].id)));
    CHECK(!std::filesystem::exists(oldFirst));
    CHECK(!std::filesystem::exists(oldSecond));
    CHECK(editor.hasInProgressDraft(puzzles[0].path));
    CHECK(editor.openDocument(puzzles[0].path));
    CHECK(editor.documentToPuzzle().tileAt({ 1, 0, 1 }) == TileType::Wall);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().tileAt({ 1, 0, 1 }) == TileType::Air);
}

void testPuzzleDeleteAndRestoreKeepIdentity()
{
    TEST("puzzleDeleteAndRestoreKeepIdentity");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.addPuzzle();
    const auto first = editor.collectPuzzles().at(0);
    editor.renamePuzzle(first, "Clockwork Garden");
    CHECK(editor.setCell({1, 1, 1}, TileType::Wall));
    editor.deletePuzzle(first);
    const auto archived = editor.collectDeletedPuzzles();
    CHECK_MESSAGE(archived.size() == 1, editor.status().c_str());
    if (archived.empty()) return;
    CHECK(archived[0].id == first.id);
    CHECK(archived[0].name == "Clockwork Garden");
    CHECK(editor.hasInProgressDraft(archived[0].path));
    editor.addPuzzle();
    CHECK(editor.collectPuzzles().front().id != first.id);
    editor.restoreDeletedPuzzle(archived[0].path);
    CHECK(editor.loadedDocumentPath() == first.path);
    CHECK(editor.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::Wall);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::Air);
    CHECK(editor.collectPuzzles().front().name == "Clockwork Garden");
    CHECK(editor.collectDeletedPuzzles().empty());
    editor.deletePuzzle(first);
    CHECK(!editor.canPermanentlyDelete(project.source));
    CHECK(!editor.permanentlyDelete(project.source));
    CHECK(editor.permanentlyDelete(archived[0].path));
    CHECK(!editor.hasInProgressDraft(archived[0].path));
    CHECK(!editor.permanentlyDelete(archived[0].path));
    editor.addPuzzle();
    CHECK(editor.collectPuzzles().front().id != first.id);
}

void testUndoAfterNewEditDoesNotReplayAbandonedBranch()
{
    TEST("undoAfterNewEditDoesNotReplayAbandonedBranch");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(4, 3, false);

    editor.setCell({ 1, 1, 1 }, TileType::Wall);
    editor.setCell({ 2, 1, 1 }, TileType::Wall);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Air));

    editor.setCell({ 3, 1, 1 }, TileType::Rock);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][3] == tileTypeToChar(TileType::Air));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][1] == tileTypeToChar(TileType::Air));
    CHECK(!editor.tryUndoEdit());
}

void testResizePreservesOverlapAndUsesLayerFill()
{
    TEST("resizePreservesOverlapAndUsesLayerFill");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(2, 2, false);
    editor.setCell({ 1, 1, 1 }, TileType::Wall);

    editor.resizeDocument(4, 3, false);
    CHECK(editor.documentWidth() == 4);
    CHECK(editor.documentHeight() == 3);
    CHECK(editor.documentLayers()[1][1][1] == tileTypeToChar(TileType::Wall));
    CHECK(editor.documentLayers()[0][2][3] == tileTypeToChar(TileType::Ground));
    CHECK(editor.documentLayers()[1][2][3] == tileTypeToChar(TileType::Air));

    editor.resizeDocument(1, 1, false);
    CHECK(editor.documentWidth() == 1);
    CHECK(editor.documentHeight() == 1);
    CHECK(editor.documentLayers()[1][0][0] == tileTypeToChar(TileType::Rogue));
}

// A board of the given size that has one of everything that names a cell,
// arranged in a 4x3 block that starts at `at`.
Puzzle::Definition boardWithOneOfEverything(int width, int height, GridPosition at)
{
    const auto cell = [&](int x, int y, int z = 1) { return GridPosition3 { at.x + x, at.y + y, z }; };
    const Vec3 color { 0.25f, 0.5f, 0.75f };
    Puzzle::Definition board {
        .layers = {
            std::vector<std::string>(static_cast<std::size_t>(height),
                std::string(static_cast<std::size_t>(width), tileTypeToChar(TileType::Ground))),
            std::vector<std::string>(static_cast<std::size_t>(height),
                std::string(static_cast<std::size_t>(width), tileTypeToChar(TileType::Air))),
        },
        .zoom = BoardZoom { .cell = cell(0, 0, 0), .width = 4, .height = 3, .depth = 2 },
    };
    const auto put = [&](GridPosition3 where, TileType tile) {
        board.layers[static_cast<std::size_t>(where.z)][static_cast<std::size_t>(where.y)]
            [static_cast<std::size_t>(where.x)] = tileTypeToChar(tile);
    };
    const std::vector<GridPosition3> sources { cell(0, 0), cell(3, 0) };
    put(cell(0, 0), TileType::PressurePlate);
    put(cell(3, 0), TileType::Rock);
    board.plates = { { .cell = cell(3, 0), .tile = TileType::PressurePlate } };
    board.linkColors = { { .cell = cell(0, 0), .color = color }, { .cell = cell(3, 0), .color = color } };
    board.objectLinks = { { .cell = cell(3, 0), .color = color } };
    put(cell(1, 0), TileType::Gate);
    board.gates = { { .cell = cell(1, 0), .pressurePlates = sources } };
    put(cell(2, 0), TileType::PistonEast);
    board.pistons = { { .cell = cell(2, 0), .pressurePlates = sources } };
    put(cell(0, 1), TileType::RotatorClockwise);
    board.rotators = { { .cell = cell(0, 1), .pressurePlates = sources } };
    put(cell(1, 1), TileType::LockPlate);
    board.lockPlates = { { .cell = cell(1, 1), .pressurePlates = sources } };
    put(cell(2, 1), TileType::Minecart);
    board.minecarts = { { .cell = cell(2, 1), .pressurePlates = sources } };
    put(cell(3, 1), TileType::Elevator);
    board.elevators = { { .cell = cell(3, 1), .levels = { 0, 1 } } };
    put(cell(0, 2), TileType::PortalEast);
    board.portals = { { .cell = cell(0, 2), .color = color } };
    put(cell(1, 2), TileType::Lectern);
    board.lecterns = { { .cell = cell(1, 2), .text = "Here" } };
    board.selectors = { { .id = 1, .cell = cell(2, 2) }, { .id = 2, .cell = cell(3, 2) } };
    board.fences = { { .cell = cell(2, 2), .tile = TileType::FenceNorth } };
    board.tileRotations = { { .cell = cell(1, 2, 0), .quarterTurns = 3 } };
    board.groundPaint = { { .cell = cell(2, 1, 0), .splat = "Moss" } };
    board.decorations = { { .model = "Fern",
        .position = { static_cast<float>(at.x) + 1.25f, static_cast<float>(at.y) + 0.5f, 1.0f } } };
    return board;
}

void testResizeFromAnySideMovesEverythingWithItsCell()
{
    TEST("resizeFromAnySideMovesEverythingWithItsCell");
    const auto opened = [](Puzzle::Definition definition) {
        PuzzleEditor editor;
        editor.loadDraft(std::move(definition));
        return editor;
    };
    const auto small = opened(boardWithOneOfEverything(4, 3, {})).documentDefinition();
    struct Case { BoardResize board; GridPosition movedTo; };
    // From the left and top, from both sides, and from the right and bottom.
    for (const auto& [board, movedTo] : {
             Case { { { -2, -1 }, { 6, 4 } }, { 2, 1 } },
             Case { { { -1, -2 }, { 6, 7 } }, { 1, 2 } },
             Case { { {}, { 6, 7 } }, {} } }) {
        PuzzleEditor editor = opened(boardWithOneOfEverything(4, 3, {}));
        const auto large = opened(boardWithOneOfEverything(board.size.x, board.size.y, movedTo)).documentDefinition();
        CHECK(editor.resizeDocument(board));
        CHECK(editor.documentDefinition() == large);
        CHECK(std::cmp_equal(editor.requestedWidth(), board.size.x) &&
            std::cmp_equal(editor.requestedHeight(), board.size.y));
        // One step back, and cutting the added cells off again is the same.
        CHECK(editor.historyStats().undoRecords == 1);
        CHECK(editor.tryUndoEdit() && editor.documentDefinition() == small);
        CHECK(editor.tryRedoEdit() && editor.documentDefinition() == large);
        CHECK((editor.resizeDocument({ movedTo, { 4, 3 } })));
        CHECK(editor.documentDefinition() == small);
    }

    // The left column and top row go, with what stood there and the links
    // from it. The rest is one cell nearer the corner.
    PuzzleEditor editor = opened(boardWithOneOfEverything(4, 3, {}));
    CHECK(editor.selectSelector(1));
    CHECK((editor.resizeDocument({ { 1, 1 }, { 3, 2 } })));
    const auto cropped = editor.documentDefinition();
    CHECK(cropped.gates.empty() && cropped.pistons.empty() && cropped.rotators.empty() && cropped.plates.empty());
    CHECK(cropped.portals.empty() && cropped.linkColors.empty() && cropped.objectLinks.empty());
    CHECK((cropped.lockPlates.size() == 1 && cropped.lockPlates[0].cell == GridPosition3 { 0, 0, 1 } &&
        cropped.lockPlates[0].pressurePlates.empty()));
    CHECK((cropped.minecarts.size() == 1 && cropped.minecarts[0].cell == GridPosition3 { 1, 0, 1 }));
    CHECK((cropped.lecterns.size() == 1 && cropped.lecterns[0].cell == GridPosition3 { 0, 1, 1 }));
    CHECK((cropped.layers[1] == std::vector<std::string>({
        { tileTypeToChar(TileType::LockPlate), tileTypeToChar(TileType::Minecart), tileTypeToChar(TileType::Elevator) },
        { tileTypeToChar(TileType::Lectern), tileTypeToChar(TileType::Air), tileTypeToChar(TileType::Air) } })));
    CHECK((cropped.zoom && cropped.zoom->cell == GridPosition3 { -1, -1, 0 } && cropped.zoom->width == 4));
    // The selected flag stays selected, wherever it is in the list.
    PuzzleEditor flags = opened(boardWithOneOfEverything(4, 3, {}));
    CHECK(flags.selectSelector(1));
    CHECK((flags.resizeDocument({ { 3, 0 }, { 1, 3 } })));
    CHECK((flags.selectors().size() == 1 && flags.selectedSelectorIndex() == std::size_t { 0 }));
    CHECK((flags.resizeDocument({ {}, { 1, 2 } })));
    CHECK(flags.selectors().empty() && !flags.selectedSelectorIndex());
}

void testResizeFromTheLeftKeepsGroundBlendsInPlace()
{
    TEST("resizeFromTheLeftKeepsGroundBlendsInPlace");
    // Red up to the third column, so where it ends shows where it moved.
    auto canvas = SplatCanvas::createForBoard(4, 3, 0);
    for (const float x : { 0.5f, 1.0f, 1.5f }) canvas.stamp({ x, 1.5f }, { .radiusTiles = 0.4f, .hardness = 1.0f, .opacity = 1.0f,
        .color = SplatCanvas::BrushColor::White });
    const auto texel = [](const GroundBlendMask& mask, float x, float y) {
        const auto painted = SplatCanvas::fromImage(mask.image());
        return painted ? painted->weightAt(static_cast<uint32_t>(x * SplatCanvas::texelsPerTile),
            static_cast<uint32_t>(y * SplatCanvas::texelsPerTile)) : uint8_t { 1 };
    };
    std::vector<std::string> loaded;
    const PuzzleEditor::GroundMaskLoader load = [&](std::string_view name) -> std::optional<ImageData> {
        loaded.emplace_back(name);
        if (name != "Shared") return std::nullopt;
        return canvas.toImage();
    };
    PuzzleEditor editor;
    editor.newDocument(4, 3, false);
    CHECK((editor.addGroundSplat({ .name = "Path", .base = "GroundGrass", .detail = "GroundRock", .mask = "Shared" })));
    CHECK((editor.addGroundSplat({ .name = "Painted", .base = "GroundGrass", .detail = "GroundRock", .mask = "Other",
        .color = { 0.9f, 0.1f, 0.1f }, .paintedMask = GroundBlendMask::fromImage(canvas.toImage()) })));
    // A shared texture starts at the first cell, which has not moved.
    CHECK((editor.resizeDocument({ {}, { 5, 3 } }, true, load)));
    CHECK(loaded.empty() && !editor.groundSplats()[0].paintedMask);
    CHECK(editor.tryUndoEdit());

    CHECK((editor.resizeDocument({ { -2, -1 }, { 6, 4 } }, true, load)));
    CHECK((loaded == std::vector<std::string> { "Shared" }));
    for (const auto& map : editor.groundSplats()) {
        CHECK(map.paintedMask && map.paintedMask.image().width == 6 * SplatCanvas::texelsPerTile);
        CHECK(texel(map.paintedMask, 0.5f, 1.5f) == 0 && texel(map.paintedMask, 2.5f, 1.5f) == 0);
        CHECK(texel(map.paintedMask, 2.5f, 2.5f) == 255 && texel(map.paintedMask, 3.5f, 2.5f) == 255);
        CHECK(texel(map.paintedMask, 4.5f, 2.5f) == 0);
    }
    CHECK(editor.tryUndoEdit() && !editor.groundSplats()[0].paintedMask);

    // A board that has no blend of its own shows the default one, which
    // stays under the same tiles too.
    PuzzleEditor plain;
    plain.newDocument(4, 3, false);
    const PuzzleEditor::GroundMaskLoader loadDefault = [&](std::string_view name) {
        return name == PuzzleEditor::defaultGroundSplat().mask ? std::optional(canvas.toImage()) : std::nullopt;
    };
    CHECK(plain.resizeDocument({ {}, { 5, 3 } }, true, loadDefault) && plain.groundSplats().empty());
    CHECK(plain.resizeDocument({ { -1, 0 }, { 6, 3 } }, true, loadDefault));
    CHECK(plain.groundSplats().size() == 1);
    if (!plain.groundSplats().empty()) {
        CHECK(texel(plain.groundSplats()[0].paintedMask, 0.5f, 1.5f) == 0);
        CHECK(texel(plain.groundSplats()[0].paintedMask, 1.5f, 1.5f) == 255);
        CHECK(plain.groundSplats()[0].base == PuzzleEditor::defaultGroundSplat().base);
    }
    CHECK(plain.tryUndoEdit() && plain.groundSplats().empty());
    // Ground past the edge of a shared texture is drawn with that edge, on
    // the cells it had and on the new ones.
    CHECK(plain.resizeDocument({ {}, { 5, 3 } }, true, loadDefault));
    auto wide = SplatCanvas::createForBoard(4, 3, 255);
    const PuzzleEditor::GroundMaskLoader loadWide = [&](std::string_view) { return std::optional(wide.toImage()); };
    CHECK(plain.resizeDocument({ { -1, 0 }, { 7, 3 } }, true, loadWide));
    if (!plain.groundSplats().empty()) {
        const auto& mask = plain.groundSplats()[0].paintedMask;
        CHECK(texel(mask, 0.5f, 1.5f) == 255 && texel(mask, 3.5f, 1.5f) == 255 && texel(mask, 6.5f, 1.5f) == 255);
    }

    // A texture that cannot be read leaves the board alone.
    CHECK((editor.addGroundSplat({ .name = "Lost", .base = "GroundGrass", .detail = "GroundRock", .mask = "Missing",
        .color = { 0.1f, 0.1f, 0.9f } })));
    const auto before = editor.documentDefinition();
    CHECK((!editor.resizeDocument({ { -1, 0 }, { 5, 3 } }, true, load)));
    CHECK(editor.documentDefinition() == before && editor.status().find("Missing") != std::string::npos);
}

void testPaintingOutsideExpandsAndShiftsDocumentAtomically()
{
    TEST("paintingOutsideExpandsAndShiftsDocumentAtomically");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(2, 2, false);
    editor.setCell({ 1, 1, 1 }, TileType::Wall);

    CHECK((editor.resolveEditTarget({ -1, -1, 0 }, false, false) ==
        GridPosition3 { -1, -1, 0 }));
    CHECK((editor.resolveEditTarget({ -1, -1, 0 }, false, true) ==
        GridPosition3 { -1, -1, 0 }));
    CHECK((editor.resolveEditTarget({ -1, -1, 0 }, true, false) ==
        GridPosition3 { -1, -1, 0 }));
    CHECK((editor.resolveEditTarget({ 0, 0, 0 }, false, false) ==
        GridPosition3 { 0, 0, 2 }));
    editor.setLayerLocked(true);
    CHECK((editor.resolveEditTarget({ -1, 0, 0 }, false, false) ==
        GridPosition3 { -1, 0, 1 }));
    editor.setLayerLocked(false);

    editor.setCell({ -1, -1, 0 }, TileType::CliffWall);
    CHECK(editor.documentWidth() == 3);
    CHECK(editor.documentHeight() == 3);
    CHECK(editor.requestedWidth() == 3);
    CHECK(editor.requestedHeight() == 3);
    CHECK(editor.documentLayers()[0][0][0] ==
        tileTypeToChar(TileType::CliffWall));
    CHECK(editor.documentLayers()[1][1][1] ==
        tileTypeToChar(TileType::Rogue));
    CHECK(editor.documentLayers()[1][2][2] ==
        tileTypeToChar(TileType::Wall));
    CHECK(editor.documentLayers()[0][0][1] ==
        tileTypeToChar(TileType::Air));
    CHECK(editor.status().find("Expanded board to 3 x 3") !=
        std::string::npos);

    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentWidth() == 2);
    CHECK(editor.documentHeight() == 2);
    CHECK(editor.documentLayers()[1][0][0] ==
        tileTypeToChar(TileType::Rogue));
    CHECK(editor.documentLayers()[1][1][1] ==
        tileTypeToChar(TileType::Wall));

    editor.setCell({ 3, 2, 0 }, TileType::CliffWall);
    CHECK(editor.documentWidth() == 4);
    CHECK(editor.documentHeight() == 3);
    CHECK(editor.documentLayers()[0][2][2] ==
        tileTypeToChar(TileType::Air));
    CHECK(editor.documentLayers()[1][0][0] ==
        tileTypeToChar(TileType::Rogue));
    CHECK(editor.documentLayers()[0][2][3] ==
        tileTypeToChar(TileType::CliffWall));

    editor.eraseCell({ -1, 0, 1 });
    CHECK(editor.documentWidth() == 4);
    CHECK(editor.documentHeight() == 3);
}

void testZoomStaysOnTheCellsItWasSetFor()
{
    TEST("zoomStaysOnTheCellsItWasSetFor");
    PuzzleEditor editor;
    editor.newDocument(4, 3, false);
    CHECK(!editor.zoom());
    const BoardZoom board = editor.automaticZoom();
    CHECK((board == BoardZoom { .width = 4, .height = 3, .depth = 2 }));
    editor.setZoom(BoardZoom { .width = 0 });
    CHECK(!editor.zoom() && editor.status() == "Invalid zoom.");
    editor.setZoom(board);
    CHECK(editor.zoom() == board && editor.status() == "Zoom updated.");
    CHECK(editor.tryUndoEdit() && !editor.zoom());
    CHECK(editor.tryRedoEdit() && editor.zoom() == board);

    // Tiles around the edges leave the frame alone, on whichever side.
    editor.setCell({ -2, -1, 0 }, TileType::Ground);
    auto shifted = board;
    shifted.cell = { 2, 1, 0 };
    CHECK(editor.documentWidth() == 6 && editor.zoom() == shifted);
    CHECK(editor.automaticZoom().width == 6);
    editor.setCell({ 8, 5, 0 }, TileType::Wall);
    CHECK(editor.documentWidth() == 9 && editor.zoom() == shifted);
    editor.resizeDocument(5, 4);
    CHECK(editor.zoom() == shifted);

    // A layer below moves the frame up, one inside it makes it taller, and
    // taking them away again puts it back.
    const auto layered = [&](int z, uint32_t depth) {
        auto expected = shifted;
        expected.cell.z = z;
        expected.depth = depth;
        return editor.zoom() == expected;
    };
    editor.setActiveLayer(0);
    editor.addLayerBelow();
    CHECK(layered(1, 2));
    editor.setActiveLayer(1);
    editor.addLayerAbove();
    CHECK(layered(1, 3));
    editor.setActiveLayer(3);
    editor.addLayerAbove();
    CHECK(layered(1, 3));
    editor.deleteActiveLayer();
    CHECK(layered(1, 3));
    editor.setActiveLayer(2);
    editor.deleteActiveLayer();
    CHECK(layered(1, 2));
    editor.setActiveLayer(0);
    editor.deleteActiveLayer();
    CHECK(layered(0, 2));

    editor.setZoom(std::nullopt);
    CHECK(!editor.zoom() && editor.status() == "Zoom reset to automatic.");
}

void testInvalidLoadLeavesDocumentUntouched()
{
    TEST("invalidLoadLeavesDocumentUntouched");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(4, 3, false);
    editor.setCell({ 2, 1, 1 }, TileType::Wall);
    const Puzzle::LayerRows before = editor.documentLayers();
    const std::filesystem::path beforePath = editor.documentPath();
    const bool dirtyBefore = editor.dirty();

    constexpr char unknownTile = [] {
        for (int byte = 255; byte >= 0; --byte) {
            const char candidate = static_cast<char>(byte);
            if (!tileTypeDefinitionsContainCharacter(candidate)) return candidate;
        }
        return char {};
    }();
    static_assert(!tileTypeDefinitionsContainCharacter(unknownTile));

    const std::filesystem::path invalidPath = project.root / "invalid.scr";
    {
        std::ofstream file(invalidPath);
        file << "@layer 0\n....\n\n@layer 1\n" << std::string(4, unknownTile) << '\n';
    }

    CHECK(!editor.loadDocument(invalidPath));
    CHECK(editor.documentLayers() == before);
    CHECK(editor.documentPath() == beforePath);
    CHECK(editor.dirty() == dirtyBefore);
    CHECK(editor.status().find("Unknown puzzle tile") != std::string::npos);
}

void testAlternateBrowserRootDoesNotMirrorRuntime()
{
    TEST("alternateBrowserRootDoesNotMirrorRuntime");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    const std::filesystem::path alternate = project.root / "alternate";
    std::filesystem::create_directories(alternate);
    CHECK(editor.setBrowserRoot(alternate));

    editor.addPuzzle();
    CHECK(std::filesystem::exists(alternate / "puzzles/puzzle0.scr"));
    CHECK(!std::filesystem::exists(project.runtime / "puzzles"));

    const std::filesystem::path alternateSave = alternate / "manual.scr";
    CHECK(editor.saveDocument(alternateSave));
    CHECK(std::filesystem::exists(alternateSave));
    CHECK(!std::filesystem::exists(project.runtime / "manual.scr"));
}

void testBrowserFiltersJunkAndRejectsForeignDirectories()
{
    TEST("browserFiltersJunkAndRejectsForeignDirectories");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.addPuzzle();
    std::filesystem::create_directories(project.source / "notes");
    std::ofstream(project.source / "notes/junk.scr") << "ignored";
    CHECK(editor.collectPuzzles().size() == 1);
    const auto foreign = project.root / "foreign.scr";
    std::ofstream(foreign) << "unrelated";
    const PuzzleEditor::PuzzleFile entry { .id = {0}, .path = foreign };
    editor.deletePuzzle(entry);
    editor.renamePuzzle(entry, "unrelated");
    CHECK(readFile(foreign) == "unrelated");
    CHECK(!std::filesystem::exists(puzzleMetadataPath(foreign)));
    CHECK(editor.collectPuzzles().size() == 1);
}

void testFailedPuzzleCreationPreservesSourceAndRuntimeTrees()
{
    TEST("failedPuzzleCreationPreservesSourceAndRuntimeTrees");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.setRequestedSize(4, 3);
    editor.addPuzzle();
    const std::filesystem::path activePath = editor.loadedDocumentPath();
    editor.setCell({ 1, 1, 1 }, TileType::Wall);
    CHECK(editor.dirty());

    const std::filesystem::path invalidPuzzle = project.source / "puzzles";
    std::filesystem::create_directories(invalidPuzzle);
    {
        std::ofstream file(invalidPuzzle / "puzzle9.scr");
        file << "@layer 0\n....\n\n@layer 1\n????\n";
    }

    const TreeSnapshot sourceBefore = snapshotTree(project.source);
    const TreeSnapshot runtimeBefore = snapshotTree(project.runtime);

    editor.addPuzzle();

    CHECK(snapshotTree(project.source) == sourceBefore);
    CHECK(snapshotTree(project.runtime) == runtimeBefore);
    CHECK(editor.loadedDocumentPath() == activePath);
    CHECK(editor.documentLayers()[1][1][1] ==
        tileTypeToChar(TileType::Wall));
    CHECK(std::filesystem::exists(project.source / "puzzles/puzzle0.scr"));
    CHECK(std::filesystem::exists(project.source / "puzzles" / "puzzle9.scr"));
    CHECK(!std::filesystem::exists(project.root / "source.editor-stage"));
    CHECK(!std::filesystem::exists(project.root / "source.editor-backup"));
    CHECK(!std::filesystem::exists(project.root / "runtime.editor-stage"));
    CHECK(!std::filesystem::exists(project.root / "runtime.editor-backup"));
    CHECK(editor.status().find("original files were preserved") !=
        std::string::npos);
}

void testDecorationEditingPersistenceAndUndo()
{
    TEST("decorationEditingPersistenceAndUndo");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(3, 2, false);
    editor.setSelectedDecorationModel("Stone");
    CHECK(editor.tool() == PuzzleEditor::Tool::Decorations);
    CHECK(editor.placeDecoration({ 1, 1, 1 }));
    CHECK(editor.decorations().size() == 1);
    CHECK(!editor.selectedDecorationIndex());
    CHECK(editor.selectDecoration(0));
    CHECK(editor.selectedDecorationIndex() == 0U);
    CHECK(editor.decorations()[0].model == "Stone");
    CHECK(editor.decorations()[0].position.x == 1.5f);
    CHECK(editor.decorations()[0].position.y == 1.5f);
    CHECK(editor.decorations()[0].position.z == 1.0f);

    editor.cancelDecorationPlacement();
    CHECK(editor.selectedDecorationModel().empty());
    CHECK(editor.selectedDecorationIndex() == 0U);

    Puzzle::Decoration transformed = *editor.selectedDecoration();
    transformed.position = { 0.25f, 1.75f, 2.5f };
    transformed.rotationDegrees = { 10.0f, 20.0f, 30.0f };
    transformed.scale = { 0.5f, 1.5f, 2.0f };
    transformed.pointLight = Puzzle::Decoration::PointLight {
        .offset = { 0.0f, 0.0f, 0.75f },
        .color = { 1.0f, 0.4f, 0.1f },
        .intensity = 4.0f,
        .range = 6.5f,
        .castsShadows = true,
        .shadowBias = 0.003f,
        .shadowOpacity = 0.8f,
    };
    CHECK(editor.updateSelectedDecoration(transformed));
    CHECK(*editor.selectedDecoration() == transformed);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.selectedDecoration()->position.x == 1.5f);
    CHECK(editor.selectedDecoration()->scale.x == 1.0f);

    Puzzle::Decoration lit = *editor.selectedDecoration();
    lit.pointLight = transformed.pointLight;
    CHECK(editor.updateSelectedDecoration(lit));

    CHECK(editor.duplicateSelectedDecoration());
    CHECK(editor.decorations().size() == 2);
    CHECK(editor.deleteSelectedDecoration());
    CHECK(editor.decorations().size() == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().size() == 2);

    const std::filesystem::path path =
        project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.decorations().size() == 2);
    CHECK(loaded.documentToPuzzle().decorations().size() == 2);
    CHECK(loaded.decorations()[1].pointLight.has_value());
    CHECK(loaded.decorations()[1].pointLight->color.y == 0.4f);
    CHECK(loaded.decorations()[1].pointLight->range == 6.5f);

    const float oldX = loaded.decorations()[0].position.x;
    loaded.setSelectedTile(TileType::Wall);
    loaded.paintCell({ -1, 0, 0 });
    CHECK(loaded.decorations()[0].position.x == oldX + 1.0f);
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.decorations()[0].position.x == oldX);
}

void testDecorationTransformSessionCoalescesUndoAndCanCancel()
{
    TEST("decorationTransformSessionCoalescesUndoAndCanCancel");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(3, 2, false);
    editor.setSelectedDecorationModel("Stone");
    CHECK(editor.placeDecoration({ 1, 1, 1 }));
    CHECK(editor.selectDecoration(0));
    const Puzzle::Decoration original = *editor.selectedDecoration();

    CHECK(editor.beginSelectedDecorationTransform());
    CHECK(editor.transformingSelectedDecoration());
    Puzzle::Decoration transformed = original;
    transformed.position.x += 0.5f;
    CHECK(editor.previewSelectedDecorationTransform(transformed));
    transformed.position.x += 0.75f;
    CHECK(editor.previewSelectedDecorationTransform(transformed));
    CHECK(editor.endSelectedDecorationTransform());
    CHECK(!editor.transformingSelectedDecoration());
    CHECK(editor.selectedDecoration()->position.x == transformed.position.x);

    // Both preview updates are one committed edit.
    CHECK(editor.tryUndoEdit());
    CHECK(*editor.selectedDecoration() == original);
    // The next undo is the placement itself, proving no preview record leaked.
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().empty());

    CHECK(editor.placeDecoration({ 1, 1, 1 }));
    CHECK(editor.selectDecoration(0));
    const Puzzle::Decoration beforeCancel = *editor.selectedDecoration();
    CHECK(editor.beginSelectedDecorationTransform());
    transformed = beforeCancel;
    transformed.scale = { 2.0f, 3.0f, 4.0f };
    CHECK(editor.previewSelectedDecorationTransform(transformed));
    CHECK(editor.endSelectedDecorationTransform(false));
    CHECK(*editor.selectedDecoration() == beforeCancel);
}

void testUnderwaterDecorationsSettleOnTheBed()
{
    TEST("underwaterDecorationsSettleOnTheBed");
    using TileDecorations::Style;
    for (const auto style : TileDecorations::styles) {
        const bool underwater = TileDecorations::isUnderwater(style);
        CHECK(!underwater || !TileDecorations::isSectionStyle(style));
        // A whole-tile piece is the same mesh whatever layout the brush had.
        const auto edge = TileDecorations::modelName({ style, TileDecorations::Layout::Edge, 1, 0 });
        const auto end = TileDecorations::modelName({ style, TileDecorations::Layout::End, 1, 0 });
        CHECK(!edge.empty() && !end.empty());
        CHECK((edge == end) == (underwater || TileDecorations::isSectionStyle(style)));
    }

    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(4, 1, false);
    CHECK(editor.setCell({ 0, 0, 1 }, TileType::Water));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::Water));
    CHECK(editor.setCell({ 1, 0, 2 }, TileType::Water));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::Wall));
    const auto surface = [&](int x) { return editor.resolveEditTarget({ x, 0, 0 }, false, false).z; };

    editor.setTileDecorationBrush({ .style = Style::Kelp });
    CHECK(surface(0) == 1);
    CHECK(surface(1) == 1);
    CHECK(surface(2) == 2);
    CHECK(surface(3) == 1);
    CHECK(editor.placeDecoration(editor.resolveEditTarget({ 0, 0, 0 }, false, false)));
    CHECK(editor.decorations().back().model == "TileDecorationKelp01");
    CHECK(editor.decorations().back().position.z == 1.0f);

    // Everything else still lies on the surface.
    editor.setTileDecorationBrush({ .style = Style::Leaves });
    CHECK(surface(0) == 2);
    CHECK(surface(1) == 3);

    // Water that fills a whole layer has its bed below it too.
    editor.newDocument(2, 1, false);
    editor.setWaterLayer(1);
    editor.setTileDecorationBrush({ .style = Style::Starfish });
    CHECK(surface(1) == 1);
}

void testTileDecorationCatalogAndSurfacePlacement()
{
    TEST("tileDecorationCatalogAndSurfacePlacement");
    CHECK(TileDecorations::catalog.size() == 352);
    for (std::size_t index = 0; index < TileDecorations::catalog.size(); ++index) {
        const auto& entry = TileDecorations::catalog[index];
        const TileDecorations::Brush brush {
            entry.style, entry.layout, entry.variant, 0,
        };
        CHECK(TileDecorations::modelName(brush) == entry.model);
        CHECK(TileDecorations::brushForModel(entry.model) == brush);
        CHECK(TileDecorations::isTileDecoration(entry.model));
        for (std::size_t other = index + 1; other < TileDecorations::catalog.size(); ++other) {
            CHECK(entry.model != TileDecorations::catalog[other].model);
        }
    }
    CHECK(!TileDecorations::isTileDecoration("Stone"));
    CHECK(!TileDecorations::isTileDecoration("TileDecorationGrassEdge05"));

    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(3, 2, false);
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
    editor.setTileDecorationBrush({
        TileDecorations::Style::Grass, TileDecorations::Layout::Corner, 2, 3,
    });
    CHECK(editor.tool() == PuzzleEditor::Tool::TileDecorations);
    CHECK(editor.decorationToolActive());
    CHECK(editor.placingDecoration());
    CHECK(editor.selectedTileDecorationModel() == "TileDecorationGrassCorner03");
    const auto surface = editor.resolveEditTarget({ 1, 1, 0 }, false, false);
    CHECK((surface == GridPosition3 { 1, 1, 2 }));
    const auto preview = editor.decorationPlacementPreview(surface);
    CHECK(preview.has_value());
    if (!preview) return;
    CHECK(preview->position.x == 1.5f);
    CHECK(preview->position.y == 1.5f);
    CHECK(preview->position.z == 2.0f);
    CHECK(preview->rotationDegrees.x == 0.0f);
    CHECK(preview->rotationDegrees.y == 0.0f);
    CHECK(preview->rotationDegrees.z == 270.0f);
    CHECK(preview->scale.x == 1.0f && preview->scale.y == 1.0f && preview->scale.z == 1.0f);
    CHECK(editor.placeDecoration(surface));
    CHECK(!editor.selectedDecoration());
    CHECK(editor.decorations().back() == *preview);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().empty());
    CHECK(editor.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::Wall);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.decorations().size() == 1);
    CHECK(editor.decorations().front() == *preview);

    CHECK(editor.selectDecoration(0));
    CHECK(editor.beginSelectedDecorationTransform());
    auto moved = *preview;
    moved.position.x += 0.25f;
    CHECK(editor.previewSelectedDecorationTransform(moved));
    CHECK(editor.endSelectedDecorationTransform());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().front() == *preview);
    CHECK(editor.duplicateSelectedDecoration());
    CHECK(editor.decorations().size() == 2);
    CHECK(editor.deleteSelectedDecoration());
    CHECK(editor.decorations().size() == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().size() == 2);

    const auto path = project.source / "puzzles/puzzle0.scr";
    const auto placed = editor.decorations();
    CHECK(editor.saveDocument(path));
    CHECK(Puzzle::loadFromFile(path).decorations() == placed);
    CHECK(Puzzle::loadFromFile(project.runtime / "puzzles/puzzle0.scr").decorations() == placed);
    auto loaded = makeEditor(project);
    CHECK(loaded.decorations() == placed);
    CHECK(loaded.selectDecoration(0));
    CHECK(loaded.tool() == PuzzleEditor::Tool::TileDecorations);

    editor.setLayerLocked(true);
    editor.setActiveLayer(1);
    CHECK((editor.resolveEditTarget({ 1, 1, 0 }, false, false) == GridPosition3 { 1, 1, 1 }));
    CHECK(!editor.decorationPlacementPreview({ -1, 0, 1 }));
    CHECK(!editor.placeDecoration({ 3, 0, 1 }));
    CHECK(editor.decorations() == placed);
}

void testTileAndMeshDecorationBrushesStayIndependent()
{
    TEST("tileAndMeshDecorationBrushesStayIndependent");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(4, 3, false);
    editor.setSelectedDecorationModel("Stone");
    CHECK(editor.placeDecoration({ 1, 1, 1 }));
    const TileDecorations::Brush brush {
        TileDecorations::Style::Pebbles, TileDecorations::Layout::Strip, 3, 1,
    };
    editor.setTileDecorationBrush(brush);
    CHECK(editor.placeDecoration({ 2, 1, 1 }));
    CHECK(editor.decorations()[1].model == "TileDecorationPebblesStrip04");
    CHECK(editor.decorations()[1].rotationDegrees.z == 90.0f);
    CHECK(editor.selectedDecorationModel() == "Stone");
    editor.setSelectedDecorationModel("Tree");
    CHECK(editor.tool() == PuzzleEditor::Tool::Decorations);
    CHECK(editor.tileDecorationBrush() == brush);
    CHECK(editor.placeDecoration({ 3, 1, 1 }));
    CHECK(editor.decorations()[2].model == "Tree");
    CHECK(editor.decorations()[2].rotationDegrees.z == 0.0f);
    CHECK(editor.selectDecoration(1));
    CHECK(editor.tool() == PuzzleEditor::Tool::TileDecorations);
    CHECK(editor.selectedDecorationModel() == "Tree");
    CHECK(editor.tileDecorationBrush() == brush);
    CHECK(editor.selectDecoration(0));
    CHECK(editor.tool() == PuzzleEditor::Tool::Decorations);
    CHECK(editor.selectedDecorationModel() == "Tree");
    editor.setTool(PuzzleEditor::Tool::TileDecorations);
    CHECK(editor.placingDecoration());
    editor.cancelDecorationPlacement();
    CHECK(!editor.placingDecoration());
    CHECK(!editor.placeDecoration({ 2, 2, 1 }));
    CHECK(editor.tileDecorationBrush() == brush);
    CHECK(editor.selectedDecorationModel() == "Tree");
    editor.setTool(PuzzleEditor::Tool::Decorations);
    CHECK(editor.placingDecoration());
    CHECK(editor.decorationPlacementPreview({ 2, 2, 1 })->model == "Tree");
    editor.setTileDecorationBrush(brush);
    CHECK(editor.placingDecoration());
    CHECK(editor.decorationPlacementPreview({ 2, 2, 1 })->rotationDegrees.z == 90.0f);
    editor.setTileDecorationBrush({ brush.style, brush.layout, 7, 5 });
    CHECK(editor.tileDecorationBrush() == brush);
    editor.setTool(PuzzleEditor::Tool::Tiles);
    CHECK(!editor.decorationToolActive());
    CHECK(!editor.placingDecoration());
}

bool fencePointNear(Vec3 left, Vec3 right)
{
    return std::abs(left.x - right.x) < 0.0002f &&
        std::abs(left.y - right.y) < 0.0002f &&
        std::abs(left.z - right.z) < 0.0002f;
}

std::array<Vec3, 2> fenceSlatEndpoints(const Puzzle::Decoration& slats)
{
    constexpr float radiansPerDegree = 0.017453292519943295f;
    const float angle = slats.rotationDegrees.z * radiansPerDegree;
    const Vec3 halfSpan {
        std::cos(angle) * slats.scale.x * 0.5f,
        std::sin(angle) * slats.scale.x * 0.5f,
        0.0f,
    };
    return {{
        { slats.position.x - halfSpan.x, slats.position.y - halfSpan.y, slats.position.z },
        { slats.position.x + halfSpan.x, slats.position.y + halfSpan.y, slats.position.z },
    }};
}

void checkFenceAssembly(const std::vector<Puzzle::Decoration>& decorations, float baseHeight)
{
    std::vector<Vec3> posts;
    std::vector<std::array<Vec3, 2>> spans;
    for (const Puzzle::Decoration& decoration : decorations) {
        CHECK(decoration.model.starts_with("TileDecorationFence"));
        CHECK(std::isfinite(decoration.rotationDegrees.x));
        CHECK(std::isfinite(decoration.rotationDegrees.y));
        checkNear(decoration.position.z, baseHeight, "fence follows supporting wall base");
        CHECK(decoration.scale.y == 1.0f);
        CHECK(decoration.scale.z >= 1.0f && decoration.scale.z <= 1.001f);
        if (decoration.model.starts_with("TileDecorationFencePost")) {
            CHECK(decoration.scale.x == 1.0f);
            posts.push_back(decoration.position);
        } else {
            CHECK(decoration.model.starts_with("TileDecorationFenceSlats"));
            CHECK(std::isfinite(decoration.scale.x) && decoration.scale.x > 0.0f);
            // A new span can reach back to a preserved corner post when the
            // wall is extended after that post was placed.
            CHECK(decoration.scale.x <= 1.10f);
            spans.push_back(fenceSlatEndpoints(decoration));
        }
    }
    CHECK(!spans.empty());
    CHECK(posts.size() >= 2);
    for (const auto& span : spans) {
        for (Vec3 endpoint : span) {
            CHECK_MESSAGE(std::ranges::count_if(posts, [&](Vec3 post) {
                return fencePointNear(post, endpoint);
            }) == 1, "each slat endpoint has exactly one supporting post");
        }
    }
    for (std::size_t first = 0; first < posts.size(); ++first) {
        for (std::size_t second = first + 1; second < posts.size(); ++second) {
            CHECK_MESSAGE(!fencePointNear(posts[first], posts[second]),
                "neighboring spans share one post instead of overlapping posts");
        }
    }
    for (std::size_t first = 0; first < spans.size(); ++first) {
        for (std::size_t second = first + 1; second < spans.size(); ++second) {
            const bool sameDirection = fencePointNear(spans[first][0], spans[second][0]) &&
                fencePointNear(spans[first][1], spans[second][1]);
            const bool reverseDirection = fencePointNear(spans[first][0], spans[second][1]) &&
                fencePointNear(spans[first][1], spans[second][0]);
            CHECK_MESSAGE(!sameDirection && !reverseDirection,
                "painting adjacent cells does not duplicate a slat span");
        }
    }
}

void checkFenceIsOneConnectedChain(const std::vector<Puzzle::Decoration>& decorations)
{
    std::vector<Vec3> posts;
    std::vector<std::array<Vec3, 2>> spans;
    for (const auto& decoration : decorations) {
        if (decoration.model.starts_with("TileDecorationFencePost")) posts.push_back(decoration.position);
        if (decoration.model.starts_with("TileDecorationFenceSlats")) spans.push_back(fenceSlatEndpoints(decoration));
    }
    CHECK(!posts.empty());
    if (posts.empty()) return;
    std::vector<bool> reached(posts.size(), false);
    std::vector<std::size_t> degree(posts.size(), 0);
    reached[0] = true;
    std::vector<std::array<std::size_t, 2>> edges;
    for (const auto& span : spans) {
        const auto first = std::ranges::find_if(posts, [&](Vec3 post) { return fencePointNear(post, span[0]); });
        const auto second = std::ranges::find_if(posts, [&](Vec3 post) { return fencePointNear(post, span[1]); });
        CHECK(first != posts.end() && second != posts.end());
        if (first == posts.end() || second == posts.end()) return;
        const std::size_t a = static_cast<std::size_t>(first - posts.begin());
        const std::size_t b = static_cast<std::size_t>(second - posts.begin());
        ++degree[a];
        ++degree[b];
        edges.push_back({ a, b });
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& edge : edges) {
            if (reached[edge[0]] == reached[edge[1]]) continue;
            reached[edge[0]] = reached[edge[1]] = true;
            changed = true;
        }
    }
    CHECK_MESSAGE(std::ranges::all_of(reached, [](bool value) { return value; }),
        "adjoining painted wall sides form one continuous fence chain");
    CHECK(std::ranges::count(degree, std::size_t { 1 }) == 2);
    CHECK(std::ranges::all_of(degree, [](std::size_t value) { return value == 1 || value == 2; }));

    // Exact duplicate checks alone miss a newly lengthened section painted
    // over an old section after the wall's neighboring cells change.
    for (std::size_t first = 0; first < spans.size(); ++first) {
        const float dx = spans[first][1].x - spans[first][0].x;
        const float dy = spans[first][1].y - spans[first][0].y;
        const float length = std::sqrt(dx * dx + dy * dy);
        if (length <= 0.0002f) continue;
        for (std::size_t second = first + 1; second < spans.size(); ++second) {
            const auto perpendicularDistance = [&](Vec3 point) {
                return std::abs(dx * (point.y - spans[first][0].y) -
                    dy * (point.x - spans[first][0].x)) / length;
            };
            if (perpendicularDistance(spans[second][0]) >= 0.0002f ||
                perpendicularDistance(spans[second][1]) >= 0.0002f) continue;
            const auto projection = [&](Vec3 point) {
                return (dx * (point.x - spans[first][0].x) +
                    dy * (point.y - spans[first][0].y)) / length;
            };
            const float a = projection(spans[second][0]);
            const float b = projection(spans[second][1]);
            const float overlap = std::min(length, std::max(a, b)) -
                std::max(0.0f, std::min(a, b));
            CHECK_MESSAGE(overlap <= 0.0002f,
                "neighbor changes never produce overlapping fence sections");
        }
    }
}

void testFenceIsModularAcrossArbitraryWallLengths()
{
    TEST("fenceIsModularAcrossArbitraryWallLengths");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(7, 3, false);
    for (int x = 1; x <= 5; ++x) {
        CHECK(editor.setCell({ x, 1, 1 }, TileType::Wall));
    }
    editor.setTileDecorationBrush({
        TileDecorations::Style::Fence, TileDecorations::Layout::Edge, 2, 0,
    });
    CHECK(editor.selectedTileDecorationModel() == "TileDecorationFenceSlats03");
    const auto firstPreview = editor.decorationPlacementPreviews({ 1, 1, 2 });
    CHECK(!firstPreview.empty());
    if (firstPreview.empty()) return;
    CHECK(editor.decorationPlacementPreviews({ 1, 1, 2 }) == firstPreview);
    CHECK(editor.decorationPlacementPreview({ 1, 1, 2 }) == firstPreview.front());
    checkFenceAssembly(firstPreview, 1.0f);

    const auto beforeStroke = editor.historyStats();
    (void)editor.beginStroke();
    for (int x = 1; x <= 5; ++x) {
        const auto preview = editor.decorationPlacementPreviews({ x, 1, 2 });
        CHECK(!preview.empty());
        CHECK(editor.placeDecoration({ x, 1, 2 }));
        checkFenceAssembly(editor.decorations(), 1.0f);
    }
    editor.endStroke();
    CHECK(editor.historyStats().undoRecords == beforeStroke.undoRecords + 1);
    const auto placed = editor.decorations();
    CHECK(std::ranges::all_of(placed, [](const auto& decoration) {
        return !decoration.model.starts_with("TileDecorationFenceSlats") ||
            decoration.model == "TileDecorationFenceSlats03";
    }));
    CHECK(!editor.placeDecoration({ 3, 1, 2 }));
    CHECK(editor.decorations() == placed);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().empty());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.decorations() == placed);
    CHECK(!editor.selectedDecorationIndex());

    const auto path = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    CHECK(Puzzle::loadFromFile(path).decorations() == placed);
    CHECK(Puzzle::loadFromFile(project.runtime / "puzzles/puzzle0.scr").decorations() == placed);
    auto loaded = makeEditor(project);
    CHECK(loaded.decorations() == placed);
    CHECK(loaded.selectDecoration(0));
    CHECK(loaded.tool() == PuzzleEditor::Tool::TileDecorations);
}

void testFenceRotationCornersAndOppositeEdgesFollowWallBevels()
{
    TEST("fenceRotationCornersAndOppositeEdgesFollowWallBevels");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(5, 5, false);
    CHECK(editor.setCell({ 2, 2, 1 }, TileType::Wall));
    for (uint8_t quarterTurns = 0; quarterTurns < 4; ++quarterTurns) {
        editor.setTileDecorationBrush({
            TileDecorations::Style::Fence, TileDecorations::Layout::Edge, 0, quarterTurns,
        });
        const auto preview = editor.decorationPlacementPreviews({ 2, 2, 2 });
        CHECK(!preview.empty());
        if (preview.empty()) return;
        checkFenceAssembly(preview, 1.0f);
        for (const Puzzle::Decoration& decoration : preview) {
            if (!decoration.model.starts_with("TileDecorationFenceSlats")) continue;
            for (Vec3 endpoint : fenceSlatEndpoints(decoration)) {
                CHECK(quarterTurns != 0 || endpoint.y < 2.5f);
                CHECK(quarterTurns != 1 || endpoint.x > 2.5f);
                CHECK(quarterTurns != 2 || endpoint.y > 2.5f);
                CHECK(quarterTurns != 3 || endpoint.x < 2.5f);
            }
        }
    }
    for (TileDecorations::Layout layout : {
        TileDecorations::Layout::Corner, TileDecorations::Layout::Strip,
        TileDecorations::Layout::End,
    }) {
        editor.setTileDecorationBrush({ TileDecorations::Style::Fence, layout, 1, 0 });
        const auto preview = editor.decorationPlacementPreviews({ 2, 2, 2 });
        CHECK(!preview.empty());
        if (preview.empty()) return;
        checkFenceAssembly(preview, 1.0f);
        if (layout == TileDecorations::Layout::Corner) {
            CHECK_MESSAGE(std::ranges::any_of(preview, [](const auto& decoration) {
                if (!decoration.model.starts_with("TileDecorationFenceSlats")) return false;
                const float angle = decoration.rotationDegrees.z * 0.017453292519943295f;
                return std::abs(std::sin(angle)) > 0.01f && std::abs(std::cos(angle)) > 0.01f;
            }), "adjacent wall edges connect through an angled bevel span");
        }
        if (layout == TileDecorations::Layout::Strip) {
            bool north = false;
            bool south = false;
            for (const Puzzle::Decoration& decoration : preview) {
                if (!decoration.model.starts_with("TileDecorationFenceSlats")) continue;
                CHECK(decoration.position.y < 2.5f || decoration.position.y > 2.5f);
                north |= decoration.position.y < 2.5f;
                south |= decoration.position.y > 2.5f;
            }
            CHECK(north && south);
        }
    }
}

void testFenceRejectsMissingOrHiddenWallSupportWithoutRerolling()
{
    TEST("fenceRejectsMissingOrHiddenWallSupportWithoutRerolling");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(5, 5, false);
    editor.setTileDecorationBrush({
        TileDecorations::Style::Fence, TileDecorations::Layout::Edge, 0, 0, true,
    });
    const auto pendingVariant = editor.tileDecorationBrush().variant;
    CHECK(editor.decorationPlacementPreviews({ 2, 2, 1 }).empty());
    CHECK(editor.decorationPlacementPreviews({ 2, 2, 2 }).empty());
    CHECK(!editor.placeDecoration({ 2, 2, 2 }));
    CHECK(editor.tileDecorationBrush().variant == pendingVariant);
    CHECK(editor.decorations().empty());
    CHECK(editor.setCell({ 2, 2, 1 }, TileType::CliffWall02));
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::CliffWall));
    CHECK(editor.decorationPlacementPreviews({ 2, 2, 2 }).empty());
    CHECK(!editor.placeDecoration({ 2, 2, 2 }));
    CHECK(editor.tileDecorationBrush().variant == pendingVariant);
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::Air));
    const auto preview = editor.decorationPlacementPreviews({ 2, 2, 2 });
    CHECK(!preview.empty());
    if (preview.empty()) return;
    CHECK(editor.decorationPlacementPreviews({ 2, 2, 2 }) == preview);
    checkFenceAssembly(preview, 1.0f);
    CHECK(!editor.placeDecoration({ -1, 2, 2 }));
    CHECK(editor.decorationPlacementPreviews({ 2, 2, 2 }) == preview);
    CHECK(editor.placeDecoration({ 2, 2, 2 }));
    CHECK(editor.decorations() == preview);
    CHECK(editor.tileDecorationBrush().variant != pendingVariant);
    const auto nextVariant = editor.tileDecorationBrush().variant;
    CHECK(!editor.placeDecoration({ 2, 2, 2 }));
    CHECK(editor.tileDecorationBrush().variant == nextVariant);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().empty());
    CHECK(editor.tileDecorationBrush().variant == nextVariant);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.decorations() == preview);

    // The locked layer denotes the wall itself, including when the picked
    // surface belongs to a different visible layer.
    editor.setLayerLocked(true);
    editor.setActiveLayer(1);
    CHECK(editor.decorationPlacementPreviews({ 1, 2, 0 }).empty());
    CHECK(editor.setCell({ 1, 2, 1 }, TileType::WallStone02));
    const auto locked = editor.decorationPlacementPreviews({ 1, 2, 0 });
    CHECK(!locked.empty());
    if (!locked.empty()) {
        auto combined = editor.decorations();
        combined.insert(combined.end(), locked.begin(), locked.end());
        checkFenceAssembly(combined, 1.0f);
    }
    editor.setActiveLayer(0);
    CHECK(editor.decorationPlacementPreviews({ 1, 2, 2 }).empty());
}

void testFenceJoinsSeparatelyPaintedEdgesAndRepairsMissingPosts()
{
    TEST("fenceJoinsSeparatelyPaintedEdgesAndRepairsMissingPosts");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(4, 4, false);
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::CliffWall));
    editor.setTileDecorationBrush({
        TileDecorations::Style::Fence, TileDecorations::Layout::Edge, 3, 0,
    });
    CHECK(editor.placeDecoration({ 1, 1, 2 }));
    const auto firstEdge = editor.decorations();
    checkFenceAssembly(firstEdge, 1.0f);
    editor.rotateTileDecorationBrush();
    const auto secondEdge = editor.decorationPlacementPreviews({ 1, 1, 2 });
    CHECK(!secondEdge.empty());
    CHECK(editor.placeDecoration({ 1, 1, 2 }));
    CHECK(editor.decorations().size() == firstEdge.size() + secondEdge.size());
    checkFenceAssembly(editor.decorations(), 1.0f);
    CHECK_MESSAGE(std::ranges::any_of(editor.decorations(), [](const auto& decoration) {
        if (!decoration.model.starts_with("TileDecorationFenceSlats")) return false;
        const float angle = decoration.rotationDegrees.z * 0.017453292519943295f;
        return std::abs(std::sin(angle)) > 0.01f && std::abs(std::cos(angle)) > 0.01f;
    }), "painting a second adjoining edge fills its beveled corner join");
    const auto postToRemove = std::ranges::find_if(secondEdge, [](const auto& decoration) {
        return decoration.model.starts_with("TileDecorationFencePost");
    });
    CHECK(postToRemove != secondEdge.end());
    if (postToRemove == secondEdge.end()) return;
    const auto postIndex = std::ranges::find(editor.decorations(), *postToRemove);
    CHECK(postIndex != editor.decorations().end());
    if (postIndex == editor.decorations().end()) return;
    const std::size_t index = static_cast<std::size_t>(postIndex - editor.decorations().begin());
    CHECK(editor.selectDecoration(index));
    CHECK(editor.deleteSelectedDecoration());
    // Selection identifies a fence part without discarding the pending edge
    // orientation. Painting repairs support without adding duplicate slats.
    const auto repair = editor.decorationPlacementPreviews({ 1, 1, 2 });
    CHECK(repair.size() == 1);
    if (repair.size() != 1) return;
    CHECK(repair.front().model.starts_with("TileDecorationFencePost"));
    CHECK(editor.placeDecoration({ 1, 1, 2 }));
    checkFenceAssembly(editor.decorations(), 1.0f);
}

void testFenceWallExtensionPreservesTheOriginalSpanAndSharesItsPost()
{
    TEST("fenceWallExtensionPreservesTheOriginalSpanAndSharesItsPost");
    TemporaryProject project;
    auto editor = makeEditor(project);
    for (TileType wall : { TileType::Wall, TileType::CliffWall }) {
        editor.newDocument(5, 4, false);
        CHECK(editor.setCell({ 1, 1, 1 }, wall));
        editor.setTileDecorationBrush({
            TileDecorations::Style::Fence, TileDecorations::Layout::Edge, 1, 0,
        });
        CHECK(editor.placeDecoration({ 1, 1, 2 }));
        const auto original = editor.decorations();
        checkFenceAssembly(original, 1.0f);
        CHECK(editor.setCell({ 2, 1, 1 }, wall));
        CHECK(editor.decorationPlacementPreviews({ 1, 1, 2 }).empty());
        CHECK(!editor.placeDecoration({ 1, 1, 2 }));
        CHECK(editor.decorations() == original);

        const auto extension = editor.decorationPlacementPreviews({ 2, 1, 2 });
        CHECK(!extension.empty());
        CHECK(editor.placeDecoration({ 2, 1, 2 }));
        const auto extended = editor.decorations();
        CHECK(extended.size() == original.size() + extension.size());
        CHECK(extended.size() >= original.size());
        if (extended.size() < original.size()) return;
        CHECK(std::equal(original.begin(), original.end(), extended.begin()));
        checkFenceAssembly(extended, 1.0f);
        checkFenceIsOneConnectedChain(extended);
        CHECK(editor.decorationPlacementPreviews({ 1, 1, 2 }).empty());
        CHECK(editor.decorationPlacementPreviews({ 2, 1, 2 }).empty());
        CHECK(editor.tryUndoEdit());
        CHECK(editor.decorations() == original);
        CHECK(editor.tryRedoEdit());
        CHECK(editor.decorations() == extended);
    }
}

void testFenceConcaveWallSidesJoinThroughTheirExistingPosts()
{
    TEST("fenceConcaveWallSidesJoinThroughTheirExistingPosts");
    TemporaryProject project;
    auto editor = makeEditor(project);
    for (TileType wall : { TileType::Wall, TileType::CliffWall }) {
        editor.newDocument(5, 5, false);
        CHECK(editor.setCell({ 1, 1, 1 }, wall));
        CHECK(editor.setCell({ 2, 1, 1 }, wall));
        CHECK(editor.setCell({ 1, 2, 1 }, wall));
        editor.setTileDecorationBrush({
            TileDecorations::Style::Fence, TileDecorations::Layout::Edge, 2, 2,
        });
        CHECK(editor.placeDecoration({ 2, 1, 2 }));
        const auto south = editor.decorations();
        checkFenceAssembly(south, 1.0f);
        editor.rotateTileDecorationBrush(-1);
        const auto east = editor.decorationPlacementPreviews({ 1, 2, 2 });
        CHECK(!east.empty());
        CHECK_MESSAGE(std::ranges::any_of(east, [](const auto& decoration) {
            if (!decoration.model.starts_with("TileDecorationFenceSlats")) return false;
            const float angle = decoration.rotationDegrees.z * 0.017453292519943295f;
            return std::abs(std::sin(angle)) > 0.01f && std::abs(std::cos(angle)) > 0.01f;
        }), "perpendicular wall sides receive a connector across the concave notch");
        CHECK(editor.placeDecoration({ 1, 2, 2 }));
        const auto joined = editor.decorations();
        CHECK(joined.size() == south.size() + east.size());
        checkFenceAssembly(joined, 1.0f);
        checkFenceIsOneConnectedChain(joined);
        CHECK(editor.decorationPlacementPreviews({ 1, 2, 2 }).empty());
        CHECK(editor.tryUndoEdit());
        CHECK(editor.decorations() == south);
        CHECK(editor.tryRedoEdit());
        CHECK(editor.decorations() == joined);
    }
}

void testGroundFencesShareTheirPostsAcrossTiles()
{
    TEST("groundFencesShareTheirPostsAcrossTiles");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(6, 4, false);
    constexpr float inset = TileDecorations::groundFenceInset;
    const auto posts = [&] {
        std::vector<Vec3> found;
        for (const auto& decoration : editor.decorations()) {
            if (TileDecorations::isFencePost(decoration.model)) found.push_back(decoration.position);
        }
        return found;
    };
    const auto sections = [&] {
        std::vector<Puzzle::Decoration> found;
        for (const auto& decoration : editor.decorations()) {
            if (TileDecorations::isFenceSlats(decoration.model)) found.push_back(decoration);
        }
        return found;
    };
    const auto hasPost = [&](float x, float y) {
        return std::ranges::count_if(posts(), [&](Vec3 p) {
            return std::abs(p.x - x) < .0005f && std::abs(p.y - y) < .0005f && std::abs(p.z - 1.0f) < .0005f;
        }) == 1;
    };
    // Every section's two ends stand on a post.
    const auto endsOnPosts = [&] {
        return std::ranges::all_of(sections(), [&](const auto& section) {
            const float yaw = section.rotationDegrees.z * 3.14159265f / 180.0f;
            const float half = section.scale.x * .5f;
            return hasPost(section.position.x - std::cos(yaw) * half, section.position.y - std::sin(yaw) * half) &&
                hasPost(section.position.x + std::cos(yaw) * half, section.position.y + std::sin(yaw) * half);
        });
    };

    editor.setTileDecorationBrush({ TileDecorations::Style::LogRail, TileDecorations::Layout::Edge, 1, 0 });
    CHECK(editor.selectedTileDecorationModel() == "TileDecorationLogRailSection02");
    const auto preview = editor.decorationPlacementPreviews({ 1, 1, 1 });
    CHECK(preview.size() == 3);
    CHECK(editor.placeDecoration({ 1, 1, 1 }));
    CHECK(sections().size() == 1 && posts().size() == 2);
    CHECK(hasPost(1 + inset, 1 + inset) && hasPost(2 - inset, 1 + inset));
    CHECK(std::ranges::all_of(editor.decorations(), [](const auto& decoration) {
        return decoration.model == "TileDecorationLogRailSection02" ||
            decoration.model == "TileDecorationLogRailPost02";
    }));
    // Painting the same edge again adds nothing.
    CHECK(editor.decorationPlacementPreviews({ 1, 1, 1 }).empty());

    // The next tile's run reaches back to the first run's end post.
    CHECK(editor.placeDecoration({ 2, 1, 1 }));
    CHECK(sections().size() == 2 && posts().size() == 3);
    CHECK(hasPost(3 - inset, 1 + inset));
    CHECK(std::abs(sections()[1].scale.x - 1.0f) < .0005f);
    CHECK(endsOnPosts());

    // A corner turns at one post shared by both of its edges, and the run
    // before it reaches its north-west post.
    editor.setTileDecorationBrush({ TileDecorations::Style::Wattle, TileDecorations::Layout::Corner, 0, 0 });
    CHECK(editor.placeDecoration({ 3, 1, 1 }));
    CHECK(sections().size() == 4 && posts().size() == 5);
    CHECK(hasPost(4 - inset, 1 + inset) && hasPost(4 - inset, 2 - inset));
    CHECK(endsOnPosts());

    // A run below the corner joins its south post.
    editor.setTileDecorationBrush({ TileDecorations::Style::Rope, TileDecorations::Layout::Edge, 3, 1 });
    CHECK(editor.placeDecoration({ 3, 2, 1 }));
    CHECK(sections().size() == 5 && posts().size() == 6);
    CHECK(endsOnPosts());

    // Randomizing keeps each piece's fence.
    CHECK(editor.randomizeFences(99U));
    CHECK(std::ranges::all_of(editor.decorations(), [](const auto& decoration) {
        const auto brush = TileDecorations::brushForModel(decoration.model);
        return brush && TileDecorations::isGroundFence(brush->style);
    }));
}

void testRandomizeFencesChangesOnlyVariantsAsOneUndoStep()
{
    TEST("randomizeFencesChangesOnlyVariantsAsOneUndoStep");
    TemporaryProject project;
    auto authored = makeEditor(project);
    authored.newDocument(20, 3, false);
    for (int x = 1; x <= 18; ++x) {
        CHECK(authored.setCell({ x, 1, 1 }, TileType::Wall));
    }
    authored.setTileDecorationBrush({
        TileDecorations::Style::Fence, TileDecorations::Layout::Edge, 0, 0,
    });
    for (int x = 1; x <= 18; ++x) {
        CHECK(authored.placeDecoration({ x, 1, 2 }));
    }
    authored.setTileDecorationBrush({
        TileDecorations::Style::Grass, TileDecorations::Layout::Corner, 2, 3,
    });
    CHECK(authored.placeDecoration({ 1, 2, 1 }));
    authored.setSelectedDecorationModel("Stone");
    CHECK(authored.placeDecoration({ 2, 2, 1 }));
    CHECK(authored.selectDecoration(0));
    auto transformed = *authored.selectedDecoration();
    transformed.rotationDegrees = { 11.0f, -7.0f, 32.0f };
    transformed.scale = { 0.7f, 1.2f, 0.9f };
    transformed.pointLight = Puzzle::Decoration::PointLight {};
    CHECK(authored.updateSelectedDecoration(transformed));
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(authored.saveDocument(source));

    auto editor = makeEditor(project);
    CHECK(editor.loadDocument(source, false));
    CHECK(editor.selectDecoration(0));
    const auto before = editor.documentDefinition();
    const auto pendingBrush = editor.tileDecorationBrush();
    CHECK(!editor.canUndo());
    CHECK(editor.randomizeFences(12345U));
    const auto randomized = editor.documentDefinition();
    CHECK(editor.historyStats().undoRecords == 1);
    CHECK(editor.selectedDecorationIndex() == 0U);
    CHECK(editor.tileDecorationBrush() == pendingBrush);
    auto expected = before;
    std::array<bool, 4> seenSlats {};
    std::array<bool, 4> seenPosts {};
    std::size_t changed = 0;
    for (std::size_t index = 0; index < before.decorations.size(); ++index) {
        const auto& original = before.decorations[index];
        const auto& replacement = randomized.decorations[index];
        if (!original.model.starts_with("TileDecorationFence")) {
            CHECK(replacement == original);
            continue;
        }
        const bool post = original.model.starts_with("TileDecorationFencePost");
        CHECK(replacement.model.starts_with(post
            ? "TileDecorationFencePost" : "TileDecorationFenceSlats"));
        const auto brush = TileDecorations::brushForModel(replacement.model);
        CHECK(brush && brush->style == TileDecorations::Style::Fence);
        if (brush) (post ? seenPosts : seenSlats)[brush->variant] = true;
        changed += replacement.model != original.model;
        expected.decorations[index].model = replacement.model;
    }
    CHECK(changed > 0);
    CHECK(std::ranges::all_of(seenSlats, [](bool seen) { return seen; }));
    CHECK(std::ranges::all_of(seenPosts, [](bool seen) { return seen; }));
    CHECK(randomized == expected);
    CHECK(Puzzle::loadDefinitionFromFile(source) == before);
    CHECK(!editor.randomizeFences(12345U));
    CHECK(editor.historyStats().undoRecords == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == before);
    CHECK(!editor.canUndo());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentDefinition() == randomized);
    CHECK(editor.saveDocument(source));
    CHECK(Puzzle::loadDefinitionFromFile(source) == randomized);
    CHECK(Puzzle::loadDefinitionFromFile(project.runtime / "puzzles/puzzle0.scr") == randomized);

    editor.newDocument(2, 2, false);
    editor.setSelectedDecorationModel("Stone");
    CHECK(editor.placeDecoration({ 1, 1, 1 }));
    const auto withoutFences = editor.documentDefinition();
    const auto history = editor.historyStats().undoRecords;
    CHECK(!editor.randomizeFences(12345U));
    CHECK(editor.documentDefinition() == withoutFences);
    CHECK(editor.historyStats().undoRecords == history);
}

void testRandomTileDecorationPreviewMatchesEachPlacement()
{
    TEST("randomTileDecorationPreviewMatchesEachPlacement");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(4, 3, false);
    editor.setTileDecorationBrush({
        TileDecorations::Style::Grass, TileDecorations::Layout::Corner, 0, 1, true,
    });
    const GridPosition3 surface { 2, 1, 1 };
    CHECK(editor.tileDecorationBrush().randomVariation);
    CHECK(editor.tileDecorationBrush().variant < TileDecorations::variantCount);
    const auto firstPreview = editor.decorationPlacementPreview(surface);
    CHECK(firstPreview.has_value());
    if (!firstPreview) return;
    CHECK(editor.decorationPlacementPreview(surface) == firstPreview);
    CHECK(editor.decorationPlacementPreview({ 1, 1, 1 })->model == firstPreview->model);
    CHECK(!editor.placeDecoration({ -1, 0, 1 }));
    CHECK(editor.decorationPlacementPreview(surface) == firstPreview);

    for (int placement = 0; placement < 16; ++placement) {
        const auto preview = editor.decorationPlacementPreview(surface);
        CHECK(preview.has_value());
        if (!preview) return;
        const uint8_t variant = editor.tileDecorationBrush().variant;
        CHECK(preview->rotationDegrees.z == 90.0f);
        CHECK(editor.placeDecoration(surface));
        CHECK(editor.decorations().back() == *preview);
        CHECK(!editor.selectedDecorationIndex());
        CHECK(!editor.selectedDecoration());
        CHECK(editor.tileDecorationBrush().randomVariation);
        CHECK(editor.tileDecorationBrush().variant < TileDecorations::variantCount);
        CHECK(editor.tileDecorationBrush().variant != variant);
        const auto nextPreview = editor.decorationPlacementPreview(surface);
        CHECK(nextPreview && nextPreview->model != preview->model);
        CHECK(editor.decorationPlacementPreview(surface) == nextPreview);
    }

    const auto placed = editor.decorations();
    const auto nextPreview = editor.decorationPlacementPreview(surface);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().size() == placed.size() - 1);
    CHECK(editor.decorationPlacementPreview(surface) == nextPreview);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.decorations() == placed);
    CHECK(!editor.selectedDecoration());
    CHECK(editor.decorationPlacementPreview(surface) == nextPreview);
    const auto path = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    CHECK(Puzzle::loadFromFile(path).decorations() == placed);
    CHECK(Puzzle::loadFromFile(project.runtime / "puzzles/puzzle0.scr").decorations() == placed);
}

void testRandomTileDecorationBrushChangesKeepPendingVariant()
{
    TEST("randomTileDecorationBrushChangesKeepPendingVariant");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(4, 3, false);
    editor.setTileDecorationBrush({
        TileDecorations::Style::Grass, TileDecorations::Layout::Edge, 0, 0, true,
    });
    const auto pendingVariant = editor.tileDecorationBrush().variant;
    auto brush = editor.tileDecorationBrush();
    brush.style = TileDecorations::Style::Pebbles;
    brush.layout = TileDecorations::Layout::End;
    brush.variant = static_cast<uint8_t>((pendingVariant + 1) % TileDecorations::variantCount);
    editor.setTileDecorationBrush(brush);
    CHECK(editor.tileDecorationBrush().variant == pendingVariant);
    CHECK(editor.tileDecorationBrush().style == TileDecorations::Style::Pebbles);
    CHECK(editor.tileDecorationBrush().layout == TileDecorations::Layout::End);
    CHECK(editor.tileDecorationBrush().randomVariation);

    const GridPosition3 surface { 2, 1, 1 };
    const auto model = editor.selectedTileDecorationModel();
    editor.rotateTileDecorationBrush();
    CHECK(editor.tileDecorationBrush().quarterTurns == 1);
    CHECK(editor.tileDecorationBrush().variant == pendingVariant);
    CHECK(editor.tileDecorationBrush().randomVariation);
    CHECK(editor.selectedTileDecorationModel() == model);
    CHECK(editor.decorationPlacementPreview(surface)->rotationDegrees.z == 90.0f);
    editor.rotateTileDecorationBrush(3);
    CHECK(editor.tileDecorationBrush().quarterTurns == 0);
    editor.rotateTileDecorationBrush(-1);
    CHECK(editor.tileDecorationBrush().quarterTurns == 3);
    editor.rotateTileDecorationBrush(std::numeric_limits<int>::max());
    CHECK(editor.tileDecorationBrush().quarterTurns == 2);
    editor.rotateTileDecorationBrush(std::numeric_limits<int>::min());
    CHECK(editor.tileDecorationBrush().quarterTurns == 2);
    CHECK(editor.tileDecorationBrush().variant == pendingVariant);

    editor.cancelDecorationPlacement();
    CHECK(!editor.placingDecoration());
    editor.setTileDecorationBrush(editor.tileDecorationBrush());
    CHECK(editor.placingDecoration());
    CHECK(editor.tileDecorationBrush().variant == pendingVariant);
    editor.setSelectedDecorationModel("Stone");
    CHECK(editor.placeDecoration(surface));
    CHECK(editor.tileDecorationBrush().variant == pendingVariant);
    const auto placedMesh = editor.decorations().back();
    editor.setTool(PuzzleEditor::Tool::TileDecorations);
    editor.rotateTileDecorationBrush();
    CHECK(editor.decorations().back() == placedMesh);
    CHECK(editor.tileDecorationBrush().variant == pendingVariant);

    brush = editor.tileDecorationBrush();
    brush.randomVariation = false;
    brush.variant = 2;
    editor.setTileDecorationBrush(brush);
    const auto fixed = editor.decorationPlacementPreview(surface);
    CHECK(fixed && fixed->model == "TileDecorationPebblesEnd03");
    CHECK(editor.placeDecoration(surface));
    CHECK(editor.decorations().back() == *fixed);
    CHECK(editor.tileDecorationBrush().variant == 2);
    CHECK(!editor.tileDecorationBrush().randomVariation);
    CHECK(editor.decorationPlacementPreview(surface) == fixed);
    CHECK(editor.placeDecoration(surface));
    CHECK(editor.decorations().back() == *fixed);
    editor.rotateTileDecorationBrush();
    CHECK(editor.tileDecorationBrush().variant == 2);
    CHECK(!editor.tileDecorationBrush().randomVariation);
}

void testMossAndLeavesBrushPlacementAndRoundTrip()
{
    TEST("mossAndLeavesBrushPlacementAndRoundTrip");
    for (const auto& [style, prefix] : {
             std::pair { TileDecorations::Style::Moss, "TileDecorationMoss" },
             std::pair { TileDecorations::Style::Leaves, "TileDecorationLeaves" },
         }) {
        TemporaryProject project;
        auto editor = makeEditor(project);
        editor.newDocument(5, 3, false);
        editor.setActiveLayer(1);
        editor.setLayerLocked(true);
        editor.setTileDecorationBrush({
            style, TileDecorations::Layout::Edge, 0, 0, true,
        });
        for (std::size_t index = 0; index < TileDecorations::layouts.size(); ++index) {
            auto brush = editor.tileDecorationBrush();
            brush.layout = TileDecorations::layouts[index];
            editor.setTileDecorationBrush(brush);
            editor.rotateTileDecorationBrush();
            const GridPosition3 target { static_cast<int>(index), 1, 0 };
            const auto preview = editor.decorationPlacementPreview(target);
            CHECK(preview.has_value());
            if (!preview) return;
            CHECK(preview->model.starts_with(prefix));
            CHECK(preview->position.z == 1.0f);
            CHECK(preview->rotationDegrees.z == static_cast<float>(((index + 1) % 4) * 90));
            CHECK(!editor.placeDecoration({ -1, 1, 0 }));
            CHECK(editor.decorationPlacementPreview(target) == preview);
            CHECK(editor.placeDecoration(target));
            CHECK(editor.decorations().back() == *preview);
            CHECK(!editor.selectedDecorationIndex());
            const auto next = editor.decorationPlacementPreview(target);
            CHECK(next && next->model != preview->model);
        }

        const auto placed = editor.decorations();
        const auto path = project.source / "puzzles/puzzle0.scr";
        CHECK(editor.saveDocument(path));
        CHECK(Puzzle::loadFromFile(path).decorations() == placed);
        CHECK(Puzzle::loadFromFile(project.runtime / "puzzles/puzzle0.scr").decorations() == placed);
        auto loaded = makeEditor(project);
        CHECK(loaded.decorations() == placed);
        CHECK(loaded.selectDecoration(0));
        CHECK(loaded.tool() == PuzzleEditor::Tool::TileDecorations);
        loaded.setTileDecorationBrush({
            style, TileDecorations::Layout::End, 3, 2,
        });
        const auto fixed = loaded.decorationPlacementPreview({ 4, 1, 1 });
        CHECK(fixed && fixed->model == std::string(prefix) + "End04");
        CHECK(fixed && fixed->rotationDegrees.z == 180.0f);
        CHECK(loaded.placeDecoration({ 4, 1, 1 }));
        CHECK(loaded.decorations().back() == *fixed);
        CHECK(loaded.decorationPlacementPreview({ 4, 1, 1 }) == fixed);
    }
}

void testDecorationPlacementRequiresExplicitSelection()
{
    TEST("decorationPlacementRequiresExplicitSelection");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(4, 3, false);
    editor.setSelectedDecorationModel("Stone");
    CHECK(!editor.selectedDecoration());
    for (int x = 1; x <= 2; ++x) {
        CHECK(editor.placeDecoration({ x, 1, 1 }));
        CHECK(!editor.selectedDecorationIndex());
        CHECK(!editor.selectedDecoration());
        CHECK(!editor.beginSelectedDecorationTransform());
        CHECK(!editor.updateSelectedDecoration(editor.decorations().back()));
    }

    CHECK(editor.selectDecoration(0));
    auto selected = *editor.selectedDecoration();
    selected.position.z += 0.25f;
    CHECK(editor.beginSelectedDecorationTransform());
    CHECK(editor.previewSelectedDecorationTransform(selected));
    CHECK(editor.endSelectedDecorationTransform());
    CHECK(*editor.selectedDecoration() == selected);
    editor.setTileDecorationBrush({
        TileDecorations::Style::Grass, TileDecorations::Layout::Corner, 0, 1, true,
    });
    for (int x = 1; x <= 2; ++x) {
        const auto preview = editor.decorationPlacementPreview({ x, 2, 1 });
        CHECK(preview.has_value());
        CHECK(editor.placeDecoration({ x, 2, 1 }));
        CHECK(editor.decorations().back() == *preview);
        CHECK(editor.selectedDecorationIndex() == 0U);
        CHECK(*editor.selectedDecoration() == selected);
    }
    editor.setSelectedDecorationModel("Tree");
    CHECK(editor.placeDecoration({ 3, 1, 1 }));
    CHECK(editor.selectedDecorationIndex() == 0U);
    CHECK(*editor.selectedDecoration() == selected);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().size() == 4);
    CHECK(editor.selectedDecorationIndex() == 0U);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.decorations().size() == 5);
    CHECK(editor.selectedDecorationIndex() == 0U);
    CHECK(*editor.selectedDecoration() == selected);

    CHECK(editor.selectDecoration(2));
    CHECK(editor.tool() == PuzzleEditor::Tool::TileDecorations);
    const auto original = *editor.selectedDecoration();
    auto transformed = original;
    transformed.position.x += 0.125f;
    CHECK(editor.updateSelectedDecoration(transformed));
    CHECK(*editor.selectedDecoration() == transformed);
    CHECK(editor.tryUndoEdit());
    CHECK(*editor.selectedDecoration() == original);
    editor.clearDecorationSelection();
    CHECK(editor.placeDecoration({ 3, 2, 1 }));
    CHECK(!editor.selectedDecorationIndex());
    CHECK(!editor.beginSelectedDecorationTransform());
}

void testDecorationPlacementHonorsLockedLayerAndPendingVariation()
{
    TEST("decorationPlacementHonorsLockedLayerAndPendingVariation");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(4, 3, false);
    editor.addLayerAbove();
    editor.setActiveLayer(0);
    editor.setLayerLocked(true);
    editor.setSelectedDecorationModel("Stone");
    const auto meshPreview = editor.decorationPlacementPreview({ 1, 1, 2 });
    CHECK(meshPreview && meshPreview->position.z == 0.0f);
    CHECK(editor.placeDecoration({ 1, 1, 2 }));
    CHECK(editor.decorations().back() == *meshPreview);
    CHECK(!editor.selectedDecorationIndex());

    editor.setActiveLayer(1);
    editor.setTileDecorationBrush({
        TileDecorations::Style::Grass, TileDecorations::Layout::Corner, 0, 3, true,
    });
    const auto tilePreview = editor.decorationPlacementPreview({ 2, 1, 2 });
    CHECK(tilePreview && tilePreview->position.z == 1.0f);
    CHECK(tilePreview && tilePreview->rotationDegrees.z == 270.0f);
    CHECK(editor.decorationPlacementPreview({ 2, 1, 0 }) == tilePreview);
    CHECK(!editor.placeDecoration({ -1, 1, 2 }));
    CHECK(editor.decorationPlacementPreview({ 2, 1, 2 }) == tilePreview);
    CHECK(editor.placeDecoration({ 2, 1, 2 }));
    CHECK(editor.decorations().back() == *tilePreview);
    CHECK(!editor.selectedDecorationIndex());
    const auto nextPreview = editor.decorationPlacementPreview({ 2, 1, 0 });
    CHECK(nextPreview && nextPreview->model != tilePreview->model);
    CHECK(nextPreview && nextPreview->position.z == 1.0f);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.decorations().size() == 1);
    CHECK(editor.decorationPlacementPreview({ 2, 1, 2 }) == nextPreview);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.decorations().back() == *tilePreview);
    CHECK(editor.decorationPlacementPreview({ 2, 1, 2 }) == nextPreview);

    editor.setActiveLayer(2);
    CHECK(editor.decorationPlacementPreview({ 2, 1, 0 })->position.z == 2.0f);
    CHECK(editor.decorationPlacementPreview({ 2, 1, 0 })->model == nextPreview->model);
    editor.setLayerLocked(false);
    CHECK(editor.decorationPlacementPreview({ 2, 1, 0 })->position.z == 0.0f);
    CHECK(editor.decorationPlacementPreview({ 2, 1, 0 })->model == nextPreview->model);
    CHECK(editor.placeDecoration({ 2, 1, 0 }));
    CHECK(editor.decorations().back().position.z == 0.0f);
}

void testDecorationLayerLockProtectsSelectionAndTransformBoundaries()
{
    TEST("decorationLayerLockProtectsSelectionAndTransformBoundaries");
    for (const auto* model : { "Stone", "TileDecorationGrassCorner01", "TileDecorationMossCorner01" }) {
        TemporaryProject project;
        auto author = makeEditor(project);
        author.newDocument(4, 3, false);
        author.setSelectedDecorationModel(model);
        CHECK(author.placeDecoration({ 1, 1, 1 }));
        CHECK(author.selectDecoration(0));
        auto original = *author.selectedDecoration();
        original.position.z = 1.25f;
        CHECK(author.updateSelectedDecoration(original));
        CHECK(author.saveDocument(project.source / "puzzles/puzzle0.scr"));
        auto editor = makeEditor(project);
        CHECK(!editor.canUndo());
        CHECK(!editor.canRedo());
        CHECK(!editor.dirty());
        CHECK(editor.selectDecoration(0));
        editor.setActiveLayer(1);
        editor.setLayerLocked(true);
        CHECK(editor.decorationEditable(original));

        auto boundary = original;
        boundary.position.z = 1.0f;
        CHECK(editor.decorationEditable(boundary));
        boundary.position.z = std::nextafter(2.0f, 1.0f);
        CHECK(editor.decorationEditable(boundary));
        boundary.position.z = 2.0f;
        CHECK(!editor.decorationEditable(boundary));
        boundary.position.z = std::nextafter(1.0f, 0.0f);
        CHECK(!editor.decorationEditable(boundary));
        CHECK(!editor.updateSelectedDecoration(boundary));
        CHECK(editor.beginSelectedDecorationTransform());
        boundary.position.z = 2.0f;
        CHECK(!editor.previewSelectedDecorationTransform(boundary));
        CHECK(*editor.selectedDecoration() == original);
        CHECK(editor.endSelectedDecorationTransform());
        CHECK(!editor.canUndo());

        // A retained selection cannot be edited or reselected on another layer.
        editor.setActiveLayer(0);
        CHECK(editor.selectedDecorationIndex() == 0U);
        CHECK(!editor.decorationEditable(*editor.selectedDecoration()));
        boundary.position.z = 0.75f;
        CHECK(editor.decorationEditable(boundary));
        CHECK(!editor.selectDecoration(0));
        CHECK(!editor.updateSelectedDecoration(boundary));
        CHECK(!editor.beginSelectedDecorationTransform());
        CHECK(!editor.previewSelectedDecorationTransform(boundary));
        CHECK(!editor.duplicateSelectedDecoration());
        CHECK(!editor.deleteSelectedDecoration());
        CHECK(editor.decorations().size() == 1);
        CHECK(*editor.selectedDecoration() == original);
        CHECK(!editor.canUndo());
        CHECK(!editor.canRedo());
        CHECK(!editor.dirty());
        boundary.position.z = 0.0f;
        CHECK(editor.decorationEditable(boundary));
        boundary.position.z = -0.001f;
        CHECK(!editor.decorationEditable(boundary));
        boundary.position.z = 1.0f;
        CHECK(!editor.decorationEditable(boundary));

        editor.setActiveLayer(1);
        CHECK(editor.selectDecoration(0));
        auto moved = original;
        moved.position.z = 1.75f;
        CHECK(editor.updateSelectedDecoration(moved));
        CHECK(*editor.selectedDecoration() == moved);
        CHECK(editor.tryUndoEdit());
        CHECK(*editor.selectedDecoration() == original);
        CHECK(!editor.canUndo());
        CHECK(editor.canRedo());
        // Rejected cross-layer changes preserve an existing redo branch.
        moved.position.z = 2.0f;
        CHECK(!editor.updateSelectedDecoration(moved));
        CHECK(editor.canRedo());
        CHECK(editor.tryRedoEdit());
        CHECK(editor.selectedDecoration()->position.z == 1.75f);

        editor.setActiveLayer(0);
        editor.setLayerLocked(false);
        CHECK(editor.decorationEditable(*editor.selectedDecoration()));
        CHECK(editor.selectDecoration(0));
        CHECK(editor.updateSelectedDecoration(moved));
        CHECK(editor.selectedDecoration()->position.z == 2.0f);
        CHECK(editor.duplicateSelectedDecoration());
        CHECK(editor.decorations().size() == 2);
        CHECK(editor.deleteSelectedDecoration());
        CHECK(editor.decorations().size() == 1);
    }
}

void testDecorationLayerContextChangesCommitActiveTransform()
{
    TEST("decorationLayerContextChangesCommitActiveTransform");
    for (int change = 0; change < 4; ++change) {
        TemporaryProject project;
        auto author = makeEditor(project);
        author.newDocument(3, 2, false);
        author.setSelectedDecorationModel("Stone");
        CHECK(author.placeDecoration({ 1, 1, 1 }));
        CHECK(author.saveDocument(project.source / "puzzles/puzzle0.scr"));
        auto editor = makeEditor(project);
        editor.setActiveLayer(1);
        editor.setLayerLocked(change == 0 || change == 3);
        CHECK(editor.selectDecoration(0));
        const auto original = *editor.selectedDecoration();
        auto moved = original;
        moved.position.x += 0.5f;
        if (change == 1 || change == 2) moved.position.z = 0.75f;
        CHECK(editor.beginSelectedDecorationTransform());
        CHECK(editor.previewSelectedDecorationTransform(moved));

        // Reapplying the same context leaves the live drag intact.
        editor.setActiveLayer(1);
        editor.setLayerLocked(editor.layerLocked());
        CHECK(editor.transformingSelectedDecoration());
        if (change == 0) editor.setActiveLayer(0);
        if (change == 1) editor.setLayerLocked(true);
        if (change == 2) editor.toggleLayerLock();
        if (change == 3) editor.setLayerLocked(false);
        CHECK(!editor.transformingSelectedDecoration());
        CHECK(*editor.selectedDecoration() == moved);
        CHECK(!editor.previewSelectedDecorationTransform(original));
        if (change != 3) {
            CHECK(!editor.decorationEditable(*editor.selectedDecoration()));
            CHECK(!editor.beginSelectedDecorationTransform());
            CHECK(!editor.deleteSelectedDecoration());
        }
        CHECK(editor.tryUndoEdit());
        CHECK(*editor.selectedDecoration() == original);
        CHECK(!editor.canUndo());
        CHECK(editor.tryRedoEdit());
        CHECK(*editor.selectedDecoration() == moved);
        CHECK(!editor.transformingSelectedDecoration());
    }
}

void testSelectorEditingPreservesPuzzleIdentity()
{
    TEST("selectorEditingPreservesPuzzleIdentity");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.setRequestedSize(4, 3);
    editor.addPuzzle();

    editor.newDocument(4, 3, false);
    const std::filesystem::path overworld = project.source / "overworld.scr";
    CHECK(editor.saveDocument(overworld));
    CHECK(editor.editingOverworld());
    editor.setSelectedTile(TileType::End);
    editor.paintCell({ 2, 1, 1 });
    CHECK(editor.documentToPuzzle().tileAt({ 2, 1, 1 }) != TileType::End);
    CHECK(editor.status().find("not allowed") != std::string::npos);
    editor.setTool(PuzzleEditor::Tool::Selectors);
    editor.setCell({ 3, 0, 1 }, TileType::Wall);
    CHECK(editor.placeSelector({ 1, 1, 1 }));
    CHECK(editor.selectors().size() == 1);
    CHECK(editor.selectors()[0].id == 1);
    CHECK(!editor.selectors()[0].target);
    editor.setActiveLayer(0);
    editor.setLayerLocked(true);
    CHECK((editor.resolveSelectorTarget({ 1, 1, 0 }) ==
        GridPosition3 { 1, 1, 0 }));
    CHECK((editor.resolveSelectorTarget({ 2, 1, 0 }) ==
        GridPosition3 { 2, 1, 0 }));
    editor.setActiveLayer(1);
    CHECK((editor.resolveSelectorTarget({ 1, 1, 0 }) ==
        GridPosition3 { 1, 1, 1 }));
    CHECK((editor.resolveSelectorTarget({ 2, 1, 0 }) ==
        GridPosition3 { 2, 1, 1 }));
    CHECK(editor.updateSelectedSelectorTarget(
        PuzzleId{0}));
    CHECK(editor.selectors()[0].target ==
        PuzzleId{0});
    editor.setTool(PuzzleEditor::Tool::Tiles);
    CHECK(editor.beginMove({ 1, 1, 1 }));
    CHECK(editor.tool() == PuzzleEditor::Tool::Tiles);
    CHECK(editor.pendingMove().has_value());
    if (editor.pendingMove()) {
        CHECK(editor.pendingMove()->kind ==
            PuzzleEditor::MoveObject::Kind::PuzzleSelector);
        CHECK(editor.pendingMove()->selectorId == 1U);
    }
    CHECK(!editor.moveObject({ 3, 0, 1 }));
    CHECK((editor.selectors()[0].cell == GridPosition3 { 1, 1, 1 }));
    CHECK(editor.beginMove({ 1, 1, 1 }));
    CHECK(editor.moveObject({ 2, 1, 1 }));
    CHECK(editor.tool() == PuzzleEditor::Tool::Tiles);
    CHECK(editor.selectors()[0].id == 1);
    CHECK((editor.selectors()[0].cell == GridPosition3 { 2, 1, 1 }));
    CHECK(editor.selectors()[0].target ==
        PuzzleId{0});
    editor.setTool(PuzzleEditor::Tool::Selectors);
    CHECK(editor.beginMove({ 3, 0, 1 }));
    CHECK(editor.pendingMove().has_value());
    if (editor.pendingMove()) {
        CHECK(editor.pendingMove()->kind ==
            PuzzleEditor::MoveObject::Kind::Tile);
    }
    CHECK(!editor.moveObject({ 2, 1, 1 }));
    CHECK(editor.beginMove({ 3, 0, 1 }));
    CHECK(editor.moveObject({ 3, 1, 1 }));
    CHECK(editor.tool() == PuzzleEditor::Tool::Selectors);
    CHECK((editor.selectors()[0].cell == GridPosition3 { 2, 1, 1 }));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][0][3] ==
        tileTypeToChar(TileType::Wall));
    CHECK(editor.tryUndoEdit());
    CHECK((editor.selectors()[0].cell == GridPosition3 { 1, 1, 1 }));
    std::vector<PuzzleEditor::PuzzleFile> labels { { .id = {0} } };
    CHECK(PuzzleEditor::selectorTargetLabel(editor.selectors()[0], labels) == "Puzzle 0");
    labels.front().name = "First Push";
    CHECK(PuzzleEditor::selectorTargetLabel(editor.selectors()[0], labels) == "First Push");
    CHECK(editor.saveDocument(overworld));
    CHECK(std::filesystem::exists(project.runtime / "overworld.scr"));

    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(overworld));
    CHECK(loaded.selectors().size() == 1);
    CHECK(loaded.documentToPuzzle().selectorAt({ 1, 1, 1 }) != nullptr);
    CHECK(loaded.selectSelector(0));
    CHECK(loaded.updateSelectedSelectorTarget(std::nullopt));
    CHECK(!loaded.selectors()[0].target);
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.selectors()[0].target ==
        PuzzleId{0});
    loaded.setCell({ 0, 1, 1 }, TileType::Wall);
    CHECK(loaded.dirty());

    loaded.addPuzzle();
    CHECK(Puzzle::loadFromFile(overworld).selectors()[0].target == PuzzleId{0});
    CHECK(loaded.openDocument(overworld));
    CHECK(loaded.selectors()[0].target == PuzzleId{0});
    CHECK(loaded.documentLayers()[1][1][0] == tileTypeToChar(TileType::Wall));
    loaded.deletePuzzle(loaded.collectPuzzles()[0]);
    CHECK(!Puzzle::loadFromFile(overworld).selectors()[0].target);
    CHECK(!loaded.selectors()[0].target);

    CHECK(loaded.loadDocument(overworld));
    CHECK(loaded.selectSelector(0));
    CHECK(loaded.deleteSelectedSelector());
    CHECK(loaded.selectors().empty());
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.selectors().size() == 1);
}

void testMoveTileIsAtomicAndUndoable()
{
    TEST("moveTileIsAtomicAndUndoable");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(4, 3, false);
    editor.setCell({ 1, 1, 1 }, TileType::Wall);

    CHECK(editor.beginMove({ 1, 1, 1 }));
    CHECK(editor.pendingMove().has_value());
    if (editor.pendingMove()) {
        CHECK((editor.pendingMove()->source == GridPosition3 { 1, 1, 1 }));
        CHECK(editor.pendingMove()->kind ==
            PuzzleEditor::MoveObject::Kind::Tile);
        CHECK(editor.pendingMove()->tile == TileType::Wall);
    }
    CHECK(editor.moveObject({ 2, 1, 1 }));
    CHECK(!editor.pendingMove());
    CHECK(editor.documentLayers()[1][1][1] ==
        tileTypeToChar(TileType::Air));
    CHECK(editor.documentLayers()[1][1][2] ==
        tileTypeToChar(TileType::Wall));

    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][1] ==
        tileTypeToChar(TileType::Wall));
    CHECK(editor.documentLayers()[1][1][2] ==
        tileTypeToChar(TileType::Air));

    CHECK(editor.beginMove({ 1, 1, 1 }));
    CHECK(!editor.moveObject({ 0, 0, 0 }));
    CHECK(editor.documentLayers()[1][1][1] ==
        tileTypeToChar(TileType::Wall));
}

void testMovingTilesPastOriginPreservesAuthoredMetadata()
{
    struct TileCase {
        const char* name;
        TileType tile;
    };
    const std::array cases {
        TileCase { "gate", TileType::Gate },
        TileCase { "lectern", TileType::LecternEast },
        TileCase { "lockPlate", TileType::LockPlate },
        TileCase { "rotator", TileType::RotatorCounterClockwise },
        TileCase { "elevator", TileType::Elevator },
        TileCase { "pressurePlate", TileType::PressurePlate },
        TileCase { "button", TileType::ButtonEast },
        TileCase { "lever", TileType::LeverWest },
        TileCase { "portal", TileType::PortalNorth },
        TileCase { "linkedRock", TileType::Rock },
        TileCase { "rotatedWall", TileType::WallStone02 },
        TileCase { "paintedCliff", TileType::CliffWall02 },
        TileCase { "paintedGround", TileType::GroundRock04 },
    };
    const std::array destinations {
        GridPosition { -2, 1 }, GridPosition { 3, -2 }, GridPosition { -2, -1 },
    };
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    const Vec3 red { 1.0f, 0.2f, 0.3f };

    for (const auto& tileCase : cases) {
        for (const auto requested : destinations) {
            const std::string testName = std::string("movingTilesPastOrigin/") +
                tileCase.name + "/" + std::to_string(requested.x) + "," +
                std::to_string(requested.y);
            TEST(testName.c_str());
            TemporaryProject project;
            auto editor = makeEditor(project);
            editor.newDocument(7, 4, false);
            editor.setActiveLinkColor(blue);
            const GridPosition3 source { 3, 1,
                tileTypeIsGround(tileCase.tile) ? 0 : 1 };
            const GridPosition3 plate { 1, 2, 1 };
            const GridPosition3 cart { 5, 2, 1 };
            const GridPosition3 paintedGround { 2, 2, 0 };
            const GridPosition3 rotatedWall { 4, 3, 1 };
            CHECK(editor.setCell(plate, TileType::PressurePlate));
            CHECK(editor.setCell(cart, TileType::RailStopEastWest));
            CHECK(editor.setCell(cart, TileType::Minecart));
            CHECK(editor.setMinecartInitialDirection(0, 3));
            editor.setSelectedTile(TileType::WallStone02);
            editor.rotateSelectedTile();
            CHECK(editor.paintCell(rotatedWall));
            CHECK(editor.addGroundSplat(
                { "Default", "Grass", "Stone", "DefaultMask", { 0, 0, 1 } }));
            CHECK(editor.addGroundSplat(
                { "Meadow", "Grass", "Stone", "Mask", { 0, 1, 0 } }));
            CHECK(editor.addGroundSplat(
                { "Sand", "Sand", "Stone", "SandMask", { 1, 0, 0 } }));
            editor.selectGroundSplat(1);
            CHECK(editor.paintGroundSplat(paintedGround));
            CHECK(editor.setCell(source, tileCase.tile));
            if (tileCase.tile == TileType::Gate) {
                CHECK(editor.setGateStartOpen(0, true));
            } else if (tileTypeIsLectern(tileCase.tile)) {
                CHECK(editor.setLecternText(0, "Keep this text.\nAnd this line."));
            } else if (tileTypeIsLockPlate(tileCase.tile)) {
                CHECK(editor.setLockPlateStartEnabled(0, true));
            } else if (tileTypeIsElevator(tileCase.tile)) {
                CHECK(editor.setElevatorLevels(0, { 1, 0 }));
            } else if (tileTypeIsMovableObject(tileCase.tile)) {
                CHECK(editor.setLinkColor(source, blue));
            } else if (tileTypeIsPortal(tileCase.tile)) {
                CHECK(editor.setCell({ 6, 3, 1 }, TileType::PortalSouth));
            }
            if (tileTypeHasSplatTop(tileCase.tile)) {
                editor.selectGroundSplat(2);
                CHECK(editor.paintGroundSplat(source));
            }
            const bool rotated = tileCase.tile == TileType::WallStone02 ||
                tileTypeHasSplatTop(tileCase.tile);
            if (rotated) {
                editor.setSelectedTile(tileCase.tile);
                editor.rotateSelectedTile(
                    3 - static_cast<int>(editor.selectedTileQuarterTurns()));
                CHECK(editor.paintCell(source));
            }
            editor.setSelectedDecorationModel("Stone");
            CHECK(editor.placeDecoration({ 6, 0, 1 }));
            editor.cancelDecorationPlacement();
            editor.setTool(PuzzleEditor::Tool::Tiles);
            const auto before = editor.documentDefinition();
            const auto oldRotation = editor.tileRotationQuarterTurns(source);
            editor.setActiveLinkColor(red);

            const GridPosition3 destination {
                std::max(requested.x, 0), std::max(requested.y, 0), source.z,
            };
            const int dx = std::max(-requested.x, 0);
            const int dy = std::max(-requested.y, 0);
            const auto translated = [=](GridPosition3 cell) {
                return GridPosition3 { cell.x + dx, cell.y + dy, cell.z };
            };
            CHECK(editor.beginMove(source));
            CHECK(editor.moveObject({ requested.x, requested.y, source.z }));
            CHECK(!editor.pendingMove());
            CHECK(editor.documentWidth() == 7U + dx);
            CHECK(editor.documentHeight() == 4U + dy);
            CHECK(editor.documentLayers()[source.z][destination.y][destination.x] ==
                tileTypeToChar(tileCase.tile));
            const auto oldCell = translated(source);
            CHECK(editor.documentLayers()[oldCell.z][oldCell.y][oldCell.x] ==
                tileTypeToChar(TileType::Air));
            CHECK(editor.tileRotationQuarterTurns(destination) == oldRotation);
            CHECK(editor.tileRotationQuarterTurns(translated(rotatedWall)) == 1);
            CHECK(editor.linkColorAt(translated(plate)) == std::optional<Vec3>(blue));
            CHECK(editor.groundSplats() == before.groundSplats);
            const auto groundPaint = std::ranges::find(editor.groundPaint(),
                translated(paintedGround), &Puzzle::GroundPaint::cell);
            CHECK(groundPaint != editor.groundPaint().end());
            if (groundPaint != editor.groundPaint().end()) {
                CHECK(groundPaint->splat == "Meadow");
            }
            if (tileTypeHasSplatTop(tileCase.tile)) {
                const auto movedPaint = std::ranges::find(editor.groundPaint(),
                    destination, &Puzzle::GroundPaint::cell);
                CHECK(movedPaint != editor.groundPaint().end());
                if (movedPaint != editor.groundPaint().end()) {
                    CHECK(movedPaint->splat == "Sand");
                }
                CHECK(editor.groundPaint().size() == 2);
            }
            const auto after = editor.documentDefinition();
            const auto checkRecord = [&](const auto& previous, const auto& current,
                                         GridPosition3 oldPosition,
                                         GridPosition3 newPosition) {
                const auto old = std::ranges::find_if(previous,
                    [&](const auto& record) { return record.cell == oldPosition; });
                CHECK(old != previous.end());
                if (old == previous.end()) return;
                auto expected = *old;
                expected.cell = newPosition;
                if constexpr (requires { expected.pressurePlates; }) {
                    for (auto& input : expected.pressurePlates) {
                        input = input == source ? destination : translated(input);
                    }
                }
                CHECK(std::ranges::find(current, expected) != current.end());
            };
            if (tileCase.tile == TileType::Gate) {
                checkRecord(before.gates, after.gates, source, destination);
            } else if (tileTypeIsLectern(tileCase.tile)) {
                checkRecord(before.lecterns, after.lecterns, source, destination);
            } else if (tileTypeIsLockPlate(tileCase.tile)) {
                checkRecord(before.lockPlates, after.lockPlates, source, destination);
            } else if (tileTypeIsRotator(tileCase.tile)) {
                checkRecord(before.rotators, after.rotators, source, destination);
            } else if (tileTypeIsElevator(tileCase.tile)) {
                checkRecord(before.elevators, after.elevators, source, destination);
            } else if (tileTypeIsSignalSource(tileCase.tile)) {
                CHECK(editor.linkColorAt(destination) == std::optional<Vec3>(blue));
            } else if (tileTypeIsPortal(tileCase.tile)) {
                checkRecord(before.portals, after.portals, source, destination);
                CHECK(editor.documentToPuzzle().portalExit(destination) ==
                    translated({ 6, 3, 1 }));
            } else if (tileTypeIsMovableObject(tileCase.tile)) {
                checkRecord(before.objectLinks, after.objectLinks, source, destination);
            }
            checkRecord(before.minecarts, after.minecarts, cart, translated(cart));
            CHECK(editor.documentPlateAt(translated(cart)) == TileType::RailStopEastWest);
            auto decoration = before.decorations[0];
            decoration.position.x += static_cast<float>(dx);
            decoration.position.y += static_cast<float>(dy);
            CHECK(editor.decorations() == std::vector<Puzzle::Decoration> { decoration });
            CHECK(editor.documentToPuzzle().width() == editor.documentWidth());
            CHECK(editor.documentToPuzzle().height() == editor.documentHeight());
            CHECK(std::ranges::all_of(editor.groundPaint(), [](const auto& paint) {
                return paint.cell.x >= 0 && paint.cell.y >= 0;
            }));
            CHECK(editor.tryUndoEdit());
            CHECK(editor.documentDefinition() == before);
            CHECK(editor.tryRedoEdit());
            CHECK(editor.documentDefinition() == after);

            const auto serialized = Puzzle::serializeDefinition(after);
            const auto path = project.source / "puzzles/puzzle0.scr";
            CHECK(editor.saveDocument(path));
            CHECK(!editor.dirty());
            CHECK(Puzzle::serializeDefinition(Puzzle::loadDefinitionFromFile(path)) == serialized);
            CHECK(Puzzle::serializeDefinition(Puzzle::loadDefinitionFromFile(
                project.runtime / "puzzles/puzzle0.scr")) == serialized);
            auto loaded = makeEditor(project);
            CHECK(loaded.loadDocument(path, false));
            CHECK(Puzzle::serializeDefinition(loaded.documentDefinition()) == serialized);
            CHECK(loaded.documentToPuzzle().width() == editor.documentWidth());
        }
    }
}

void testComposedOverworldDocumentsArePathAwareAndTransactional()
{
    TEST("composedOverworldDocumentsArePathAwareAndTransactional");
    TemporaryProject project;
    const auto write = [](const std::filesystem::path& path,
                           std::string_view text) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::trunc);
        file << text;
    };
    write(project.source / "puzzles/puzzle0.scr",
        "@layer 0\n...\n...\n...\n"
        "@layer 1\n   \n C \n E \n");
    write(project.source / "overworld/screen1.scr",
        "@selector {\"cell\":[0,0,1],\"id\":1,"
        "\"target\":{\"puzzle\":0}}\n\n"
        "@layer 0\n...\n...\n...\n"
        "@layer 1\n   \n C \n   \n");
    write(project.source / "overworld/layout.json",
        "{\n"
        "  \"format\": 3,\n"
        "  \"screenSize\": [3, 3],\n"
        "  \"screens\": ["
        "{\"id\": 1, \"file\": \"screen1.scr\", \"slot\": [0, 0]}]\n"
        "}\n");

    PuzzleEditor editor = makeEditor(project);
    const std::filesystem::path screen =
        project.source / "overworld/screen1.scr";
    CHECK(editor.loadDocument(screen));
    CHECK(editor.editingOverworld());
    CHECK(editor.overworldScreenId() == 1U);
    CHECK(editor.sourceCampaignRoot() == project.source);
    CHECK(editor.runtimeCampaignRoot() == project.runtime);

    editor.setCell({ 2, 1, 1 }, TileType::Player);
    CHECK(editor.documentLayers()[1][1][1] == tileTypeToChar(TileType::Air));
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Player));
    editor.resizeDocument(4, 4);
    CHECK(editor.documentWidth() == 3);
    CHECK(editor.documentHeight() == 3);

    const TreeSnapshot before = snapshotTree(project.source);
    editor.setCell({ 1, 1, 1 }, TileType::Wall);
    CHECK(editor.documentLayers()[1][1][1] == tileTypeToChar(TileType::Wall));
    CHECK(snapshotTree(project.source) == before);
    editor.setCell({ 2, 2, 1 }, TileType::Wall);
    CHECK(editor.saveDocument(screen));
    CHECK(std::filesystem::exists(
        project.runtime / "overworld/layout.json"));
    CHECK(std::filesystem::exists(
        project.runtime / "overworld/screen1.scr"));

    const std::optional<Puzzle> overworldDraft = editor.beginDraftPlayback();
    CHECK(overworldDraft.has_value());
    CHECK(editor.draftOverworldMap() != nullptr);
    CHECK(editor.playingDraft());
    CHECK(overworldDraft &&
        overworldDraft->playerStart() == GridPosition3({ 2, 1, 1 }));
    editor.setPlayingDraft(false);
    CHECK(editor.draftOverworldMap() == nullptr);

    OverworldMapEditor topologyDraft;
    topologyDraft.initialize(project.source, std::nullopt);
    CHECK(topologyDraft.addAdjacentScreen(1, { 1, 0 }));
    CHECK(!std::filesystem::exists(
        project.source / "overworld/screen2.scr"));
    editor.setCell({ 0, 2, 1 }, TileType::Wall);
    CHECK(editor.dirty());
    const std::optional<Puzzle> unsavedTopologyDraft =
        editor.beginDraftPlayback(&topologyDraft);
    CHECK(unsavedTopologyDraft.has_value());
    CHECK(editor.draftOverworldMap() != nullptr);
    if (editor.draftOverworldMap()) {
        CHECK(editor.draftOverworldMap()->screens().size() == 2);
        const OverworldScreenRuntime* activeDraft =
            editor.draftOverworldMap()->screen(1);
        CHECK(activeDraft != nullptr);
        CHECK(activeDraft && activeDraft->definition.layers[1][2][0] ==
            tileTypeToChar(TileType::Wall));
    }
    editor.setPlayingDraft(false);

    editor.addPuzzle();
    CHECK(Puzzle::loadDefinitionFromFile(screen).selectors[0].target == PuzzleId{0});

    write(project.source / "overworld/scratch.scr",
        "@layer 0\n...\n...\n...\n"
        "@layer 1\n   \n C \n   \n");
    CHECK(editor.loadDocument(project.source / "overworld/scratch.scr"));
    CHECK(!editor.editingOverworld());
}

void testOverworldScreensCanSharePuzzleTargets()
{
    TEST("overworldScreensCanSharePuzzleTargets");
    TemporaryProject project;
    const auto write = [](const std::filesystem::path& path,
                           std::string_view text) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::trunc);
        file << text;
    };
    write(project.source / "puzzles/puzzle0.scr",
        "@layer 0\n...\n...\n...\n"
        "@layer 1\n   \n C \n E \n");
    write(project.source / "overworld/screen1.scr",
        "@layer 0\n...\n...\n...\n"
        "@layer 1\n  #\n C \n  #\n");
    write(project.source / "overworld/screen2.scr",
        "@selector {\"cell\":[1,1,1],\"id\":1,"
        "\"target\":{\"puzzle\":0}}\n\n"
        "@layer 0\n...\n...\n...\n"
        "@layer 1\n#  \n   \n#  \n");
    write(project.source / "overworld/layout.json",
        "{\n"
        "  \"format\": 3,\n"
        "  \"screenSize\": [3, 3],\n"
        "  \"screens\": [\n"
        "    {\"id\": 1, \"file\": \"screen1.scr\", \"slot\": [0, 0]},\n"
        "    {\"id\": 2, \"file\": \"screen2.scr\", \"slot\": [1, 0]}\n"
        "  ]\n"
        "}\n");

    PuzzleEditor editor = makeEditor(project);
    const std::filesystem::path screen1 =
        project.source / "overworld/screen1.scr";
    const std::filesystem::path screen2 =
        project.source / "overworld/screen2.scr";
    CHECK(editor.loadDocument(screen1));
    CHECK(editor.documentLayers()[1][1][1] ==
        tileTypeToChar(TileType::Player));
    CHECK(editor.placeSelector({ 0, 0, 1 }));
    CHECK(editor.updateSelectedSelectorTarget(PuzzleId{0}));
    CHECK(editor.selectors()[0].target == PuzzleId{0});

    CHECK(editor.openDocument(screen2));
    CHECK(editor.overworldScreenId() == 2U);
    CHECK(editor.hasInProgressDraft(screen1));
    CHECK(editor.openDocument(screen1));
    CHECK(editor.overworldScreenId() == 1U);
    CHECK(editor.selectors().size() == 1);
}

void testOverworldPlayerTileMovesAcrossComponents()
{
    TEST("overworldPlayerTileMovesAcrossComponents");
    TemporaryProject project;
    const auto write = [](const std::filesystem::path& path,
                           std::string_view text) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::trunc);
        file << text;
    };
    write(project.source / "puzzles/puzzle0.scr",
        "@layer 0\n...\n...\n...\n"
        "@layer 1\n   \n C \n E \n");
    write(project.source / "overworld/screen1.scr",
        "@layer 0\n...\n...\n...\n"
        "@layer 1\n   \n C \n   \n");
    write(project.source / "overworld/screen2.scr",
        "@layer 0\n...\n...\n...\n"
        "@layer 1\n   \n   \n   \n");
    write(project.source / "overworld/layout.json",
        "{\n"
        "  \"format\": 3,\n"
        "  \"screenSize\": [3, 3],\n"
        "  \"screens\": [\n"
        "    {\"id\": 1, \"file\": \"screen1.scr\", \"slot\": [0, 0]},\n"
        "    {\"id\": 2, \"file\": \"screen2.scr\", \"slot\": [1, 0]}\n"
        "  ]\n"
        "}\n");

    PuzzleEditor editor = makeEditor(project);
    const std::filesystem::path screen2 =
        project.source / "overworld/screen2.scr";
    CHECK(editor.loadDocument(screen2));
    editor.setCell({ 0, 1, 1 }, TileType::Player);
    CHECK(editor.saveDocument(screen2));
    // Both screens were written, with the same line ends on every system.
    for (const char* name : { "screen1.scr", "screen2.scr" }) {
        std::ifstream file(project.source / "overworld" / name, std::ios::binary);
        const std::string text { std::istreambuf_iterator<char>(file), {} };
        CHECK(!text.empty() && text.find('\r') == std::string::npos);
    }

    const Puzzle::Definition first = Puzzle::loadDefinitionFromFile(
        project.source / "overworld/screen1.scr");
    const Puzzle::Definition second = Puzzle::loadDefinitionFromFile(screen2);
    CHECK(first.layers[1][1][1] == tileTypeToChar(TileType::Air));
    CHECK(second.layers[1][1][0] == tileTypeToChar(TileType::Player));
    const OverworldMap map = OverworldMap::load(
        project.source / "overworld");
    CHECK(map.startScreen() == 2U);
    CHECK(map.board().playerStart() == GridPosition3({ 3, 1, 1 }));
}

void testPortalColorGroups()
{
    TEST("portalColorGroupsSurviveEditingAndSave");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(6, 3, false);
    const Vec3 blue { 0.2f, 0.4f, 1.0f };
    const Vec3 green { 0.2f, 1.0f, 0.3f };
    const GridPosition3 first { 1, 0, 1 };
    const GridPosition3 second { 4, 1, 1 };
    const GridPosition3 moved { 4, 2, 1 };
    editor.setActiveLinkColor(blue);
    CHECK(editor.setCell(first, TileType::PortalNorth));
    CHECK(editor.setCell(second, TileType::PortalSouth));
    CHECK(editor.setCell(first, TileType::PortalEast));
    CHECK(editor.portals().size() == 2);
    CHECK(editor.documentToPuzzle().portalAt(first)->color == blue);
    CHECK(
        editor.documentToPuzzle().portalCrossing(first, { 1, 0 })->direction ==
        GridPosition({ 0, -1 }));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().plateAt(first) == TileType::PortalNorth);
    CHECK(editor.documentToPuzzle().portalAt(first)->color == blue);
    CHECK(editor.portals().size() == 2);
    CHECK(editor.documentToPuzzle().portalExit(first) == second);
    CHECK(editor.linkGroups()[0].portals.size() == 2);
    CHECK(editor.beginMove(second));
    CHECK(editor.moveObject(moved));
    CHECK(editor.documentToPuzzle().portalExit(first) == moved);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().portalExit(first) == second);
    CHECK(editor.setLinkColor(first, green));
    CHECK(!editor.documentToPuzzle().portalExit(first));
    CHECK(editor.recolorLinkGroup(green, blue));
    CHECK(editor.documentToPuzzle().portalExit(first) == second);
    CHECK(editor.setCell(first, TileType::Rock));
    CHECK(editor.setLinkColor(first, green));
    const auto stacked = editor.documentToPuzzle();
    CHECK(stacked.portalAt(first)->color == blue);
    CHECK(stacked.movableLinkColor(0) == green);
    const auto path = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    CHECK(readFile(path).find("@portal ") != std::string::npos);
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.portals() == editor.portals());
    CHECK(loaded.documentToPuzzle().portalExit(first) == second);
    loaded.setActiveLayer(1);
    loaded.addLayerBelow();
    CHECK(
        loaded.documentToPuzzle().portalExit({ 1, 0, 2 }) ==
        GridPosition3({ 4, 1, 2 }));
    CHECK(loaded.tryUndoEdit());
    loaded.resizeDocument(3, 3);
    CHECK(loaded.portals().size() == 1);
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.portals().size() == 2);
    CHECK(loaded.setCell(second, TileType::Air));
    CHECK(loaded.portals().size() == 1);
    CHECK(!loaded.documentToPuzzle().portalExit(first));
}


void testPistonsKeepWiresThroughRegionMoveRecolorAndLayerEdits()
{
    TEST("pistonsKeepWiresThroughRegionMoveRecolorAndLayerEdits");
    TemporaryProject project;
    auto editor = makeEditor(project);
    Puzzle::Definition definition {
        .layers = { { "........", "........", "........" },
            { "Q       ", " P      ", "        " } },
    };
    constexpr GridPosition3 source { 1, 1, 1 }, base { 2, 1, 1 };
    definition.layers[1][1][2] = tileTypeToChar(TileType::PistonEast);
    definition.pistons.push_back({ .cell = base, .pressurePlates = { source } });
    editor.loadDraft(definition);
    const auto originalColor = editor.pistons()[0].color;
    CHECK(editor.linkGroups()[0].hasDevice());
    CHECK(editor.linkGroups()[0].pistons == (std::vector<GridPosition3> { base }));

    const auto clipboard = editor.copyRegion(source, base);
    CHECK(clipboard.has_value());
    if (!clipboard) return;
    CHECK(editor.pasteRegion({ 4, 2, 1 }, *clipboard));
    CHECK(editor.pistons().size() == 2);
    auto puzzle = editor.documentToPuzzle();
    const auto* copied = puzzle.pistonAt({ 5, 2, 1 });
    CHECK(copied != nullptr);
    if (copied) CHECK(copied->pressurePlates == (std::vector<GridPosition3> { { 4, 2, 1 } }));
    CHECK(puzzle.pistonAt(base)->pressurePlates == (std::vector<GridPosition3> { source }));

    CHECK(editor.beginMove(base));
    CHECK(editor.moveObject({ -1, 1, 1 }));
    puzzle = editor.documentToPuzzle();
    const auto* moved = puzzle.pistonAt({ 0, 1, 1 });
    CHECK(moved != nullptr);
    if (moved) CHECK(moved->pressurePlates == (std::vector<GridPosition3> { { 2, 1, 1 } }));
    CHECK(puzzle.pistonAt({ 6, 2, 1 }) != nullptr);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().pistonAt(base) != nullptr);

    const Vec3 green { 0.2f, 0.8f, 0.3f };
    CHECK(editor.recolorLinkGroup(originalColor, green));
    puzzle = editor.documentToPuzzle();
    CHECK(puzzle.pistonAt(base)->color == green);
    CHECK(puzzle.pressurePlateLinkColor(source) == green);
    CHECK(puzzle.pistonAt(base)->pressurePlates == (std::vector<GridPosition3> { source }));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().pistonAt(base)->color == originalColor);

    editor.resizeDocument(4, 3);
    CHECK(editor.pistons().size() == 1);
    CHECK(editor.documentToPuzzle().pistonAt(base)->pressurePlates == (std::vector<GridPosition3> { source }));
    editor.setActiveLayer(1);
    editor.addLayerBelow();
    puzzle = editor.documentToPuzzle();
    const auto* raised = puzzle.pistonAt({ 2, 1, 2 });
    CHECK(raised != nullptr);
    if (raised) CHECK(raised->pressurePlates == (std::vector<GridPosition3> { { 1, 1, 2 } }));
    editor.setActiveLayer(2);
    editor.deleteActiveLayer();
    CHECK(editor.pistons().empty());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.pistons().size() == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().pistonAt(base) != nullptr);
    CHECK(editor.fillRegion(source, source, true));
    CHECK(editor.documentToPuzzle().pistonAt(base)->pressurePlates.empty());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().pistonAt(base)->pressurePlates == (std::vector<GridPosition3> { source }));

    const auto path = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    auto loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.documentDefinition().pistons == editor.documentDefinition().pistons);
    CHECK(loaded.documentToPuzzle().authoredTileAt({ 2, 1, 1 }) == TileType::PistonEast);
}

void testPistonOverworldCompositionTranslatesSignalSources()
{
    TEST("pistonOverworldCompositionTranslatesSignalSources");
    TemporaryProject project;
    const auto root = project.source / "overworld";
    std::filesystem::create_directories(root);
    const OverworldLayout layout {
        .format = 3, .screenWidth = 3, .screenHeight = 2,
        .screens = { { .id = 1, .file = "screen1.scr", .slot = { 0, 0 } },
            { .id = 2, .file = "screen2.scr", .slot = { 1, 0 } } },
    };
    writeOverworldLayout(root / "layout.json", layout);
    Puzzle::Definition west { .layers = { { "...", "..." }, { " C ", "P  " } } };
    Puzzle::Definition east { .layers = { { "...", "..." }, { "   ", "b  " } } };
    west.layers[1][1][2] = tileTypeToChar(TileType::PistonEast);
    east.layers[1][1][2] = tileTypeToChar(TileType::PistonWest);
    west.pistons.push_back({ .cell = { 2, 1, 1 }, .pressurePlates = { { 0, 1, 1 } } });
    east.pistons.push_back({ .cell = { 2, 1, 1 }, .pressurePlates = { { 0, 1, 1 } } });
    for (const auto& [id, definition] : std::array { std::pair { 1, west }, std::pair { 2, east } }) {
        std::ofstream file(root / ("screen" + std::to_string(id) + ".scr"));
        for (const auto& line : Puzzle::serializeDefinition(definition)) file << line << '\n';
    }
    const auto map = OverworldMap::load(root);
    const auto& board = map.board();
    CHECK(board.pistons().size() == 2);
    CHECK(board.pistonAt({ 2, 1, 1 })->pressurePlates == (std::vector<GridPosition3> { { 0, 1, 1 } }));
    CHECK(board.pistonAt({ 5, 1, 1 })->pressurePlates == (std::vector<GridPosition3> { { 3, 1, 1 } }));
    CHECK(board.authoredTileAt({ 5, 1, 1 }) == TileType::PistonWest);
}

void testLockPlateEditor()
{
    TEST("lockPlateEditor");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(6, 3, false);
    const GridPosition3 lock { 2, 1, 1 }, pressure { 1, 1, 1 };
    CHECK(editor.setCell(lock, TileType::LockPlate));
    CHECK(editor.setCell(pressure, TileType::PressurePlate));
    CHECK(editor.setCell(lock, TileType::Rock));
    CHECK(editor.documentPlateAt(lock) == TileType::LockPlate);
    CHECK(editor.setLockPlateStartEnabled(0, true));
    CHECK(editor.tryUndoEdit());
    CHECK(!editor.lockPlates()[0].startEnabled);
    CHECK(editor.tryRedoEdit());
    const auto definition = editor.documentDefinition();
    CHECK(definition.lockPlates[0].startEnabled);
    CHECK(definition.lockPlates[0].pressurePlates == std::vector<GridPosition3> { pressure });
    CHECK(editor.linkGroups()[0].lockPlates == std::vector<GridPosition3> { lock });
    CHECK(Puzzle::parseDefinition(Puzzle::serializeDefinition(definition), "editor lock").lockPlates == definition.lockPlates);
    CHECK(editor.setCell(lock, TileType::Wall));
    CHECK(editor.lockPlates().empty());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.lockPlates()[0].startEnabled);
}

void testGroundMaskMigrationPreservesActiveAndParkedDrafts()
{
    TEST("groundMaskMigrationPreservesActiveAndParkedDrafts");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    const auto first = project.source / "puzzles/puzzle0.scr";
    const auto second = project.source / "puzzles/puzzle1.scr";
    const Puzzle::GroundSplat original { "Meadow", "Grass", "Stone", "SharedMask" };
    auto migrated = original;
    migrated.mask = "OwnedMask";
    editor.newDocument(4, 3, false);
    CHECK(editor.addGroundSplat(original));
    CHECK(editor.saveDocument(first));
    CHECK(editor.saveDocument(second));
    CHECK(editor.openDocument(first));
    CHECK(!editor.dirty());
    CHECK(editor.remapGroundSplatMask(first, original, migrated));
    CHECK(!editor.dirty());
    CHECK(editor.groundSplats()[0].mask == migrated.mask);
    CHECK(editor.definitionForDocument(first)->groundSplats[0].mask == migrated.mask);
    CHECK(!editor.definitionForDocument({}));
    CHECK(!editor.definitionForDocument(project.source / "missing.scr"));
    CHECK(editor.definitionForDocument(second)->groundSplats[0].mask == original.mask);

    CHECK(editor.beginStroke());
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::Wall));
    auto latest = migrated;
    latest.mask = "LatestMask";
    CHECK(editor.remapGroundSplatMask(first, migrated, latest));
    CHECK(editor.dirty());
    CHECK(editor.endStroke());
    CHECK(editor.tryUndoEdit());
    CHECK(!editor.dirty());
    CHECK(editor.groundSplats()[0].mask == latest.mask);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Wall));
    CHECK(editor.openDocument(second));
    CHECK(editor.hasInProgressDraft(first));
    CHECK(!editor.dirty());

    auto parked = latest;
    parked.mask = "ParkedMask";
    CHECK(editor.remapGroundSplatMask(first, latest, parked));
    CHECK(!editor.dirty());
    const auto parkedDefinition = editor.definitionForDocument(first);
    CHECK(parkedDefinition.has_value());
    CHECK(parkedDefinition->layers[1][1][2] == tileTypeToChar(TileType::Wall));
    CHECK(parkedDefinition->groundSplats[0].mask == parked.mask);
    CHECK(Puzzle::loadDefinitionFromFile(first).groundSplats[0].mask == original.mask);
    CHECK(editor.openDocument(first));
    CHECK(editor.dirty());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.groundSplats()[0].mask == parked.mask);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.groundSplats()[0].mask == parked.mask);
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Wall));

    // Matching the old identity must not overwrite an independently chosen mask.
    auto independent = parked;
    independent.mask = "AuthorMask";
    CHECK(editor.updateGroundSplat(0, independent));
    auto next = parked;
    next.mask = "NextMask";
    CHECK(editor.remapGroundSplatMask(first, parked, next));
    CHECK(editor.groundSplats()[0].mask == independent.mask);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.groundSplats()[0].mask == next.mask);
}

void testLegacyGroundMaskMigrationPreservesDraftHistory()
{
    TEST("legacyGroundMaskMigrationPreservesDraftHistory");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    const auto path = project.source / "puzzles/puzzle0.scr";
    editor.newDocument(4, 3, false);
    CHECK(editor.saveDocument(path));
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::Wall));
    const Puzzle::GroundSplat migrated { "Ground", "Grass", "Stone", "OwnedMask" };
    CHECK(editor.remapGroundSplatMask(path, std::nullopt, migrated));
    CHECK(editor.dirty());
    CHECK(editor.groundSplats() == std::vector<Puzzle::GroundSplat> { migrated });
    CHECK(editor.tryUndoEdit());
    CHECK(!editor.dirty());
    CHECK(editor.groundSplats() == std::vector<Puzzle::GroundSplat> { migrated });
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Wall));
    auto ignored = migrated;
    ignored.mask = "AnotherMask";
    CHECK(!editor.remapGroundSplatMask(path, std::nullopt, ignored));
    CHECK(editor.groundSplats()[0].mask == migrated.mask);
}

void testGroundSplatEditing()
{
    TEST("groundSplatEditing");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(4, 3);
    CHECK(editor.addGroundSplat({ "Meadow", "Grass", "Stone", "Mask", { 0, 1, 0 } }));
    CHECK(editor.addGroundSplat({ "Sand", "Sand", "Mud", "SandMask", { 1, 0, 0 } }));
    CHECK(editor.beginStroke());
    CHECK(editor.paintGroundSplat({ 0, 0, 0 }));
    CHECK(editor.paintGroundSplat({ 1, 0, 0 }));
    CHECK(!editor.paintGroundSplat({ 1, 0, 1 }));
    CHECK(editor.endStroke());
    CHECK(editor.groundPaint().size() == 2);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.groundPaint().empty());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.groundPaint().size() == 2);
    auto sand = editor.groundSplats()[1];
    sand.name = "Desert"; sand.color = { 1, 1, 0 }; sand.base = "Beach";
    sand.texture2 = "AutumnGrass";
    sand.texture3 = "AutumnRock";
    CHECK(editor.updateGroundSplat(1, sand));
    CHECK(editor.groundPaint()[0].splat == "Desert");
    CHECK(editor.selectedGroundSplat()->name == "Desert");
    // Replacing a map's mask keeps its materials and painted tile assignments,
    // and document undo can restore the previous mask reference.
    const auto assignments = editor.groundPaint();
    const auto previousSplats = editor.groundSplats();
    sand.mask = "ReplacementMask";
    CHECK(editor.updateGroundSplat(1, sand));
    CHECK(editor.selectedGroundSplat() && *editor.selectedGroundSplat() == sand);
    CHECK(editor.groundSplats()[0] == previousSplats[0]);
    CHECK(editor.groundPaint() == assignments);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.groundSplats() == previousSplats);
    CHECK(editor.groundPaint() == assignments);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.selectedGroundSplat() && *editor.selectedGroundSplat() == sand);
    CHECK(editor.groundPaint() == assignments);
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(source));
    const auto loaded = Puzzle::loadDefinitionFromFile(source);
    CHECK(loaded.groundSplats == editor.groundSplats());
    CHECK(loaded.groundPaint == editor.groundPaint());
    const auto mirrored = Puzzle::loadDefinitionFromFile(project.runtime / "puzzles/puzzle0.scr");
    CHECK(mirrored.groundSplats == loaded.groundSplats);
    CHECK(mirrored.groundPaint == loaded.groundPaint);
    editor.selectGroundSplat(0);
    CHECK(editor.paintGroundSplat({ 0, 0, 0 }));
    CHECK(editor.groundPaint().size() == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.groundPaint().size() == 2);
    CHECK(editor.setCell({ 1, 0, 0 }, TileType::Air));
    CHECK(editor.groundPaint().size() == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.groundPaint().size() == 2);
    editor.setActiveLayer(0);
    editor.addLayerBelow();
    CHECK(editor.groundPaint()[0].cell.z == 1);
    CHECK(editor.tryUndoEdit());
    editor.resizeDocument(1, 1);
    CHECK(editor.groundPaint().size() == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.groundPaint().size() == 2);
    CHECK(editor.removeGroundSplat(1));
    CHECK(editor.groundPaint().empty());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.groundPaint().size() == 2);
    CHECK(!editor.removeGroundSplat(0));
    for (int i = 0; i < 24; ++i) {
        CHECK(editor.addGroundSplat({ "Extra " + std::to_string(i), "Grass", "Stone", "Mask",
            { static_cast<float>(i + 1) / 255.0f, 0, 1 } }));
    }
    CHECK(editor.groundSplats().size() == 26);
    CHECK(editor.documentDefinition().groundSplats.size() == 26);
}

} // namespace

void testStrokeIsOneUndoStepAndRedoReplaysIt()
{
    TEST("strokeIsOneUndoStepAndRedoReplaysIt");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(6, 3, false);
    const char wall = tileTypeToChar(TileType::Wall);
    const char air = tileTypeToChar(TileType::Air);

    editor.setSelectedTile(TileType::Wall);
    CHECK(!editor.canRedo());
    CHECK(editor.beginStroke());
    CHECK(!editor.beginStroke());
    CHECK(editor.strokeActive());
    for (int x = 1; x < 5; ++x) {
        CHECK(editor.setCell({ x, 1, 1 }, TileType::Wall));
    }
    // Repainting a cell the stroke already covers changes nothing.
    CHECK(!editor.paintCell({ 2, 1, 1 }));
    CHECK(editor.canUndo());
    CHECK(editor.endStroke());
    CHECK(!editor.strokeActive());
    CHECK(editor.status().find("4 cells") != std::string::npos);

    CHECK(editor.tryUndoEdit());
    for (int x = 1; x < 5; ++x) {
        CHECK(editor.documentLayers()[1][1][static_cast<std::size_t>(x)] ==
            air);
    }
    CHECK(editor.canRedo());
    CHECK(editor.tryRedoEdit());
    for (int x = 1; x < 5; ++x) {
        CHECK(editor.documentLayers()[1][1][static_cast<std::size_t>(x)] ==
            wall);
    }
    CHECK(!editor.tryRedoEdit());

    // An empty stroke records nothing.
    CHECK(editor.beginStroke());
    CHECK(!editor.endStroke());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][1] == air);

    // Undo during an open stroke closes it first, then undoes all of it.
    CHECK(editor.tryRedoEdit());
    CHECK(editor.beginStroke());
    CHECK(editor.eraseCell({ 1, 1, 1 }));
    CHECK(editor.eraseCell({ 2, 1, 1 }));
    CHECK(editor.tryUndoEdit());
    CHECK(!editor.strokeActive());
    CHECK(editor.documentLayers()[1][1][1] == wall);
    CHECK(editor.documentLayers()[1][1][2] == wall);

    // A new edit abandons the redo branch.
    CHECK(editor.canRedo());
    CHECK(editor.setCell({ 5, 2, 1 }, TileType::Wall));
    CHECK(!editor.canRedo());
    CHECK(!editor.tryRedoEdit());
}

void testRedoSurvivesDraftSwitchingAndFailedMoves()
{
    TEST("redoSurvivesDraftSwitchingAndFailedMoves");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    const std::filesystem::path first =
        project.source / "puzzles/puzzle0.scr";
    const std::filesystem::path second =
        project.source / "puzzles/puzzle1.scr";
    editor.newDocument(5, 4, false);
    CHECK(editor.saveDocument(first));
    editor.newDocument(5, 4, false);
    CHECK(editor.saveDocument(second));

    CHECK(editor.openDocument(first));
    CHECK(editor.setCell({ 1, 1, 0 }, TileType::Ladder));
    editor.setCell({ 2, 2, 1 }, TileType::Wall);
    editor.setCell({ 3, 2, 1 }, TileType::Wall);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.canRedo());

    CHECK(editor.openDocument(second));
    CHECK(!editor.canRedo());
    CHECK(editor.openDocument(first));
    CHECK(editor.canRedo());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][2][3] ==
        tileTypeToChar(TileType::Wall));

    // A move whose placement fails (a ladder needs ground beside it) is
    // rolled back without touching undo or redo.
    CHECK(editor.tryUndoEdit());
    CHECK(editor.beginMove({ 1, 1, 0 }));
    CHECK(!editor.moveObject({ 4, 3, 1 }));
    CHECK(editor.documentLayers()[0][1][1] ==
        tileTypeToChar(TileType::Ladder));
    CHECK(editor.canRedo());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][2][3] ==
        tileTypeToChar(TileType::Wall));
}


void testEyedropperRecentTilesAndToolCycling()
{
    TEST("eyedropperRecentTilesAndToolCycling");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(4, 3, false);

    editor.setSelectedTile(TileType::Wall);
    editor.setSelectedTile(TileType::Rock);
    editor.setSelectedTile(TileType::Wall);
    CHECK((editor.recentTiles() ==
        std::vector<TileType> { TileType::Rock, TileType::Wall }));
    CHECK(editor.selectRecentTile(1));
    CHECK(editor.selectedTile() == TileType::Wall);
    CHECK(!editor.selectRecentTile(2));

    // Eyedropper reads the top of the picked column.
    editor.setSelectedTile(TileType::CliffWall);
    CHECK(editor.paintCell({ 2, 1, 1 }));
    editor.setSelectedTile(TileType::Ice);
    const std::optional<TileType> picked = editor.pickTile({ 2, 1, 0 });
    CHECK(picked == TileType::CliffWall);
    CHECK(editor.selectedTile() == TileType::CliffWall);
    CHECK(editor.pickTile({ 1, 1, 0 }) == TileType::Ground);

    editor.setLayerLocked(true);
    editor.setActiveLayer(1);
    CHECK(!editor.pickTile({ 1, 1, 0 }).has_value());
    CHECK(editor.selectedTile() == TileType::Ground);

    for (int index = 0; index < 20; ++index) {
        editor.setSelectedTile(
            index % 2 == 0 ? TileType::Wall : TileType::Rock);
    }
    CHECK(editor.recentTiles().size() <= PuzzleEditor::recentTileCapacity);

    editor.setTool(PuzzleEditor::Tool::Tiles);
    editor.cycleTool();
    CHECK(editor.tool() == PuzzleEditor::Tool::Decorations);
    editor.cycleTool();
    CHECK(editor.tool() == PuzzleEditor::Tool::TileDecorations);
    // Selectors only exist on overworld screens.
    editor.cycleTool();
    CHECK(editor.tool() == PuzzleEditor::Tool::Tiles);

    CHECK(editor.saveDocument(project.source / "overworld.scr"));
    editor.cycleTool();
    CHECK(editor.tool() == PuzzleEditor::Tool::Decorations);
    editor.cycleTool();
    CHECK(editor.tool() == PuzzleEditor::Tool::TileDecorations);
    editor.cycleTool();
    CHECK(editor.tool() == PuzzleEditor::Tool::Selectors);
    editor.cycleTool();
    CHECK(editor.tool() == PuzzleEditor::Tool::Tiles);
}

void testPlayFromCursorMovesTheFirstHeroWithoutEditing()
{
    TEST("playFromCursorMovesTheFirstHeroWithoutEditing");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(5, 4, false);
    const Puzzle::LayerRows before = editor.documentLayers();

    const std::optional<Puzzle> puzzle =
        editor.beginDraftPlayback(nullptr, GridPosition3 { 3, 2, 0 });
    CHECK(puzzle.has_value());
    if (puzzle) {
        CHECK((puzzle->playerStart() == GridPosition3 { 3, 2, 1 }));
        CHECK(puzzle->playerStarts().size() == 1);
    }
    CHECK(editor.playingDraft());
    CHECK(editor.documentLayers() == before);
    editor.setPlayingDraft(false);

    // Pointing at the hero's own column keeps it on the same layer.
    const std::optional<Puzzle> same =
        editor.beginDraftPlayback(nullptr, GridPosition3 { 0, 0, 1 });
    CHECK(same.has_value());
    if (same) {
        CHECK((same->playerStart() == GridPosition3 { 0, 0, 1 }));
    }
    editor.setPlayingDraft(false);

    // Stacked on a wall, the hero starts on top of it.
    editor.setCell({ 4, 3, 1 }, TileType::Wall);
    const std::optional<Puzzle> onWall =
        editor.beginDraftPlayback(nullptr, GridPosition3 { 4, 3, 1 });
    CHECK(onWall.has_value());
    if (onWall) {
        CHECK((onWall->playerStart() == GridPosition3 { 4, 3, 2 }));
    }
    editor.setPlayingDraft(false);

    CHECK(!editor.beginDraftPlayback(nullptr, GridPosition3 { 9, 9, 0 }));
    CHECK(editor.status().find("board") != std::string::npos);
    CHECK(!editor.playingDraft());
    const std::optional<Puzzle> plain = editor.beginDraftPlayback();
    CHECK(plain.has_value());
    if (plain) {
        CHECK((plain->playerStart() == GridPosition3 { 0, 0, 1 }));
    }
}

void testSaveShortcutAndLayerStepping()
{
    TEST("saveShortcutAndLayerStepping");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(4, 3, false);
    CHECK(!editor.saveLoadedDocument());
    CHECK(editor.status().find("never been saved") != std::string::npos);

    const std::filesystem::path path =
        project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    CHECK(editor.beginStroke());
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
    CHECK(editor.dirty());
    // Saving closes the open stroke so it still undoes as one step.
    CHECK(editor.saveLoadedDocument());
    CHECK(!editor.strokeActive());
    CHECK(!editor.dirty());
    CHECK(readFile(path).find(tileTypeToChar(TileType::Wall)) !=
        std::string::npos);
    CHECK(editor.canUndo());

    editor.setActiveLayer(0);
    editor.stepActiveLayer(1);
    CHECK(editor.activeLayer() == 1);
    CHECK(editor.status().find("Active layer 2 of 2") != std::string::npos);
    editor.stepActiveLayer(1);
    CHECK(editor.activeLayer() == 1);
    editor.stepActiveLayer(-5);
    CHECK(editor.activeLayer() == 0);

    editor.toggleLayerLock();
    CHECK(editor.layerLocked());
    CHECK(editor.status().find("layer 1") != std::string::npos);
    editor.toggleLayerLock();
    CHECK(!editor.layerLocked());
}

void testReloadFromDiskKeepsDraftsAndIgnoresOwnSaves()
{
    TEST("reloadFromDiskKeepsDraftsAndIgnoresOwnSaves");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    const std::filesystem::path path =
        project.source / "puzzles/puzzle0.scr";
    editor.newDocument(4, 3, false);
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
    CHECK(editor.saveDocument(path));
    CHECK(editor.canUndo());
    // The editor's own save is not an outside change.
    CHECK(!editor.reloadFromDisk());
    CHECK(editor.canUndo());

    // An outside edit replaces a clean document and its stale history.
    std::string text = readFile(path);
    const std::size_t wall = text.find(tileTypeToChar(TileType::Wall));
    CHECK(wall != std::string::npos);
    text[wall] = tileTypeToChar(TileType::Air);
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
    CHECK(editor.reloadFromDisk());
    CHECK(editor.documentLayers()[1][1][1] == tileTypeToChar(TileType::Air));
    CHECK(!editor.canUndo());
    CHECK(!editor.dirty());

    // Unsaved edits are never replaced.
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::Wall));
    std::ofstream(path, std::ios::binary | std::ios::trunc) << readFile(path) << "\n";
    CHECK(!editor.reloadFromDisk());
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Wall));
}

void testReloadFromDiskAdoptsGroundMetadataOnlyEdits()
{
    for (const bool editPaint : { true, false }) {
        TEST(editPaint ? "reloadFromDiskAdoptsGroundPaintOnlyEdits"
                       : "reloadFromDiskAdoptsGroundSplatsOnlyEdits");
        TemporaryProject project;
        PuzzleEditor editor = makeEditor(project);
        const auto path = project.source / "puzzles/puzzle0.scr";
        editor.newDocument(4, 3, false);
        CHECK(editor.addGroundSplat({ "Meadow", "Grass", "Stone", "Mask", { 0, 1, 0 } }));
        CHECK(editor.addGroundSplat({ "Sand", "Sand", "Mud", "SandMask", { 1, 0, 0 } }));
        CHECK(editor.paintGroundSplat({ 0, 0, 0 }));
        CHECK(editor.saveDocument(path));
        const auto original = Puzzle::loadDefinitionFromFile(path);

        // Both undo and redo histories must survive an unchanged reload, but
        // neither may refer back to stale contents after an outside edit.
        CHECK(editor.setCell({ 3, 2, 1 }, TileType::Wall));
        CHECK(editor.tryUndoEdit());
        CHECK(!editor.dirty());
        CHECK(editor.canUndo());
        CHECK(editor.canRedo());
        CHECK(!editor.reloadFromDisk());
        CHECK(editor.canUndo());
        CHECK(editor.canRedo());

        auto onDisk = original;
        if (editPaint) {
            onDisk.groundPaint = {
                { .cell = { 1, 0, 0 }, .splat = "Sand" },
                { .cell = { 2, 0, 0 }, .splat = "Sand" },
            };
        } else {
            onDisk.groundSplats[1].mask = "OutsideMask";
            onDisk.groundSplats[1].color = { 0, 0, 1 };
        }
        {
            std::ofstream file(path, std::ios::trunc);
            for (const auto& line : Puzzle::serializeDefinition(onDisk)) {
                file << line << '\n';
            }
        }
        CHECK(editor.reloadFromDisk());
        CHECK(editor.groundSplats() == onDisk.groundSplats);
        CHECK(editor.groundPaint() == onDisk.groundPaint);
        CHECK(editor.documentDefinition() == onDisk);
        CHECK(!editor.dirty());
        CHECK(!editor.canUndo());
        CHECK(!editor.canRedo());
        CHECK(!editor.reloadFromDisk());

        // A later unrelated edit and Save must preserve the adopted metadata
        // in both the source file and the derived runtime copy.
        CHECK(editor.setCell({ 3, 2, 1 }, TileType::Wall));
        CHECK(editor.saveLoadedDocument());
        const auto expected = editor.documentDefinition();
        CHECK(Puzzle::loadDefinitionFromFile(path) == expected);
        CHECK(Puzzle::loadDefinitionFromFile(
            project.runtime / "puzzles/puzzle0.scr") == expected);
        CHECK(editor.groundSplats() == onDisk.groundSplats);
        CHECK(editor.groundPaint() == onDisk.groundPaint);
        CHECK(!editor.reloadFromDisk());
        CHECK(editor.canUndo());
        CHECK(!editor.canRedo());
    }
}

void testGroundPaintOrderingDoesNotReloadOrClearHistory()
{
    TEST("groundPaintOrderingDoesNotReloadOrClearHistory");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    const auto path = project.source / "puzzles/puzzle0.scr";
    editor.newDocument(4, 3, false);
    CHECK(editor.addGroundSplat({ "Meadow", "Grass", "Stone", "Mask", { 0, 1, 0 } }));
    CHECK(editor.addGroundSplat({ "Sand", "Sand", "Mud", "SandMask", { 1, 0, 0 } }));
    CHECK(editor.paintGroundSplat({ 2, 0, 0 }));
    CHECK(editor.paintGroundSplat({ 1, 0, 0 }));
    CHECK(editor.paintGroundSplat({ 0, 0, 0 }));
    CHECK(editor.saveDocument(path));
    const auto before = editor.documentDefinition();
    CHECK(Puzzle::loadDefinitionFromFile(path).groundPaint != before.groundPaint);
    CHECK(editor.setCell({ 3, 2, 1 }, TileType::Wall));
    CHECK(editor.tryUndoEdit());
    CHECK(!editor.dirty());
    CHECK(editor.canUndo());
    CHECK(editor.canRedo());
    CHECK(!editor.reloadFromDisk());
    CHECK(editor.documentDefinition() == before);
    CHECK(editor.canUndo());
    CHECK(editor.canRedo());

    // Reordering only assignment records is also a semantic no-op, even when
    // an external tool writes a different order from both editor and serializer.
    auto rows = Puzzle::serializeDefinition(before);
    const auto first = std::find_if(rows.begin(), rows.end(), [](const auto& row) {
        return row.starts_with("@groundpaint ");
    });
    CHECK(first != rows.end());
    if (first == rows.end()) return;
    const auto second = std::find_if(first + 1, rows.end(), [](const auto& row) {
        return row.starts_with("@groundpaint ");
    });
    CHECK(second != rows.end());
    if (second == rows.end()) return;
    std::swap(*first, *second);
    {
        std::ofstream file(path, std::ios::trunc);
        for (const auto& line : rows) {
            file << line << '\n';
        }
    }
    CHECK(!editor.reloadFromDisk());
    CHECK(editor.documentDefinition() == before);
    CHECK(!editor.dirty());
    CHECK(editor.canUndo());
    CHECK(editor.canRedo());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][2][3] == tileTypeToChar(TileType::Wall));
    CHECK(editor.groundPaint() == before.groundPaint);
}

void testMinecartGateStacksOnRailsAndSurvivesEditing()
{
    TEST("minecartGateStacksOnRailsAndSurvivesEditing");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(6, 3, false);
    const GridPosition3 gate { 2, 1, 1 };
    const GridPosition3 destination { 4, 1, 1 };
    CHECK(editor.setCell(gate, TileType::RailStraightEastWest));
    CHECK(editor.setCell(gate, TileType::MinecartGate));
    CHECK(editor.documentPlateAt(gate) == TileType::RailStraightEastWest);
    CHECK(editor.documentToPuzzle().tileAt({ 2, 1, 1 }) == TileType::MinecartGate);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][2] == '-');
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][1][2] == 'g');
    CHECK(editor.setCell(gate, TileType::RailCornerNorthEast));
    CHECK(editor.documentLayers()[1][1][2] == 'g');
    CHECK(editor.documentPlateAt(gate) == TileType::RailCornerNorthEast);
    CHECK(editor.setCell(destination, TileType::RailStraightNorthSouth));
    CHECK(editor.beginMove(gate));
    CHECK(editor.moveObject(destination));
    CHECK(editor.documentLayers()[1][1][2] == '5');
    CHECK(editor.documentPlateAt(destination) == TileType::RailStraightNorthSouth);
    CHECK(editor.documentLayers()[1][1][4] == 'g');
    const auto path = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(path));
    PuzzleEditor loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.documentPlateAt(destination) == TileType::RailStraightNorthSouth);
    CHECK(loaded.documentLayers()[1][1][4] == 'g');
    CHECK(loaded.setCell(destination, TileType::Air));
    CHECK(loaded.documentLayers()[1][1][4] == '|');
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.documentLayers()[1][1][4] == 'g');
    // Painting the gate first also allows the rail to slide underneath.
    const GridPosition3 standalone { 3, 2, 1 };
    CHECK(loaded.setCell(standalone, TileType::MinecartGate));
    CHECK(loaded.setCell(standalone, TileType::RailStopEastWest));
    CHECK(loaded.documentPlateAt(standalone) == TileType::RailStopEastWest);
    CHECK(loaded.documentLayers()[1][2][3] == 'g');
}

void testGroupedPalettePreservesDirectionalBrushes()
{
    TEST("groupedPalettePreservesDirectionalBrushes");
    std::array<int, tileTypeCount> membership {};
    PuzzleEditor editor;
    editor.newDocument(5, 3, false);
    editor.setWaterLayer(1);
    for (const auto& group : editorTilePalette::groups) {
        CHECK(group.count >= 2 && group.count <= group.tiles.size());
        for (TileType variant : group.variants()) {
            ++membership[static_cast<std::size_t>(variant)];
            CHECK(editorTilePalette::groupFor(variant) == &group);
            // Picker captions strip only the family name, retaining the
            // distinct direction, including rail axes and rotator turns.
            // The mirrors are stored under names older than their two kinds
            // ("Mirror ..." is the magic one), so theirs is the shown name.
            const std::string_view caption = tileTypeIsMirror(variant)
                ? tileTypeDisplayName(variant) : tileTypeName(variant);
            // A lamp that points up or down names its color first, as the others do.
            CHECK(beamEmitterVertical(variant) != 0 ? caption.ends_with(group.name)
                                                       : caption.starts_with(group.name));
            CHECK(variant == TileType::Ground || variant == TileType::Wall ||
                variant == TileType::CliffWall || variant == TileType::HedgeWall ||
                variant == TileType::SandstoneWall || variant == TileType::BasaltWall ||
                variant == TileType::MossyRuinWall || variant == TileType::LogPalisadeWall ||
                variant == TileType::AdobeWall || variant == TileType::StackedSlateWall ||
                variant == TileType::IceBlockWall || variant == TileType::PackedSnowWall ||
                caption.size() > group.name.size() + 1);
            editor.setSelectedTile(variant);
            CHECK(editor.selectedTile() == variant);
            CHECK(editor.recentTiles().front() == variant);
            CHECK(editor.paintCell({ 2, 1, 1 }));
            if (tileTypeIsFence(variant)) {
                CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Air));
                CHECK(editor.pickTile({ 2, 1, 1 }) == variant);
                CHECK(editor.eraseCell({ 2, 1, 1 }));
            } else {
                CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(variant));
                CHECK(editor.setCell({ 2, 1, 1 }, TileType::Air));
            }
        }
    }
    for (const auto& definition : tileTypeDefinitions()) {
        const bool directional = tileTypeIsGround(definition.type) ||
            tileTypeIsWall(definition.type) ||
            tileTypeIsConveyor(definition.type) ||
            tileTypeIsWaterStream(definition.type) ||
            tileTypeIsMirror(definition.type) || tileTypeIsTurret(definition.type) ||
            tileTypeIsPortal(definition.type) || tileTypeIsRail(definition.type) ||
            tileTypeIsRotator(definition.type) || tileTypeIsLectern(definition.type) ||
            tileTypeIsWardrobe(definition.type) || tileTypeIsButton(definition.type) ||
            tileTypeIsLever(definition.type) || tileTypeIsRobot(definition.type) ||
            tileTypeIsBeamEmitter(definition.type) || tileTypeIsFence(definition.type) ||
            (tileTypeIsPiston(definition.type) && definition.type != TileType::PistonUp);
        CHECK(membership[static_cast<std::size_t>(definition.type)] ==
            (directional ? 1 : 0));
    }
    CHECK(editorTilePalette::groupFor(TileType::Gate) == nullptr);
    CHECK(editorTilePalette::groupFor(TileType::Air) == nullptr);
    const TileType secondRecent = editor.recentTiles()[1];
    CHECK(editor.selectRecentTile(1));
    CHECK(editor.selectedTile() == secondRecent);
}

void testRockGroundVariantsPreserveBrushesAndPaint()
{
    TEST("rockGroundVariantsPreserveBrushesAndPaint");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(10, 2);
    CHECK(editor.addGroundSplat({ "Grass", "Grass", "Stone", "Mask", { 0, 1, 0 } }));
    CHECK(editor.addGroundSplat({ "Stone", "Stone", "Grass", "Mask", { 1, 0, 0 } }));
    const auto* group = editorTilePalette::groupFor(TileType::Ground);
    CHECK(group != nullptr);
    if (!group) return;
    CHECK(group->count == 10);
    int x = 0;
    for (TileType tile : group->variants()) {
        CHECK(tileTypeIsSolidBlock(tile));
        CHECK(tileTypeSupportsEntity(tile));
        editor.setSelectedTile(tile);
        // First paint a different variant so every replacement changes a cell.
        CHECK(editor.setCell({ x, 1, 0 }, tile == TileType::GroundRock10
            ? TileType::GroundRock09 : TileType::GroundRock10));
        CHECK(editor.paintGroundSplat({ x, 1, 0 }));
        CHECK(editor.paintCell({ x, 1, 0 }));
        CHECK(editor.pickTile({ x, 1, 0 }) == tile);
        CHECK(editor.selectedTile() == tile);
        CHECK(editor.tryUndoEdit());
        CHECK(editor.tryRedoEdit());
        CHECK(editor.documentLayers()[0][1][static_cast<std::size_t>(x)] == tileTypeToChar(tile));
        ++x;
    }
    CHECK(editor.groundPaint().size() == 10);
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(source));
    const auto definition = Puzzle::loadDefinitionFromFile(source);
    CHECK(definition.groundPaint == editor.groundPaint());
    const auto puzzle = Puzzle::loadFromDefinition(definition, "all rock variants");
    x = 0;
    for (TileType tile : group->variants()) {
        CHECK(puzzle.tileAt({ x++, 1, 0 }) == tile);
    }
    // Ladder validation must treat the new brushes exactly like old ground.
    const auto ladder = Puzzle::loadFromLayers({ { "cL" }, { "Q " } }, "rock-side ladder");
    CHECK(ladder.tileAt({ 0, 0, 0 }) == TileType::GroundRock10);
}

void testStoneWallVariantsPreserveBrushesAndSave()
{
    TEST("stoneWallVariantsPreserveBrushesAndSave");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(10, 3);
    const auto* group = editorTilePalette::groupFor(TileType::Wall);
    CHECK(group != nullptr);
    if (!group) return;
    CHECK(group->count == wallStoneVariantCount);
    int x = 1;
    for (TileType tile : group->variants()) {
        editor.setSelectedTile(tile);
        CHECK(editor.selectedTile() == tile);
        CHECK(editor.paintCell({ x, 1, 1 }));
        CHECK(editor.pickTile({ x, 1, 1 }) == tile);
        CHECK(editor.recentTiles().front() == tile);
        CHECK(editor.tryUndoEdit());
        CHECK(editor.documentLayers()[1][1][static_cast<std::size_t>(x)] == ' ');
        CHECK(editor.tryRedoEdit());
        CHECK(editor.documentLayers()[1][1][static_cast<std::size_t>(x)] == tileTypeToChar(tile));
        ++x;
    }
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(source).sourceSaved());
    const auto puzzle = Puzzle::loadFromFile(source);
    auto loaded = makeEditor(project);
    CHECK(loaded.loadDocument(source, false));
    x = 1;
    for (TileType tile : group->variants()) {
        CHECK(puzzle.tileAt({ x, 1, 1 }) == tile);
        CHECK(loaded.pickTile({ x, 1, 1 }) == tile);
        ++x;
    }
}

void testCliffWallSplatAssignmentsSurviveEditingAndMove()
{
    TEST("cliffWallSplatAssignmentsSurviveEditingAndMove");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(6, 3);
    const auto* group = editorTilePalette::groupFor(TileType::CliffWall);
    CHECK(group != nullptr);
    if (!group) return;
    CHECK(group->name == "Cliff Wall");
    CHECK(group->count == cliffWallVariantCount);
    CHECK(editorTilePalette::groupFor(TileType::CliffWall02) == group);
    CHECK(!editorTilePalette::groupFor(TileType::Wall)->contains(TileType::CliffWall));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::CliffWall));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::CliffWall02));
    CHECK(editor.addGroundSplat({ "Meadow", "Grass", "Stone", "Mask", { 0, 1, 0 } }));
    CHECK(editor.addGroundSplat({ "Sand", "Sand", "Stone", "SandMask", { 1, 0, 0 } }));
    CHECK(editor.beginStroke());
    CHECK(editor.paintGroundSplat({ 1, 0, 1 }));
    CHECK(editor.paintGroundSplat({ 2, 0, 1 }));
    CHECK(!editor.paintGroundSplat({ 3, 0, 1 }));
    CHECK(editor.endStroke());
    CHECK(editor.groundPaint().size() == 2);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.groundPaint().empty());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.groundPaint().size() == 2);
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::CliffWall02));
    CHECK(editor.groundPaint().size() == 2);
    CHECK(editor.pickTile({ 1, 0, 1 }) == TileType::CliffWall02);
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::WallStone02));
    CHECK(editor.groundPaint().size() == 1);
    CHECK(!editor.paintGroundSplat({ 1, 0, 1 }));
    CHECK(editor.tryUndoEdit());
    const auto beforeMove = editor.documentDefinition();
    CHECK(editor.beginMove({ 1, 0, 1 }));
    CHECK(editor.moveObject({ 4, 0, 1 }));
    CHECK(editor.pickTile({ 4, 0, 1 }) == TileType::CliffWall02);
    CHECK(Puzzle::groundSplatAt(editor.groundSplats(), editor.groundPaint(), { 4, 0, 1 })->name == "Sand");
    CHECK(editor.documentLayers()[1][0][1] == ' ');
    CHECK(editor.groundPaint().size() == 2);
    const auto afterMove = editor.documentDefinition();
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == beforeMove);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentDefinition() == afterMove);
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(source).sourceSaved());
    CHECK(Puzzle::loadDefinitionFromFile(source) == afterMove);
    CHECK(Puzzle::loadDefinitionFromFile(project.runtime / "puzzles/puzzle0.scr") == afterMove);
    auto loaded = makeEditor(project);
    CHECK(loaded.loadDocument(source, false));
    CHECK(loaded.pickTile({ 4, 0, 1 }) == TileType::CliffWall02);
    CHECK(loaded.groundPaint() == afterMove.groundPaint);
}

void testRandomizeRocksPreservesAssignmentsAndGroupsUndo()
{
    TEST("randomizeRocksPreservesAssignmentsAndGroupsUndo");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(20, 10);
    CHECK(editor.setCell({ 1, 1, 0 }, TileType::Wall));
    editor.setSelectedTile(TileType::Wall);
    editor.rotateSelectedTile(2);
    CHECK(editor.paintCell({ 1, 1, 0 }));
    CHECK(editor.setCell({ 4, 3, 1 }, TileType::Rock));
    const auto* group = editorTilePalette::groupFor(TileType::Ground);
    CHECK(group != nullptr);
    if (!group) return;
    int x = 0;
    for (const auto tile : group->variants()) {
        CHECK(editor.setCell({ x++, 8, 1 }, tile));
    }
    CHECK(editor.addGroundSplat({ "Meadow", "Grass", "Stone", "Mask", { 0, 1, 0 } }));
    CHECK(editor.addGroundSplat({ "Sand", "Sand", "Stone", "Mask", { 1, 0, 0 } }));
    CHECK(editor.paintGroundSplat({ 0, 1, 0 }));
    CHECK(editor.paintGroundSplat({ 5, 8, 1 }));
    editor.setSelectedTile(TileType::Wall);
    editor.setActiveLayer(1);
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(source));
    const auto before = editor.documentDefinition();
    CHECK(!editor.dirty());
    CHECK(editor.randomizeRocks(12345U));
    const auto randomized = editor.documentDefinition();
    CHECK(editor.dirty());
    CHECK(randomized.layers != before.layers);
    CHECK(randomized.layers[1] != before.layers[1]);
    CHECK(randomized.groundSplats == before.groundSplats);
    CHECK(randomized.groundPaint == before.groundPaint);
    CHECK(editor.tileRotationQuarterTurns({ 1, 1, 0 }) == 2);
    CHECK(editor.selectedTile() == TileType::Wall);
    CHECK(editor.activeLayer() == 1);
    CHECK(Puzzle::loadDefinitionFromFile(source).layers == before.layers);
    std::array<bool, groundRockVariantCount> seen {};
    std::array<bool, 4> seenRotations {};
    for (std::size_t z = 0; z < before.layers.size(); ++z) {
        for (std::size_t y = 0; y < before.layers[z].size(); ++y) {
            for (std::size_t column = 0; column < before.layers[z][y].size(); ++column) {
                const auto oldTile = charToTileType(before.layers[z][y][column]);
                const auto newTile = charToTileType(randomized.layers[z][y][column]);
                CHECK(oldTile && newTile);
                if (oldTile && tileTypeIsGround(*oldTile)) {
                    seenRotations[editor.tileRotationQuarterTurns({ static_cast<int>(column),
                        static_cast<int>(y), static_cast<int>(z) })] = true;
                    CHECK(newTile && tileTypeIsGround(*newTile));
                    if (newTile && tileTypeIsGround(*newTile)) seen[groundRockVariantFor(*newTile)] = true;
                } else {
                    CHECK(oldTile == newTile);
                }
            }
        }
    }
    CHECK(std::ranges::all_of(seen, [](bool chosen) { return chosen; }));
    CHECK(std::ranges::all_of(seenRotations, [](bool chosen) { return chosen; }));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers() == before.layers);
    CHECK(editor.tileRotations() == before.tileRotations);
    CHECK(editor.groundPaint() == before.groundPaint);
    CHECK(!editor.dirty());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers() == randomized.layers);
    CHECK(editor.tileRotations() == randomized.tileRotations);
    // The same seeded layout is a no-op, so it cannot add an undo record.
    CHECK(!editor.randomizeRocks(12345U));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers() == before.layers);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers() == randomized.layers);
    CHECK(editor.randomizeRocks(54321U));
    const auto rerandomized = editor.documentDefinition();
    CHECK(rerandomized.layers != randomized.layers);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers() == randomized.layers);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers() == rerandomized.layers);
    CHECK(editor.saveDocument(source));
    CHECK(Puzzle::loadDefinitionFromFile(source).layers == rerandomized.layers);
    CHECK(Puzzle::loadDefinitionFromFile(source).tileRotations == rerandomized.tileRotations);
    CHECK(Puzzle::loadDefinitionFromFile(project.runtime / "puzzles/puzzle0.scr").layers == rerandomized.layers);
    CHECK(Puzzle::loadDefinitionFromFile(source).groundPaint == before.groundPaint);
}

void testRandomizeRocksEndsStrokeAndHandlesNoGround()
{
    TEST("randomizeRocksEndsStrokeAndHandlesNoGround");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(10, 2);
    const auto before = editor.documentLayers();
    CHECK(editor.beginStroke());
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
    const auto painted = editor.documentLayers();
    CHECK(editor.randomizeRocks(12345U));
    CHECK(!editor.strokeActive());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers() == painted);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers() == before);

    editor.newDocument(1, 1);
    CHECK(editor.setCell({ 0, 0, 0 }, TileType::Wall));
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(source));
    auto emptyEditor = makeEditor(project);
    CHECK(emptyEditor.loadDocument(source, false));
    const auto empty = emptyEditor.documentLayers();
    CHECK(!emptyEditor.randomizeRocks(12345U));
    CHECK(emptyEditor.documentLayers() == empty);
    CHECK(!emptyEditor.dirty());
    CHECK(!emptyEditor.tryUndoEdit());
}

void testRandomizeWallsPreservesDocumentAndGroupsUndo()
{
    TEST("randomizeWallsPreservesDocumentAndGroupsUndo");
    TemporaryProject project;
    auto authored = makeEditor(project);
    authored.newDocument(20, 6);
    const auto* group = editorTilePalette::groupFor(TileType::Wall);
    CHECK(group != nullptr);
    if (!group) return;
    for (int z = 0; z < 2; ++z) {
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 20; ++x) {
                CHECK(authored.setCell({ x, y, z }, group->variants()[
                    static_cast<std::size_t>(x) % wallStoneVariantCount]));
            }
        }
    }
    CHECK(authored.setCell({ 0, 4, 1 }, TileType::Rock));
    authored.setSelectedTile(TileType::Rock);
    authored.rotateSelectedTile(3);
    CHECK(authored.paintCell({ 0, 4, 1 }));
    CHECK(authored.setCell({ 1, 4, 1 }, TileType::PressurePlate));
    CHECK(authored.setCell({ 2, 4, 1 }, TileType::Gate));
    // The wall rows replace the default start; keep a valid playable fixture.
    CHECK(authored.setCell({ 4, 5, 1 }, TileType::Rogue));
    CHECK(authored.addGroundSplat({ "Meadow", "Grass", "Stone", "Mask", { 0, 1, 0 } }));
    CHECK(authored.addGroundSplat({ "Sand", "Sand", "Stone", "Mask", { 1, 0, 0 } }));
    for (int x = 5; x < 20; ++x) {
        CHECK(authored.setCell({ x, 4, 0 }, x % 2 == 0 ? TileType::CliffWall : TileType::CliffWall02));
        CHECK(authored.setCell({ x, 4, 1 }, x % 2 == 0 ? TileType::CliffWall02 : TileType::CliffWall));
    }
    CHECK(authored.paintGroundSplat({ 5, 4, 1 }));
    CHECK(authored.setCell({ 0, 5, 0 }, TileType::GroundRock09));
    CHECK(authored.paintGroundSplat({ 0, 5, 0 }));
    authored.setCameraAngles(CameraAngles { 45.0f, 90.0f });
    authored.setWaterLayer(0U);
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(authored.saveDocument(source));
    auto editor = makeEditor(project);
    const bool loaded = editor.loadDocument(source, false);
    CHECK(loaded);
    if (!loaded) return;
    editor.setSelectedTile(TileType::GroundRock03);
    editor.setActiveLayer(1);
    const auto before = editor.documentDefinition();
    CHECK(!editor.dirty());
    CHECK(editor.randomizeWalls(12345U));
    const auto randomized = editor.documentDefinition();
    CHECK(editor.dirty());
    CHECK(randomized.layers[0] != before.layers[0]);
    CHECK(randomized.layers[1] != before.layers[1]);
    auto expected = before;
    expected.layers = randomized.layers;
    expected.tileRotations = randomized.tileRotations;
    CHECK(randomized == expected);
    CHECK(editor.tileRotationQuarterTurns({ 0, 4, 1 }) == 3);
    CHECK(editor.selectedTile() == TileType::GroundRock03);
    CHECK(editor.activeLayer() == 1);
    CHECK(Puzzle::loadDefinitionFromFile(source) == before);
    std::array<bool, wallStoneVariantCount> seen {};
    std::array<bool, cliffWallVariantCount> seenCliffs {};
    std::array<bool, 4> seenRotations {};
    for (std::size_t z = 0; z < before.layers.size(); ++z) {
        for (std::size_t y = 0; y < before.layers[z].size(); ++y) {
            for (std::size_t x = 0; x < before.layers[z][y].size(); ++x) {
                const auto oldTile = charToTileType(before.layers[z][y][x]);
                const auto newTile = charToTileType(randomized.layers[z][y][x]);
                CHECK(oldTile && newTile);
                if (oldTile && tileTypeIsCliffWall(*oldTile)) {
                    seenRotations[editor.tileRotationQuarterTurns({ static_cast<int>(x),
                        static_cast<int>(y), static_cast<int>(z) })] = true;
                    CHECK(newTile && tileTypeIsCliffWall(*newTile));
                    if (newTile && tileTypeIsCliffWall(*newTile)) seenCliffs[cliffWallVariantFor(*newTile)] = true;
                } else if (oldTile && tileTypeIsWall(*oldTile)) {
                    seenRotations[editor.tileRotationQuarterTurns({ static_cast<int>(x),
                        static_cast<int>(y), static_cast<int>(z) })] = true;
                    CHECK(newTile && tileTypeIsWall(*newTile));
                    CHECK(newTile && !tileTypeIsCliffWall(*newTile));
                    if (newTile && tileTypeIsWall(*newTile)) seen[wallStoneVariantFor(*newTile)] = true;
                } else {
                    CHECK(oldTile == newTile);
                }
            }
        }
    }
    CHECK(std::ranges::all_of(seen, [](bool chosen) { return chosen; }));
    CHECK(std::ranges::all_of(seenCliffs, [](bool chosen) { return chosen; }));
    CHECK(std::ranges::all_of(seenRotations, [](bool chosen) { return chosen; }));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == before);
    CHECK(!editor.dirty());
    CHECK(!editor.canUndo());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentDefinition() == randomized);
    CHECK(!editor.randomizeWalls(12345U));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == before);
    CHECK(!editor.canUndo());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.saveDocument(source));
    CHECK(Puzzle::loadDefinitionFromFile(source) == randomized);
    CHECK(Puzzle::loadDefinitionFromFile(project.runtime / "puzzles/puzzle0.scr") == randomized);
}

void testRandomizeWallsEndsStrokeAndHandlesNoWalls()
{
    TEST("randomizeWallsEndsStrokeAndHandlesNoWalls");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(10, 2);
    CHECK(editor.setCell({ 0, 1, 1 }, TileType::WallStone02));
    const auto before = editor.documentLayers();
    CHECK(editor.beginStroke());
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
    const auto painted = editor.documentLayers();
    CHECK(editor.randomizeWalls(12345U));
    CHECK(!editor.strokeActive());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers() == painted);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers() == before);

    editor.newDocument(2, 2, false);
    CHECK(editor.setCell({ 0, 0, 0 }, TileType::GroundRock09));
    CHECK(editor.setCell({ 1, 0, 1 }, TileType::Rock));
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(source));
    auto emptyEditor = makeEditor(project);
    CHECK(emptyEditor.loadDocument(source, false));
    const auto empty = emptyEditor.documentDefinition();
    CHECK(!emptyEditor.randomizeWalls(12345U));
    CHECK(emptyEditor.documentDefinition() == empty);
    CHECK(!emptyEditor.dirty());
    CHECK(!emptyEditor.canUndo());
}

void testFenceEdgesPreserveTheCellAndFollowEdits()
{
    TEST("fenceEdgesPreserveTheCellAndFollowEdits");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(6, 4, false);
    const GridPosition3 cell { 1, 1, 1 }, east { 2, 1, 1 }, north { 1, 0, 1 };
    CHECK(editor.setCell(cell, TileType::PressurePlate));
    editor.setSelectedTile(TileType::Rock);
    editor.rotateSelectedTile();
    CHECK(editor.paintCell(cell));
    const auto original = editor.documentDefinition();

    editor.setSelectedTile(TileType::FenceNorth);
    CHECK(editor.resolveEditTarget({ 1, 1, 0 }, false, false) == cell);
    CHECK(editor.resolveEditTarget({ 2, 1, 0 }, false, false) == east);
    CHECK(editor.paintCell(cell));
    editor.rotateSelectedTile();
    CHECK(editor.paintCell(cell));
    CHECK(editor.pickTile(cell) == TileType::FenceEast);
    CHECK(editor.selectedTileQuarterTurns() == 0);
    CHECK(!editor.paintCell(cell));
    CHECK(!editor.setCell(east, TileType::FenceWest));
    CHECK(editor.fences().size() == 2);
    CHECK(editor.documentLayers() == original.layers);
    CHECK(editor.coveredPlates() == original.plates);
    CHECK(editor.tileRotations() == original.tileRotations);
    CHECK(editor.documentToPuzzle().hasFenceBetween(cell, north));

    editor.setSelectedTile(TileType::FenceWest);
    CHECK(!editor.eraseCell(cell));
    CHECK(!editor.beginMove(cell));
    CHECK(editor.beginMove(east));
    CHECK(editor.pendingMove() && editor.pendingMove()->source == cell &&
        editor.pendingMove()->tile == TileType::FenceEast);
    editor.cancelMove();
    CHECK(editor.resolveEditTarget({ 2, 1, 0 }, true, false) == east);
    CHECK(editor.fenceToErase(east) == (Puzzle::Fence { cell, TileType::FenceEast }));
    CHECK(editor.eraseCell(east));
    CHECK(editor.fences().size() == 1);
    CHECK(!editor.documentToPuzzle().hasFenceBetween(cell, east));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.fences().size() == 2);
    CHECK(editor.tryRedoEdit());

    editor.setSelectedTile(TileType::FenceNorth);
    CHECK(editor.beginMove(cell));
    CHECK(editor.moveObject(east));
    CHECK(editor.documentLayers() == original.layers);
    CHECK(editor.tileRotations() == original.tileRotations);
    CHECK(editor.pickTile(east) == TileType::FenceNorth);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.setCell(east, TileType::FenceNorth));
    CHECK(editor.beginMove(cell));
    CHECK(!editor.moveObject(east));
    CHECK(editor.fences().size() == 2);
    const auto path = project.source / "edge-fences.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    auto loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.fences() == editor.fences());
    CHECK(loaded.documentToPuzzle().hasFenceBetween(north, cell));

    const auto copy = editor.copyRegion(cell, cell);
    CHECK(copy.has_value());
    if (!copy) return;
    CHECK(editor.setCell({ 4, 0, 1 }, TileType::FenceSouth));
    CHECK(editor.pasteRegion({ 4, 1, 1 }, *copy));
    CHECK(editor.fences().size() == 3); // The neighbor already owns this edge.
    CHECK(editor.pasteRegion({ 4, 2, 1 }, *copy));
    CHECK(editor.fences().size() == 4);
    CHECK(editor.documentToPuzzle().hasFenceBetween({ 4, 2, 1 }, { 4, 1, 1 }));
    CHECK(editor.fillRegion({ 4, 2, 1 }, { 4, 2, 1 }, true));
    CHECK(editor.fences().size() == 3);
    editor.resizeDocument(3, 4);
    CHECK(editor.fences().size() == 2);
    CHECK(editor.setCell({ -1, 0, 0 }, TileType::Ground));
    editor.setActiveLayer(1);
    editor.addLayerBelow();
    CHECK(editor.fences().front().cell == (GridPosition3 { 2, 1, 2 }));
    editor.deleteActiveLayer();
    CHECK(editor.fences().front().cell == east);
    editor.deleteActiveLayer();
    CHECK(editor.fences().empty());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.fences().size() == 2);
}

void testChangingPlacedTileVariantsPreservesOtherRecords()
{
    TEST("changingPlacedTileVariantsPreservesOtherRecords");
    PuzzleEditor editor;
    editor.enableExplicitLinkEditing();
    editor.newDocument(7, 3, false);
    const GridPosition3 ground { 1, 0, 0 }, device { 1, 1, 1 }, emitter { 2, 1, 1 };
    CHECK(editor.addGroundSplat({ "Grass", "Grass", "Stone", "Mask", { 0, 1, 0 } }));
    CHECK(editor.addGroundSplat({ "Stone", "Stone", "Grass", "Mask", { 1, 0, 0 } }));
    CHECK(editor.paintGroundSplat(ground));
    CHECK(editor.setAuthoredTileRotation(ground, 2));
    CHECK(editor.setCell(device, TileType::RotatorClockwise));
    CHECK(editor.setCell(emitter, TileType::ButtonEast));
    CHECK(editor.setCell(emitter, TileType::BeamEmitterBlueNorth));
    using Kind = PuzzleEditor::LinkEndpointKind;
    CHECK(editor.connectLinkEndpoints({ emitter, Kind::Source }, { device, Kind::Device }));
    CHECK(editor.createLinkGroup({ emitter, Kind::Object }, "Lights"));
    editor.setSelectedTile(TileType::WallStone03);
    editor.rotateSelectedTile();
    const auto before = editor.documentDefinition();
    const auto brush = editor.recentTiles();
    CHECK(!editor.setTileVariant(ground, TileType::Ground, TileType::Wall));
    CHECK(!editor.setTileVariant(ground, TileType::GroundRock02, TileType::GroundRock03));
    CHECK(!editor.setTileVariant({ -1, 0, 0 }, TileType::Ground, TileType::GroundRock03));
    CHECK(!editor.setAuthoredTileRotation(emitter, 1));
    CHECK(!editor.setAuthoredTileRotation(ground, 4));
    CHECK(editor.documentDefinition() == before);
    CHECK(editor.setTileVariant(ground, TileType::Ground, TileType::GroundRock10));
    CHECK(editor.setTileVariant(device, TileType::RotatorClockwise, TileType::RotatorCounterClockwise));
    CHECK(editor.setTileVariant(emitter, TileType::ButtonEast, TileType::ButtonSouth));
    CHECK(editor.setTileVariant(emitter, TileType::BeamEmitterBlueNorth, TileType::BeamEmitterRedWest));
    auto expected = before;
    expected.layers[0][0][1] = tileTypeToChar(TileType::GroundRock10);
    expected.layers[1][1][1] = tileTypeToChar(TileType::RotatorCounterClockwise);
    expected.layers[1][1][2] = tileTypeToChar(TileType::BeamEmitterRedWest);
    expected.plates.front().tile = TileType::ButtonSouth;
    CHECK(editor.documentDefinition() == expected);
    CHECK(editor.selectedTile() == TileType::WallStone03 && editor.selectedTileQuarterTurns() == 1);
    CHECK(editor.recentTiles() == brush && editor.activeLayer() == 1);
    for (int i = 0; i < 4; ++i) CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == before);
    for (int i = 0; i < 4; ++i) CHECK(editor.tryRedoEdit());
    CHECK(editor.documentDefinition() == expected);
    CHECK(editor.setAuthoredTileRotation(ground, 0));
    CHECK(editor.tileRotationQuarterTurns(ground) == 0);
    CHECK(editor.tryUndoEdit() && editor.documentDefinition() == expected);

    const GridPosition3 cart { 5, 1, 1 };
    CHECK(editor.setCell(cart, TileType::RailStopNorthSouth));
    CHECK(editor.setCell(cart, TileType::Minecart));
    const auto track = editor.documentDefinition();
    CHECK(editor.setTileVariant(cart, TileType::RailStopNorthSouth, TileType::RailStopEastWest));
    CHECK(editor.documentPlateAt(cart) == TileType::RailStopEastWest);
    CHECK(editor.minecarts().front().initialDirection == 1);
    CHECK(editor.tryUndoEdit() && editor.documentDefinition() == track);
}

void testDirectionalBrushesRotateTheirTileTypes()
{
    TEST("directionalBrushesRotateTheirTileTypes");
    constexpr std::array families {
        std::array { TileType::ConveyorUp, TileType::ConveyorRight,
            TileType::ConveyorDown, TileType::ConveyorLeft },
        std::array { TileType::StreamUp, TileType::StreamRight,
            TileType::StreamDown, TileType::StreamLeft },
        std::array { TileType::MagicMirrorNorthWest, TileType::MagicMirrorNorthEast,
            TileType::MagicMirrorSouthEast, TileType::MagicMirrorSouthWest },
        std::array { TileType::TurretNorth, TileType::TurretEast,
            TileType::TurretSouth, TileType::TurretWest },
        std::array { TileType::RobotNorth, TileType::RobotEast,
            TileType::RobotSouth, TileType::RobotWest },
        std::array { TileType::BeamEmitterGreenNorth, TileType::BeamEmitterGreenEast,
            TileType::BeamEmitterGreenSouth, TileType::BeamEmitterGreenWest },
        std::array { TileType::BeamEmitterOrangeNorth, TileType::BeamEmitterOrangeEast,
            TileType::BeamEmitterOrangeSouth, TileType::BeamEmitterOrangeWest },
        std::array { TileType::BeamEmitterPinkNorth, TileType::BeamEmitterPinkEast,
            TileType::BeamEmitterPinkSouth, TileType::BeamEmitterPinkWest },
        std::array { TileType::BeamEmitterBlueNorth, TileType::BeamEmitterBlueEast,
            TileType::BeamEmitterBlueSouth, TileType::BeamEmitterBlueWest },
        std::array { TileType::BeamEmitterYellowNorth, TileType::BeamEmitterYellowEast,
            TileType::BeamEmitterYellowSouth, TileType::BeamEmitterYellowWest },
        std::array { TileType::BeamEmitterRedNorth, TileType::BeamEmitterRedEast,
            TileType::BeamEmitterRedSouth, TileType::BeamEmitterRedWest },
        std::array { TileType::ButtonNorth, TileType::ButtonEast,
            TileType::ButtonSouth, TileType::ButtonWest },
        std::array { TileType::LeverNorth, TileType::LeverEast,
            TileType::LeverSouth, TileType::LeverWest },
        std::array { TileType::LecternSouth, TileType::LecternWest,
            TileType::LecternNorth, TileType::LecternEast },
        std::array { TileType::PortalNorth, TileType::PortalEast,
            TileType::PortalSouth, TileType::PortalWest },
        std::array { TileType::FenceNorth, TileType::FenceEast,
            TileType::FenceSouth, TileType::FenceWest },
        std::array { TileType::RailCornerNorthWest, TileType::RailCornerNorthEast,
            TileType::RailCornerSouthEast, TileType::RailCornerSouthWest },
    };
    PuzzleEditor editor;
    editor.newDocument(4, 2, false);
    editor.setWaterLayer(1);
    for (const auto& family : families) {
        editor.setSelectedTile(family.front());
        for (std::size_t step = 1; step <= 4; ++step) {
            editor.rotateSelectedTile();
            CHECK(editor.selectedTile() == family[step % 4]);
            CHECK(editor.selectedTileQuarterTurns() == 0);
        }
        CHECK(rotateTileType(family.front(), -1) == family.back());
        CHECK(rotateTileType(family.front(), 9) == family[1]);
        CHECK(editor.paintCell({ 1, 0, 1 }));
        CHECK(editor.tileRotationQuarterTurns({ 1, 0, 1 }) == 0);
        CHECK(editor.tileRotations().empty());
        CHECK(editor.eraseCell({ 1, 0, 1 }));
    }
    for (const auto& family : { std::array { TileType::RailStraightNorthSouth,
                                    TileType::RailStraightEastWest },
             std::array { TileType::RailStopNorthSouth, TileType::RailStopEastWest } }) {
        editor.setSelectedTile(family[0]);
        editor.rotateSelectedTile(-1);
        CHECK(editor.selectedTile() == family[1]);
        CHECK(editor.selectedTileQuarterTurns() == 0);
        editor.rotateSelectedTile();
        CHECK(editor.selectedTile() == family[0]);
        CHECK(rotateTileType(family[0], 2) == family[0]);
    }
    CHECK(rotateTileType(TileType::WallStone03, 1) == TileType::WallStone03);
}

void testWaterStreamsAndLilyPadsSurviveEditingAndSaving()
{
    TEST("waterStreamsAndLilyPadsSurviveEditingAndSaving");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(5, 3, false);
    editor.setWaterLayer(0);
    CHECK(editor.eraseCell({ 2, 1, 0 }));
    editor.setSelectedTile(TileType::StreamUp);
    editor.rotateSelectedTile();
    CHECK(editor.selectedTile() == TileType::StreamRight);
    CHECK(editor.paintCell({ 2, 1, 0 }));
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::LilyPad));
    editor.setLayerLocked(true);
    editor.setActiveLayer(0);
    CHECK(editor.pickTile({ 2, 1, 0 }) == TileType::StreamRight);
    CHECK(editor.selectedTile() == TileType::StreamRight);
    const auto before = editor.documentDefinition();
    CHECK(editor.tryUndoEdit());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentDefinition() == before);
    const auto path = project.source / "water-streams.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    auto loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.documentDefinition() == before);
    const auto puzzle = loaded.documentToPuzzle();
    CHECK(puzzle.tileAt({ 2, 1, 0 }) == TileType::StreamRight);
    CHECK(puzzle.movableTiles().size() == 1);
    CHECK(puzzle.movableTiles().front().type == TileType::LilyPad);
}

void testWaterTilePlacementRequiresExistingWaterAndPreservesRejectedEdits()
{
    TEST("waterTilePlacementRequiresExistingWaterAndPreservesRejectedEdits");
    PuzzleEditor editor;
    editor.newDocument(5, 3, false);
    editor.setWaterLayer(0);
    const auto before = editor.documentDefinition();
    const auto history = editor.historyStats();
    // Configuring a water layer does not turn its authored ground into water.
    for (const GridPosition3 cell : { GridPosition3 { 2, 1, 0 },
             { 2, 1, 1 }, { -1, 1, 0 }, { 5, 1, 0 }, { 2, -1, 0 },
             { 2, 3, 0 }, { 2, 1, -1 }, { 2, 1, 6 } }) {
        CHECK(!editor.canPlaceWaterTile(cell, TileType::StreamUp));
        CHECK(!editor.setCell(cell, TileType::StreamUp));
        CHECK(editor.status().find("existing water") != std::string::npos);
    }
    for (const GridPosition3 cell : { GridPosition3 { 2, 1, 0 },
             { 2, 1, 1 }, { -1, 1, 1 }, { 5, 1, 1 }, { 2, -1, 1 },
             { 2, 3, 1 }, { 2, 1, -1 }, { 2, 1, 6 } }) {
        CHECK(!editor.canPlaceWaterTile(cell, TileType::LilyPad));
        CHECK(!editor.setCell(cell, TileType::LilyPad));
        CHECK(editor.status().find("directly above water") != std::string::npos);
    }
    CHECK(editor.documentDefinition() == before);
    CHECK(editor.historyStats().undoRecords == history.undoRecords);
    CHECK(editor.historyStats().redoRecords == history.redoRecords);
    CHECK(editor.historyStats().retainedBytes == history.retainedBytes);
    CHECK(editor.documentWidth() == 5 && editor.documentHeight() == 3);
    CHECK(editor.documentDepth() == 2);

    CHECK(editor.eraseCell({ 2, 1, 0 })); // Implicit water.
    CHECK(editor.setCell({ 3, 1, 0 }, TileType::Water)); // Explicit water.
    for (const int x : { 2, 3 }) {
        CHECK(editor.canPlaceWaterTile({ x, 1, 0 }, TileType::StreamLeft));
        CHECK(editor.canPlaceWaterTile({ x, 1, 1 }, TileType::LilyPad));
        CHECK(!editor.canPlaceWaterTile({ x, 1, 2 }, TileType::LilyPad));
        CHECK(editor.setCell({ x, 1, 0 }, TileType::StreamLeft));
        CHECK(editor.setCell({ x, 1, 1 }, TileType::Rock));
        CHECK(!editor.canPlaceWaterTile({ x, 1, 1 }, TileType::LilyPad));
        const auto occupied = editor.documentDefinition();
        CHECK(!editor.setCell({ x, 1, 1 }, TileType::LilyPad));
        CHECK(editor.documentDefinition() == occupied);
        CHECK(editor.eraseCell({ x, 1, 1 }));
        CHECK(editor.setCell({ x, 1, 1 }, TileType::LilyPad));
    }
    CHECK(editor.canPlaceWaterTile({ -1, -1, -1 }, TileType::Rock));

    // A pad must sit above the surface rather than inside another water volume.
    PuzzleEditor stackedWater;
    stackedWater.newDocument(2, 2, false);
    CHECK(stackedWater.setCell({ 1, 1, 0 }, TileType::Water));
    stackedWater.setWaterLayer(1);
    CHECK(!stackedWater.canPlaceWaterTile({ 1, 1, 1 }, TileType::LilyPad));
    CHECK(!stackedWater.setCell({ 1, 1, 1 }, TileType::LilyPad));
    CHECK(stackedWater.canPlaceWaterTile({ 1, 1, 2 }, TileType::LilyPad));
}

void testWaterBrushTargetsTheWaterSurfaceAndHonorsLayerLock()
{
    TEST("waterBrushTargetsTheWaterSurfaceAndHonorsLayerLock");
    PuzzleEditor editor;
    editor.newDocument(5, 3, false);
    editor.setWaterLayer(0);
    CHECK(editor.eraseCell({ 2, 1, 0 }));
    editor.setSelectedTile(TileType::StreamUp);
    CHECK((editor.resolveEditTarget({ 2, 1, 0 }, false, false) == GridPosition3 { 2, 1, 0 }));
    CHECK((editor.resolveEditTarget({ 2, 1, 1 }, false, true) == GridPosition3 { 2, 1, 0 }));
    for (const TileType direction : { TileType::StreamUp, TileType::StreamRight,
             TileType::StreamDown, TileType::StreamLeft }) {
        editor.setSelectedTile(direction);
        const auto target = editor.resolveEditTarget({ 2, 1, 0 }, false, false);
        CHECK(target.z == 0);
        CHECK(editor.paintCell(target));
        CHECK(editor.documentLayers()[0][1][2] == tileTypeToChar(direction));
        CHECK(editor.documentDepth() == 2);
    }
    editor.setSelectedTile(TileType::LilyPad);
    const auto pad = editor.resolveEditTarget({ 2, 1, 0 }, false, false);
    CHECK((pad == GridPosition3 { 2, 1, 1 }));
    CHECK(editor.paintCell(pad));
    CHECK(editor.resolveEditTarget(pad, false, false) == pad);
    CHECK(editor.resolveEditTarget(pad, true, false) == pad);
    editor.setSelectedTile(TileType::StreamUp);
    CHECK((editor.resolveEditTarget(pad, false, false) == GridPosition3 { 2, 1, 0 }));
    CHECK(editor.paintCell(editor.resolveEditTarget(pad, false, false)));
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::LilyPad));

    editor.setLayerLocked(true);
    editor.setActiveLayer(1);
    const auto lockedStream = editor.resolveEditTarget({ 2, 1, 0 }, false, false);
    CHECK(lockedStream == pad);
    CHECK(!editor.paintCell(lockedStream));
    editor.setSelectedTile(TileType::LilyPad);
    editor.setActiveLayer(0);
    CHECK((editor.resolveEditTarget(pad, false, false) == GridPosition3 { 2, 1, 0 }));
    CHECK(!editor.paintCell(editor.resolveEditTarget(pad, false, false)));
    editor.setLayerLocked(false);

    // A picked rock/ground never projects the brush through to water behind it.
    CHECK(editor.setCell({ 3, 1, 0 }, TileType::Water));
    CHECK(editor.setCell({ 3, 1, 1 }, TileType::Rock));
    editor.setSelectedTile(TileType::StreamRight);
    CHECK((editor.resolveEditTarget({ 3, 1, 1 }, false, false) == GridPosition3 { 3, 1, 1 }));
    CHECK(!editor.paintCell(editor.resolveEditTarget({ 3, 1, 1 }, false, false)));
    CHECK(!editor.paintCell(editor.resolveEditTarget({ 4, 1, 0 }, false, false)));

    // Explicit water can exist on another layer, including the current top.
    CHECK(editor.setCell({ 4, 1, 2 }, TileType::Water));
    editor.setSelectedTile(TileType::LilyPad);
    const auto highPad = editor.resolveEditTarget({ 4, 1, 2 }, false, true);
    CHECK((highPad == GridPosition3 { 4, 1, 3 }));
    CHECK(editor.canPlaceWaterTile(highPad, TileType::LilyPad));
    CHECK(editor.paintCell(highPad));
    CHECK(editor.documentDepth() == 4);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDepth() == 3);

    // Selecting another tool retains its usual surface-placement behavior.
    editor.setTool(PuzzleEditor::Tool::Decorations);
    CHECK((editor.resolveEditTarget({ 4, 1, 2 }, false, false) == GridPosition3 { 4, 1, 3 }));
}

void testWaterTilesMoveAndEraseWithoutDrainingTheWater()
{
    TEST("waterTilesMoveAndEraseWithoutDrainingTheWater");
    PuzzleEditor editor;
    editor.newDocument(6, 3, false);
    for (const int x : { 1, 2, 4 }) CHECK(editor.setCell({ x, 1, 0 }, TileType::Water));
    CHECK(editor.setCell({ 1, 1, 0 }, TileType::StreamRight));
    const auto beforeMove = editor.documentDefinition();
    editor.setSelectedTile(TileType::Rock);
    CHECK(editor.beginMove({ 1, 1, 0 }));
    CHECK((editor.resolveMoveTarget({ 2, 1, 0 }) == GridPosition3 { 2, 1, 0 }));
    CHECK(editor.moveObject(editor.resolveMoveTarget({ 2, 1, 0 })));
    CHECK(editor.documentLayers()[0][1][1] == tileTypeToChar(TileType::Water));
    CHECK(editor.documentLayers()[0][1][2] == tileTypeToChar(TileType::StreamRight));
    const auto afterMove = editor.documentDefinition();
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == beforeMove);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentDefinition() == afterMove);

    CHECK(editor.beginMove({ 2, 1, 0 }));
    const auto beforeFailure = editor.documentDefinition();
    const auto history = editor.historyStats();
    CHECK(!editor.moveObject({ 3, 1, 0 }));
    CHECK(editor.documentDefinition() == beforeFailure);
    CHECK(editor.historyStats().undoRecords == history.undoRecords);
    CHECK(editor.historyStats().redoRecords == history.redoRecords);
    CHECK(editor.beginMove({ 2, 1, 0 }));
    CHECK(!editor.moveObject({ -1, 1, 0 }));
    CHECK(editor.documentDefinition() == beforeFailure);

    CHECK(editor.setCell({ 2, 1, 1 }, TileType::LilyPad));
    const auto beforePadMove = editor.documentDefinition();
    CHECK(editor.beginMove({ 2, 1, 1 }));
    CHECK((editor.resolveMoveTarget({ 4, 1, 0 }) == GridPosition3 { 4, 1, 1 }));
    CHECK(editor.moveObject(editor.resolveMoveTarget({ 4, 1, 0 })));
    CHECK(editor.documentLayers()[0][1][2] == tileTypeToChar(TileType::StreamRight));
    CHECK(editor.documentLayers()[1][1][4] == tileTypeToChar(TileType::LilyPad));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == beforePadMove);
    CHECK(editor.beginMove({ 2, 1, 1 }));
    CHECK(!editor.moveObject({ 3, 1, 1 }));
    CHECK(editor.documentDefinition() == beforePadMove);
    CHECK(editor.beginMove({ 2, 1, 1 }));
    CHECK(!editor.moveObject({ 4, 1, 2 }));
    CHECK(editor.documentDefinition() == beforePadMove);

    // Merging two currents of the same direction still removes the source's flow.
    CHECK(editor.setCell({ 4, 1, 0 }, TileType::StreamRight));
    CHECK(editor.beginMove({ 2, 1, 0 }));
    CHECK(editor.moveObject({ 4, 1, 0 }));
    CHECK(editor.documentLayers()[0][1][2] == tileTypeToChar(TileType::Water));
    CHECK(editor.eraseCell({ 4, 1, 0 }));
    CHECK(editor.documentLayers()[0][1][4] == tileTypeToChar(TileType::Water));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[0][1][4] == tileTypeToChar(TileType::StreamRight));
    editor.setWaterLayer(0);
    CHECK(editor.eraseCell({ 4, 1, 0 }));
    CHECK(editor.documentLayers()[0][1][4] == tileTypeToChar(TileType::Air));
    CHECK(editor.documentToPuzzle().tileAt({ 4, 1, 0 }) == TileType::Water);
}

void testRobotBrushPreservesHeadingPlatesAndUndoThroughSave()
{
    TEST("robotBrushPreservesHeadingPlatesAndUndoThroughSave");
    TemporaryProject project;
    PuzzleEditor editor = makeEditor(project);
    editor.newDocument(5, 3, false);
    const GridPosition3 cell { 2, 1, 1 };
    const auto* group = editorTilePalette::groupFor(TileType::RobotNorth);
    CHECK(group != nullptr && group->name == "Robot" && group->rotationOnly);
    CHECK(editor.setCell(cell, TileType::PressurePlate));
    editor.setSelectedTile(TileType::RobotNorth);
    editor.rotateSelectedTile();
    CHECK(editor.selectedTile() == TileType::RobotEast);
    CHECK(editor.paintCell(cell));
    CHECK(editor.documentPlateAt(cell) == TileType::PressurePlate);
    CHECK(editor.documentToPuzzle().movableTiles().back().type == TileType::RobotEast);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][2] == 'P');
    CHECK(editor.tryRedoEdit());
    CHECK(editor.pickTile(cell) == TileType::RobotEast);
    CHECK(editor.selectedTile() == TileType::RobotEast);
    CHECK(editor.selectedTileQuarterTurns() == 0);
    const auto path = project.source / "robot.scr";
    CHECK(editor.saveDocument(path).sourceSaved());
    auto loaded = makeEditor(project);
    CHECK(loaded.loadDocument(path, false));
    CHECK(loaded.documentLayers()[1][1][2] == '}');
    CHECK(loaded.documentPlateAt(cell) == TileType::PressurePlate);
    CHECK(loaded.documentToPuzzle().movableTiles().back().type == TileType::RobotEast);
    CHECK(loaded.eraseCell(cell));
    CHECK(loaded.documentLayers()[1][1][2] == 'P');
    CHECK(loaded.tryUndoEdit());
    CHECK(loaded.documentLayers()[1][1][2] == '}');
}

void testTileBrushRotationsSurviveEditingAndSaving()
{
    TEST("tileBrushRotationsSurviveEditingAndSaving");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(4, 3, false);
    editor.setSelectedTile(TileType::WallStone02);
    editor.rotateSelectedTile(5);
    CHECK(editor.selectedTile() == TileType::WallStone02);
    CHECK(editor.selectedTileQuarterTurns() == 1);
    editor.setSelectedTile(TileType::WallStone02);
    CHECK(editor.selectedTileQuarterTurns() == 1);
    CHECK(editor.selectRecentTile(0));
    CHECK(editor.selectedTileQuarterTurns() == 1);
    CHECK(editor.paintCell({ 1, 0, 1 }));
    CHECK(editor.tileRotationQuarterTurns({ 1, 0, 1 }) == 1);
    CHECK(editor.pickTile({ 1, 0, 0 }) == TileType::WallStone02);
    CHECK(editor.selectedTileQuarterTurns() == 1);
    CHECK(editor.paintCell({ 2, 0, 1 }));
    editor.rotateSelectedTile(-2);
    CHECK(editor.selectedTileQuarterTurns() == 3);
    CHECK(editor.paintCell({ 2, 0, 1 }));
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 3);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 1);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 3);
    CHECK(!editor.setCell({ 2, 0, 1 }, TileType::WallStone02));
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 3);
    CHECK(editor.beginMove({ 1, 0, 1 }));
    CHECK(editor.moveObject({ 3, 0, 1 }));
    CHECK(editor.tileRotationQuarterTurns({ 1, 0, 1 }) == 0);
    CHECK(editor.tileRotationQuarterTurns({ 3, 0, 1 }) == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.tileRotationQuarterTurns({ 1, 0, 1 }) == 1);
    CHECK(editor.tryRedoEdit());
    CHECK(editor.eraseCell({ 2, 0, 1 }));
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 0);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 3);
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::Rock));
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 0);
    editor.setSelectedTile(TileType::Rock);
    editor.rotateSelectedTile();
    CHECK(editor.paintCell({ 2, 0, 1 }));
    CHECK(editor.setCell({ 2, 0, 1 }, TileType::PressurePlate));
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 1);
    CHECK(editor.eraseCell({ 2, 0, 1 }));
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 0);

    editor.setSelectedTile(TileType::GroundRock04);
    editor.rotateSelectedTile(2);
    CHECK(editor.paintCell({ 1, 1, 0 }));
    const auto beforeExpansion = editor.documentDefinition();
    CHECK(editor.paintCell({ -1, -1, 1 }));
    CHECK(editor.tileRotationQuarterTurns({ 4, 1, 1 }) == 1);
    CHECK(editor.tileRotationQuarterTurns({ 2, 2, 0 }) == 2);
    CHECK(editor.tileRotationQuarterTurns({ 0, 0, 1 }) == 2);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == beforeExpansion);
    CHECK(editor.tryRedoEdit());
    editor.setActiveLayer(1);
    editor.addLayerBelow();
    CHECK(editor.tileRotationQuarterTurns({ 4, 1, 2 }) == 1);
    editor.deleteActiveLayer();
    CHECK(editor.tileRotationQuarterTurns({ 4, 1, 1 }) == 1);
    const auto beforeResize = editor.documentDefinition();
    editor.resizeDocument(3, 2);
    CHECK(editor.tileRotationQuarterTurns({ 4, 1, 1 }) == 0);
    CHECK(editor.tileRotationQuarterTurns({ 2, 2, 0 }) == 0);
    CHECK(editor.tileRotationQuarterTurns({ 0, 0, 1 }) == 2);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == beforeResize);
    const auto source = project.source / "puzzles/puzzle0.scr";
    CHECK(editor.saveDocument(source));
    const auto expected = editor.documentDefinition();
    CHECK(Puzzle::loadDefinitionFromFile(source) == expected);
    CHECK(Puzzle::loadDefinitionFromFile(project.runtime / "puzzles/puzzle0.scr") == expected);
    auto loaded = makeEditor(project);
    CHECK(loaded.loadDocument(source, false));
    CHECK(loaded.tileRotations() == expected.tileRotations);
    CHECK(loaded.documentToPuzzle().tileRotations() == expected.tileRotations);
    CHECK(std::ranges::all_of(loaded.tileRotations(), [](const auto& rotation) {
        return rotation.quarterTurns > 0 && rotation.quarterTurns < 4;
    }));
}

void testTileRotationsSurviveDraftSwitchesAndCursorPlayback()
{
    TEST("tileRotationsSurviveDraftSwitchesAndCursorPlayback");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(3, 2, false);
    const auto first = project.source / "puzzles/puzzle0.scr";
    const auto second = project.source / "puzzles/puzzle1.scr";
    CHECK(editor.saveDocument(first));
    CHECK(editor.saveDocument(second));
    CHECK(editor.loadDocument(first, false));
    editor.setSelectedTile(TileType::Rock);
    editor.rotateSelectedTile(3);
    CHECK(editor.paintCell({ 1, 0, 1 }));
    const auto changed = editor.documentDefinition();
    CHECK(editor.openDocument(second));
    CHECK(editor.tileRotations().empty());
    CHECK(editor.openDocument(first));
    CHECK(editor.documentDefinition() == changed);
    CHECK(editor.selectedTileQuarterTurns() == 3);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.tileRotations().empty());
    CHECK(editor.tryRedoEdit());
    CHECK(editor.tileRotations() == changed.tileRotations);
    editor.setSelectedTile(TileType::Rogue);
    editor.rotateSelectedTile(2);
    CHECK(editor.paintCell({ 0, 0, 1 }));
    editor.setLayerLocked(true);
    editor.setActiveLayer(1);
    const auto beforePlayback = editor.documentDefinition();
    const auto playback = editor.beginDraftPlayback(nullptr, GridPosition3 { 2, 1, 1 });
    CHECK(playback.has_value());
    if (playback) {
        CHECK(playback->tileRotationQuarterTurns({ 0, 0, 1 }) == 0);
        CHECK(playback->tileRotationQuarterTurns({ 2, 1, 1 }) == 2);
        CHECK(playback->tileRotationQuarterTurns({ 1, 0, 1 }) == 3);
    }
    CHECK(editor.documentDefinition() == beforePlayback);
}

void testUnsortedRotationRecordsSupportBrushUpdates()
{
    TEST("unsortedRotationRecordsSupportBrushUpdates");
    TemporaryProject project;
    const auto source = project.source / "puzzles/puzzle0.scr";
    std::filesystem::create_directories(source.parent_path());
    {
        std::ofstream file(source);
        file << "@tilerotation {\"cell\":[2,0,1],\"quarterTurns\":3}\n"
                "@tilerotation {\"cell\":[1,0,1],\"quarterTurns\":1}\n"
                "@layer 0\n...\n@layer 1\nQ##\n";
    }
    auto editor = makeEditor(project);
    CHECK(editor.tileRotationQuarterTurns({ 1, 0, 1 }) == 1);
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 3);
    CHECK(editor.tileRotations().size() == 2);
    if (editor.tileRotations().size() != 2) return;
    CHECK(editor.tileRotations().front().cell == GridPosition3({ 1, 0, 1 }));
    CHECK(!editor.reloadFromDisk());
    editor.setSelectedTile(TileType::Wall);
    editor.rotateSelectedTile(2);
    CHECK(editor.paintCell({ 2, 0, 1 }));
    CHECK(editor.tileRotationQuarterTurns({ 1, 0, 1 }) == 1);
    CHECK(editor.tileRotationQuarterTurns({ 2, 0, 1 }) == 2);
    CHECK(editor.tileRotations().size() == 2);
    editor.rotateSelectedTile(-2);
    CHECK(editor.paintCell({ 1, 0, 1 }));
    CHECK(editor.tileRotationQuarterTurns({ 1, 0, 1 }) == 0);
    CHECK(editor.tileRotations().size() == 1);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.tileRotationQuarterTurns({ 1, 0, 1 }) == 1);
}

PuzzleEditor::HistoryStats checkHistoryBudget(
    const PuzzleEditor& editor, std::size_t undo, std::size_t redo)
{
    const auto stats = editor.historyStats();
    const auto limits = editor.historyLimits();
    CHECK(stats.undoRecords == undo);
    CHECK(stats.redoRecords == redo);
    CHECK(stats.undoRecords + stats.redoRecords <= limits.maxRecords);
    CHECK(stats.retainedBytes <= limits.maxBytes);
    CHECK((stats.retainedBytes == 0) == (undo + redo == 0));
    return stats;
}

void testHistoryRecordLimitPreservesUndoRedoOrderAndBranches()
{
    TEST("historyRecordLimitPreservesUndoRedoOrderAndBranches");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(6, 3, false);
    editor.setHistoryLimits({ .maxRecords = 3, .maxBytes = SIZE_MAX });
    const auto wallAt = [&](int x) {
        return editor.documentLayers()[1][1][static_cast<std::size_t>(x)] == tileTypeToChar(TileType::Wall);
    };
    for (int x = 1; x <= 4; ++x) CHECK(editor.setCell({ x, 1, 1 }, TileType::Wall));
    const auto full = checkHistoryBudget(editor, 3, 0);
    for (int x = 4; x >= 2; --x) {
        CHECK(editor.tryUndoEdit());
        CHECK(!wallAt(x));
        CHECK(wallAt(x - 1));
        CHECK(editor.historyStats().retainedBytes == full.retainedBytes);
    }
    checkHistoryBudget(editor, 0, 3);
    CHECK(!editor.tryUndoEdit());
    CHECK(wallAt(1)); // The evicted edit is the retained document's base.
    CHECK(editor.tryRedoEdit());
    CHECK(wallAt(2));
    CHECK(!wallAt(3));
    checkHistoryBudget(editor, 1, 2);
    CHECK(editor.setCell({ 5, 1, 1 }, TileType::Wall));
    checkHistoryBudget(editor, 2, 0);
    CHECK(!editor.tryRedoEdit());
    CHECK(editor.tryUndoEdit());
    CHECK(!wallAt(5));
    CHECK(editor.tryUndoEdit());
    CHECK(!wallAt(2));
    CHECK(wallAt(1));
    CHECK(!editor.tryUndoEdit());
}

void testReducingHistoryLimitRetainsNearestRedoSteps()
{
    TEST("reducingHistoryLimitRetainsNearestRedoSteps");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(6, 3, false);
    editor.setHistoryLimits({ .maxRecords = 4, .maxBytes = SIZE_MAX });
    for (int x = 1; x <= 4; ++x) CHECK(editor.setCell({ x, 1, 1 }, TileType::Wall));
    for (int count = 0; count < 3; ++count) CHECK(editor.tryUndoEdit());
    checkHistoryBudget(editor, 1, 3);
    editor.setHistoryLimits({ .maxRecords = 2, .maxBytes = SIZE_MAX });
    checkHistoryBudget(editor, 0, 2);
    // x4 is the farthest redo; retaining it while dropping x2 would jump over
    // an intermediate state. Redo must instead visit x2 and then x3 exactly.
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][1] == " ##   ");
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][1] == " ###  ");
    CHECK(!editor.tryRedoEdit());
    checkHistoryBudget(editor, 2, 0);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1] == " ##   ");
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1] == " #    ");
    CHECK(!editor.tryUndoEdit());
}

void testGroupedAndCancelledEditsRespectHistoryBudget()
{
    TEST("groupedAndCancelledEditsRespectHistoryBudget");
    TemporaryProject project;
    auto editor = makeEditor(project);
    editor.newDocument(5, 3, false);
    editor.setHistoryLimits({ .maxRecords = 2, .maxBytes = SIZE_MAX });
    CHECK(editor.beginStroke());
    for (int x = 1; x <= 3; ++x) CHECK(editor.setCell({ x, 1, 1 }, TileType::Wall));
    checkHistoryBudget(editor, 0, 0); // Pending rollback snapshots are not committed history.
    CHECK(editor.endStroke());
    const auto grouped = checkHistoryBudget(editor, 1, 0);
    CHECK(editor.tryUndoEdit());
    checkHistoryBudget(editor, 0, 1);
    CHECK(editor.beginStroke());
    CHECK(!editor.endStroke());
    CHECK(editor.beginStroke());
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::Wall));
    CHECK(editor.eraseCell({ 2, 1, 1 }));
    CHECK(editor.endStroke());
    CHECK(editor.historyStats().retainedBytes == grouped.retainedBytes);
    checkHistoryBudget(editor, 0, 1); // A net-zero stroke preserves the redo branch.
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][1] == " ### ");

    auto decorations = makeEditor(project);
    decorations.newDocument(3, 2, false);
    decorations.setHistoryLimits({ .maxRecords = 2, .maxBytes = SIZE_MAX });
    decorations.setSelectedDecorationModel("Stone");
    CHECK(decorations.placeDecoration({ 1, 1, 1 }));
    CHECK(decorations.selectDecoration(0));
    CHECK(decorations.setCell({ 2, 1, 1 }, TileType::Wall));
    CHECK(decorations.tryUndoEdit());
    const auto beforeCancel = checkHistoryBudget(decorations, 1, 1);
    const auto original = *decorations.selectedDecoration();
    CHECK(decorations.beginSelectedDecorationTransform());
    auto moved = original;
    moved.position.x += 0.5f;
    CHECK(decorations.previewSelectedDecorationTransform(moved));
    CHECK(decorations.endSelectedDecorationTransform(false));
    CHECK(*decorations.selectedDecoration() == original);
    CHECK(decorations.historyStats().retainedBytes == beforeCancel.retainedBytes);
    checkHistoryBudget(decorations, 1, 1);
    CHECK(decorations.beginSelectedDecorationTransform());
    CHECK(decorations.endSelectedDecorationTransform());
    checkHistoryBudget(decorations, 1, 1); // A transform with no previews is also a no-op.
    CHECK(decorations.beginSelectedDecorationTransform());
    CHECK(decorations.previewSelectedDecorationTransform(moved));
    moved.position.x += 0.25f;
    CHECK(decorations.previewSelectedDecorationTransform(moved));
    CHECK(decorations.endSelectedDecorationTransform());
    checkHistoryBudget(decorations, 2, 0);
    CHECK(decorations.tryUndoEdit());
    CHECK(*decorations.selectedDecoration() == original);
    CHECK(decorations.tryUndoEdit());
    CHECK(decorations.decorations().empty());
    CHECK(!decorations.tryUndoEdit());
}

void testHistoryBudgetIsGlobalAcrossDraftsAndFailedOpen()
{
    TEST("historyBudgetIsGlobalAcrossDraftsAndFailedOpen");
    TemporaryProject project;
    auto editor = makeEditor(project);
    const std::array paths { project.source / "puzzles/puzzle0.scr",
        project.source / "puzzles/puzzle1.scr", project.source / "puzzles/puzzle2.scr" };
    for (const auto& path : paths) {
        editor.newDocument(4, 3, false);
        CHECK(editor.saveDocument(path));
    }
    editor.setHistoryLimits({ .maxRecords = 4, .maxBytes = SIZE_MAX });
    for (const auto& path : paths) {
        CHECK(editor.openDocument(path));
        CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
        CHECK(editor.setCell({ 2, 1, 1 }, TileType::Wall));
    }
    checkHistoryBudget(editor, 4, 0); // The oldest puzzle's two records were evicted.
    CHECK(editor.tryUndoEdit());
    const auto beforeFailedOpen = checkHistoryBudget(editor, 3, 1);
    const auto currentDraft = editor.documentDefinition();
    CHECK(!editor.openDocument(project.source / "puzzles/missing.scr"));
    CHECK(editor.loadedDocumentPath() == paths[2]);
    CHECK(editor.documentDefinition() == currentDraft);
    CHECK(editor.historyStats().retainedBytes == beforeFailedOpen.retainedBytes);
    checkHistoryBudget(editor, 3, 1);

    CHECK(editor.openDocument(paths[0]));
    CHECK(editor.documentLayers()[1][1] == " ## ");
    CHECK(editor.dirty());
    CHECK(!editor.canUndo());
    CHECK(!editor.tryUndoEdit());
    checkHistoryBudget(editor, 3, 1);
    CHECK(editor.openDocument(paths[1]));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.setCell({ 3, 1, 1 }, TileType::Wall));
    CHECK(editor.documentLayers()[1][1] == " # #");
    CHECK(!editor.canRedo());
    checkHistoryBudget(editor, 3, 1);
    CHECK(editor.openDocument(paths[2]));
    CHECK(editor.tryRedoEdit());
    CHECK(editor.documentLayers()[1][1] == " ## ");
    checkHistoryBudget(editor, 4, 0);
    editor.setHistoryLimits({ .maxRecords = 2, .maxBytes = SIZE_MAX });
    checkHistoryBudget(editor, 2, 0);
    CHECK(editor.openDocument(paths[1]));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1] == " #  ");
    CHECK(!editor.tryUndoEdit());
    CHECK(editor.openDocument(paths[2]));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1] == " #  ");
    CHECK(!editor.tryUndoEdit());
    checkHistoryBudget(editor, 0, 2);

    editor.setHistoryLimits({ .maxRecords = 0, .maxBytes = SIZE_MAX });
    checkHistoryBudget(editor, 0, 0);
    CHECK(editor.openDocument(paths[1]));
    CHECK(!editor.canUndo());
    CHECK(!editor.canRedo());
    CHECK(editor.setCell({ 3, 2, 1 }, TileType::Wall));
    checkHistoryBudget(editor, 0, 0);
}

void testOversizedEditIsAnUndoBarrierWithoutDiscardingOtherDrafts()
{
    TEST("oversizedEditIsAnUndoBarrierWithoutDiscardingOtherDrafts");
    TemporaryProject project;
    auto editor = makeEditor(project);
    const auto first = project.source / "puzzles/puzzle0.scr";
    const auto second = project.source / "puzzles/puzzle1.scr";
    editor.newDocument(4, 3, false);
    CHECK(editor.setCell({ 1, 1, 1 }, TileType::Lectern));
    CHECK(editor.saveDocument(first));
    CHECK(editor.saveDocument(second));
    editor.setHistoryLimits({ .maxRecords = 0, .maxBytes = SIZE_MAX });
    editor.setHistoryLimits({ .maxRecords = 8, .maxBytes = SIZE_MAX });
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::Wall));
    const auto smallRecordBytes = checkHistoryBudget(editor, 1, 0).retainedBytes;
    editor.setHistoryLimits({ .maxRecords = 0, .maxBytes = SIZE_MAX });
    const std::size_t byteLimit = smallRecordBytes * 3;
    editor.setHistoryLimits({ .maxRecords = 8, .maxBytes = byteLimit });
    CHECK(editor.openDocument(first));
    CHECK(editor.setCell({ 2, 1, 1 }, TileType::Wall));
    CHECK(editor.openDocument(second));
    CHECK(editor.setCell({ 3, 1, 1 }, TileType::Wall));
    checkHistoryBudget(editor, 2, 0);
    const std::string oversizedText(byteLimit + 1, 'x');
    CHECK(editor.setLecternText(0, oversizedText));
    CHECK(editor.lecterns().front().text == oversizedText);
    CHECK(editor.dirty());
    CHECK(!editor.canUndo());
    CHECK(!editor.tryUndoEdit());
    checkHistoryBudget(editor, 1, 0); // The other puzzle's history survived.
    CHECK(editor.setLecternText(0, "small")); // The oversized before-state also cannot be retained.
    CHECK(!editor.canUndo());
    checkHistoryBudget(editor, 1, 0);
    const auto afterBarrier = editor.documentDefinition();
    CHECK(editor.setCell({ 0, 2, 1 }, TileType::Wall));
    checkHistoryBudget(editor, 2, 0);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition() == afterBarrier);
    CHECK(!editor.tryUndoEdit());
    checkHistoryBudget(editor, 1, 1);
    CHECK(editor.openDocument(first));
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentLayers()[1][1][2] == tileTypeToChar(TileType::Air));
    checkHistoryBudget(editor, 0, 2);
}

void testHistoryAccountingFollowsPuzzleArchivesAndReloads()
{
    for (const bool tightBytes : { false, true }) {
        TEST(tightBytes ? "historyByteLimitReappliedAfterPuzzleArchive"
                        : "historyAccountingFollowsPuzzleArchivesAndReloads");
        TemporaryProject project;
        // Snapshots copy native path strings. Pick a prefix whose copied
        // puzzle path exactly fills its capacity, so archiving grows retained storage.
        // This avoids depending on MSVC's wchar_t allocation bucket size or
        // the machine-specific temporary directory's length.
        const auto sourceRoot = project.source;
        bool capacityBoundaryFound = false;
        for (std::size_t padding = 1; padding <= 64; ++padding) {
            const auto candidate = sourceRoot / std::string(padding, 'p');
            const auto normalized = std::filesystem::absolute(
                candidate / "puzzles/puzzle9.scr").lexically_normal();
            const std::filesystem::path retainedCopy(normalized);
            if (retainedCopy.native().size() == retainedCopy.native().capacity()) {
                project.source = candidate;
                capacityBoundaryFound = true;
                break;
            }
        }
        CHECK(capacityBoundaryFound);
        if (!capacityBoundaryFound) continue;
        const auto levelRoot = project.source / "puzzles";
        std::filesystem::create_directories(levelRoot);
        for (int screen = 0; screen < 10; ++screen) {
            std::ofstream(levelRoot / ("puzzle" + std::to_string(screen) + ".scr"))
                << "@layer 0\n....\n....\n....\n@layer 1\nC   \n    \n   E\n";
        }
        auto editor = makeEditor(project);
        editor.setHistoryLimits({ .maxRecords = 8, .maxBytes = SIZE_MAX });
        CHECK(editor.openDocument(levelRoot / "puzzle9.scr"));
        CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
        CHECK(editor.setCell({ 2, 1, 1 }, TileType::Wall));
        CHECK(editor.tryUndoEdit());
        CHECK(editor.openDocument(levelRoot / "puzzle0.scr"));
        const auto beforeRemap = checkHistoryBudget(editor, 1, 1);
        if (tightBytes) {
            editor.setHistoryLimits({ .maxRecords = 8, .maxBytes = beforeRemap.retainedBytes });
        }
        const auto puzzles = editor.collectPuzzles();
        CHECK(puzzles.size() == 10);
        if (puzzles.size() != 10) continue;
        editor.deletePuzzle(puzzles.back());
        const auto shifted = puzzleFilePath(project.source / "Deleted", puzzles.back().id);
        const bool shiftedExists = std::filesystem::exists(shifted);
        CHECK_MESSAGE(shiftedExists, editor.status().c_str());
        if (!shiftedExists) continue;
        checkHistoryBudget(editor, tightBytes ? 0 : 1, 1);
        if (!tightBytes) CHECK(editor.historyStats().retainedBytes > beforeRemap.retainedBytes);
        const bool openedShifted = editor.openDocument(shifted);
        CHECK_MESSAGE(openedShifted, editor.status().c_str());
        if (!openedShifted) continue;
        CHECK(editor.loadedDocumentPath() == shifted);
        CHECK(editor.documentLayers()[1][1] == " #  ");
        CHECK(editor.tryRedoEdit());
        CHECK(editor.documentLayers()[1][1] == " ## ");
        CHECK(editor.loadedDocumentPath() == shifted);
        CHECK(editor.tryUndoEdit());
        CHECK(editor.documentLayers()[1][1] == " #  ");
        CHECK(editor.canUndo() == !tightBytes);
        editor.restoreDeletedPuzzle(shifted);
        CHECK(editor.saveLoadedDocument());
        const auto beforeReload = editor.historyStats();
        CHECK(!editor.reloadFromDisk());
        CHECK(editor.historyStats().retainedBytes == beforeReload.retainedBytes);
        auto outside = editor.documentDefinition();
        outside.layers[1][1][1] = tileTypeToChar(TileType::Air);
        {
            std::ofstream file(editor.loadedDocumentPath(), std::ios::trunc);
            for (const auto& line : Puzzle::serializeDefinition(outside)) file << line << '\n';
        }
        CHECK(editor.reloadFromDisk());
        CHECK(editor.documentDefinition() == outside);
        checkHistoryBudget(editor, 0, 0);
    }
}

int main()
{
    testEnemyGateEditingPersistsAndIgnoresPlateColors();
    testHistoryRecordLimitPreservesUndoRedoOrderAndBranches();
    testReducingHistoryLimitRetainsNearestRedoSteps();
    testGroupedAndCancelledEditsRespectHistoryBudget();
    testHistoryBudgetIsGlobalAcrossDraftsAndFailedOpen();
    testOversizedEditIsAnUndoBarrierWithoutDiscardingOtherDrafts();
    testHistoryAccountingFollowsPuzzleArchivesAndReloads();
    testChangingPlacedTileVariantsPreservesOtherRecords();
    testDirectionalBrushesRotateTheirTileTypes();
    testRobotBrushPreservesHeadingPlatesAndUndoThroughSave();
    testWaterStreamsAndLilyPadsSurviveEditingAndSaving();
    testWaterTilePlacementRequiresExistingWaterAndPreservesRejectedEdits();
    testWaterBrushTargetsTheWaterSurfaceAndHonorsLayerLock();
    testWaterTilesMoveAndEraseWithoutDrainingTheWater();
    testTileBrushRotationsSurviveEditingAndSaving();
    testTileRotationsSurviveDraftSwitchesAndCursorPlayback();
    testUnsortedRotationRecordsSupportBrushUpdates();
    testRandomizeWallsPreservesDocumentAndGroupsUndo();
    testRandomizeWallsEndsStrokeAndHandlesNoWalls();
    testRandomizeRocksPreservesAssignmentsAndGroupsUndo();
    testRandomizeRocksEndsStrokeAndHandlesNoGround();
    testRockGroundVariantsPreserveBrushesAndPaint();
    testStoneWallVariantsPreserveBrushesAndSave();
    testGroupedPalettePreservesDirectionalBrushes();
    testFenceEdgesPreserveTheCellAndFollowEdits();
    TEST("lecternTextFollowsEditorTransactions");
    {
        TemporaryProject project;
        auto editor = makeEditor(project);
        editor.newDocument(5, 3, false);
        CHECK(tileTypeIsPlayerStart(*charToTileType(editor.documentLayers()[1][0][0])));
        CHECK(editor.setCell({ 1, 1, 1 }, TileType::Lectern));
        CHECK(editor.lecterns().size() == 1);
        CHECK(editor.setLecternText(0, "First line.\nSecond line."));
        CHECK(editor.tryUndoEdit());
        CHECK(editor.lecterns()[0].text.empty());
        CHECK(editor.tryRedoEdit());
        const std::string text = editor.lecterns()[0].text;
        CHECK(editor.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::LecternSouth);
        CHECK(editor.setCell({ 1, 1, 1 }, TileType::LecternEast));
        CHECK(editor.lecterns()[0].text == text);
        CHECK(editor.tryUndoEdit());
        CHECK(editor.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::LecternSouth);
        CHECK(editor.tryRedoEdit());
        CHECK(editor.documentToPuzzle().tileAt({ 1, 1, 1 }) == TileType::LecternEast);
        CHECK(!editor.setCell({ 1, 1, 1 }, TileType::LecternEast));
        CHECK(editor.pickTile({ 1, 1, 1 }) == TileType::LecternEast);
        CHECK(editor.selectedTile() == TileType::LecternEast);
        CHECK(editor.beginMove({ 1, 1, 1 }));
        CHECK(editor.moveObject({ 3, 1, 1 }));
        CHECK(editor.lecterns()[0].cell == GridPosition3({ 3, 1, 1 }));
        CHECK(editor.lecterns()[0].text == text);
        CHECK(editor.documentToPuzzle().tileAt({ 3, 1, 1 }) == TileType::LecternEast);
        CHECK(editor.tryUndoEdit());
        CHECK(editor.lecterns()[0].cell == GridPosition3({ 1, 1, 1 }));
        editor.setActiveLayer(1);
        editor.addLayerBelow();
        CHECK(editor.lecterns()[0].cell.z == 2);
        CHECK(editor.tryUndoEdit());
        CHECK(editor.lecterns()[0].cell.z == 1);
        const auto path = project.source / "lectern.scr";
        CHECK(editor.saveDocument(path).sourceSaved());
        CHECK(Puzzle::loadFromFile(path).lecternAt({ 1, 1, 1 })->text == text);
        CHECK(Puzzle::loadFromFile(path).tileAt({ 1, 1, 1 }) == TileType::LecternEast);
        CHECK(!editor.dirty());
        CHECK(editor.setCell({ 1, 1, 1 }, TileType::LecternWest));
        CHECK(editor.dirty());
        CHECK(editor.tryUndoEdit());
        CHECK(!editor.dirty());
        auto loaded = makeEditor(project);
        CHECK(loaded.loadDocument(path, false));
        CHECK(loaded.lecterns() == editor.lecterns());
        CHECK(editor.setCell({ 1, 1, 1 }, TileType::Wall));
        CHECK(editor.lecterns().empty());
        CHECK(editor.tryUndoEdit());
        CHECK(editor.lecterns()[0].text == text);
        editor.resizeDocument(1, 1);
        CHECK(editor.lecterns().empty());
        CHECK(editor.tryUndoEdit());
        CHECK(editor.lecterns()[0].text == text);
        editor.setActiveLayer(1);
        editor.deleteActiveLayer();
        CHECK(editor.lecterns().empty());
        CHECK(editor.tryUndoEdit());
        CHECK(editor.lecterns()[0].text == text);
        CHECK(editor.setCell({ -1, 0, 1 }, TileType::Wall));
        CHECK(editor.lecterns()[0].cell == GridPosition3({ 2, 1, 1 }));
        CHECK(editor.lecterns()[0].text == text);
        CHECK(editor.documentToPuzzle().tileAt({ 2, 1, 1 }) == TileType::LecternEast);
    }
    testButtonsKeepLinksThroughStackingConversionAndSave();
    testButtonPlacementsKeepLinksThroughRotationStackingAndSave();
    testLeverPlacementsKeepLinksThroughConversionRotationAndSave();
    testPerPuzzleCameraEditingAndPersistence();
    testPerPuzzleLightingEditingAndPersistence();
    testSaveRefreshesLinkedMoodOnlyOnTheSavedPuzzle();
    testLockPlateEditor();
    testPistonsKeepWiresThroughRegionMoveRecolorAndLayerEdits();
    testPistonOverworldCompositionTranslatesSignalSources();
    testPortalColorGroups();
    testGroundSplatEditing();
    testGroundMaskMigrationPreservesActiveAndParkedDrafts();
    testLegacyGroundMaskMigrationPreservesDraftHistory();
    testCliffWallSplatAssignmentsSurviveEditingAndMove();
    testDocumentCommandsAndUndo();
    testColorGroupsBecomeExplicitLinks();
    testExplicitLinksBecomeColorGroupsOnLoad();
    testMovableObjectsJoinColorGroupsAndKeepLinksWhenMoved();
    testHeroesOfOneKindJoinAGroup();
    testElevatorStopsPersistAndFollowEditorCommands();
    testGateStartOpenIsAnUndoableGateSetting();
    testRedEmitterColorsGateWithoutChangingSignalWires();
    testMinecartRequiresStopAndPersistsRouteDirection();
    testMinecartGateStacksOnRailsAndSurvivesEditing();
    testUnitsAndMirrorsStackOnPlates();
    testUnitsGoUnderGrates();
    testGemsAndReceiversKeepStacksThroughEditingAndSaving();
    testPowerupsKeepFloorPlacementThroughEditingAndSaving();
    testCrumblingFloorBrushReplacesGroundAndKeepsRotation();
    testTileValidationAndMultipleHeroPlacement();
    testAddLayerBelowShiftsContentAndWaterAndIsUndoable();
    testNewLayerHasTheSizeOfTheBoard();
    testDeletingALayerKeepsTheSelectedFlag();
    testSaveLoadAndRuntimeMirror();
    testCharacterSelectionPersistsAndIsUndoable();
    testAtomicSaveFailuresPreserveCommittedFilesAndExposeMirrorStaleness();
    testSerializationFailurePreservesFilesDraftAndHistory();
    testUnplayablePuzzleSavePreservesFilesAndDraft();
    testSelectedPathIsSeparateFromTheLoadedDocument();
    testOpeningPuzzlesPreservesIndependentDraftsAndUndoHistory();
    testUndoAfterSaveKeepsTheRevertedBoardAsADraft();
    testPuzzleIdsAndDraftHistorySurviveProjectEdits();
    testStructuralChangesPublishSplatAndMusicAssociations();
    testUndoRestoresTheLoadedDocumentPath();
    testWaterLayerEditingPersistenceAndLayerRenumbering();
    testEditingAnImportedPuzzleMigratesItsOpenDrafts();
    testPuzzleDeleteAndRestoreKeepIdentity();
    testBrowserSnapshotsRefreshAfterProjectChanges();
    testBrowserSnapshotsBoundExternalRefresh();
    testUndoAfterNewEditDoesNotReplayAbandonedBranch();
    testResizePreservesOverlapAndUsesLayerFill();
    testResizeFromAnySideMovesEverythingWithItsCell();
    testResizeFromTheLeftKeepsGroundBlendsInPlace();
    testPaintingOutsideExpandsAndShiftsDocumentAtomically();
    testZoomStaysOnTheCellsItWasSetFor();
    testInvalidLoadLeavesDocumentUntouched();
    testAlternateBrowserRootDoesNotMirrorRuntime();
    testBrowserFiltersJunkAndRejectsForeignDirectories();
    testFailedPuzzleCreationPreservesSourceAndRuntimeTrees();
    testDecorationEditingPersistenceAndUndo();
    testDecorationTransformSessionCoalescesUndoAndCanCancel();
    testUnderwaterDecorationsSettleOnTheBed();
    testTileDecorationCatalogAndSurfacePlacement();
    testTileAndMeshDecorationBrushesStayIndependent();
    testFenceIsModularAcrossArbitraryWallLengths();
    testFenceRotationCornersAndOppositeEdgesFollowWallBevels();
    testFenceRejectsMissingOrHiddenWallSupportWithoutRerolling();
    testFenceJoinsSeparatelyPaintedEdgesAndRepairsMissingPosts();
    testFenceWallExtensionPreservesTheOriginalSpanAndSharesItsPost();
    testFenceConcaveWallSidesJoinThroughTheirExistingPosts();
    testRandomizeFencesChangesOnlyVariantsAsOneUndoStep();
    testGroundFencesShareTheirPostsAcrossTiles();
    testRandomTileDecorationPreviewMatchesEachPlacement();
    testRandomTileDecorationBrushChangesKeepPendingVariant();
    testMossAndLeavesBrushPlacementAndRoundTrip();
    testDecorationPlacementRequiresExplicitSelection();
    testDecorationPlacementHonorsLockedLayerAndPendingVariation();
    testDecorationLayerLockProtectsSelectionAndTransformBoundaries();
    testDecorationLayerContextChangesCommitActiveTransform();
    testSelectorEditingPreservesPuzzleIdentity();
    testMoveTileIsAtomicAndUndoable();
    testMovingTilesPastOriginPreservesAuthoredMetadata();
    testComposedOverworldDocumentsArePathAwareAndTransactional();
    testOverworldScreensCanSharePuzzleTargets();
    testOverworldPlayerTileMovesAcrossComponents();
    testStrokeIsOneUndoStepAndRedoReplaysIt();
    testRedoSurvivesDraftSwitchingAndFailedMoves();
    testEyedropperRecentTilesAndToolCycling();
    testPlayFromCursorMovesTheFirstHeroWithoutEditing();
    testSaveShortcutAndLayerStepping();
    testReloadFromDiskKeepsDraftsAndIgnoresOwnSaves();
    testReloadFromDiskAdoptsGroundMetadataOnlyEdits();
    testGroundPaintOrderingDoesNotReloadOrClearHistory();

    if (failures == 0) {
        std::cout << "PuzzleEditorTests: " << checks << " checks passed\n";
        return 0;
    }

    std::cerr << "PuzzleEditorTests: " << failures << " of " << checks << " checks failed\n";
    return 1;
}
