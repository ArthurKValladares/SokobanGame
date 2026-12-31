// Exercise the editor's actual ImGui buttons with mouse events. No native
// window or GPU is needed, and all editor files stay in a temporary project.
#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/AllocationTracker.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/DebugUi.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/PuzzleEditorDebugUi.hpp"
#include "engine/MoodLibrary.hpp"

#if SOKOBAN_ENABLE_DEBUG_UI
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using namespace sokoban;

class EditorPanel {
public:
    struct Widget {
        ImGuiID id = 0;
        ImGuiWindow* window = nullptr;
    };

    struct Icon {
        TileType tile;
        Widget widget;
    };

    explicit EditorPanel(PuzzleEditor::Tool tool = PuzzleEditor::Tool::Selectors,
        bool includeFencePosts = true)
        : previousContext_(ImGui::GetCurrentContext()),
          context_(ImGui::CreateContext()),
          manifest_(AssetManifest::parse(R"json({
            "format": 1,
            "textures": [
                { "name": "GroundGrass", "path": "grass.png" },
                { "name": "GroundRock", "path": "rock.png" },
                { "name": "InitialMask", "path": "initial-mask.png", "colorSpace": "linear" },
                { "name": "AddedMask", "path": "added-mask.png", "colorSpace": "linear" },
                { "name": "NewMask", "path": "new-mask.png", "colorSpace": "linear" }
            ],
            "models": [
                { "name": "Hero", "path": "hero.glb", "geometry": "skinned", "role": "player" }
            ],
            "animations": [
                { "name": "Idle", "path": "a.glb", "role": "player-idle" },
                { "name": "Move", "path": "a.glb", "role": "player-move" },
                { "name": "Push", "path": "a.glb", "role": "player-push" },
                { "name": "Death", "path": "a.glb", "role": "player-death" },
                { "name": "DeadIdle", "path": "a.glb", "role": "player-dead-idle" }
            ]
        })json"))
    {
        for (const auto& entry : TileDecorations::catalog) {
            if (manifest_.addModel({ .name = std::string(entry.model), .path = "decoration.glb" }).isCube()) {
                throw std::runtime_error("Could not initialize tile decoration UI fixture");
            }
        }
        for (const auto model : TileDecorations::fencePostModels) {
            if (!includeFencePosts) continue;
            if (manifest_.addModel({ .name = std::string(model), .path = "fence-post.glb" }).isCube()) {
                throw std::runtime_error("Could not initialize fence post UI fixture");
            }
        }
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = { 1600.0f, 6000.0f };
        io.DeltaTime = 1.0f / 60.0f;
        io.Fonts->Build();
        io.Fonts->SetTexID(1);

        std::filesystem::create_directories(project_.path() / "levels");
        editor.initialize(project_.path() / "levels", project_.path() / "runtime-levels", {});
        editor.newDocument(4, 3, false);
        editor.setTool(tool);
        if (!editor.addGroundSplat({
                .name = "Ground", .base = "GroundGrass", .detail = "GroundRock",
                .mask = "InitialMask", .color = { 0.2f, 0.8f, 0.3f } })) {
            throw std::runtime_error("Could not initialize splat UI fixture");
        }
        ui_.initialize(editor);
        callbacks_.tileThumbnail = [this](TileType tile) -> uint64_t {
            ImGuiWindow* window = ImGui::GetCurrentWindow();
            // The adapter requests the thumbnail inside the family's ID
            // scope, immediately before paintButton adds the tile ID.
            if (std::string_view(window->Name) == "Editor regression" && window->IDStack.Size >= 3) {
                paletteScope_ = window->IDStack[window->IDStack.Size - 2];
            }
            ImGui::PushID(static_cast<int>(tile));
            const ImGuiID id = ImGui::GetID("##paint_tile");
            ImGui::PopID();
            icons_.push_back({ tile, { id, window } });
            return 0;
        };
        callbacks_.assetManifest = [this]() -> const AssetManifest& { return manifest_; };
        callbacks_.resumeCampaign = [this] {
            ++resumeCampaignCalls;
            editor.setPlayingDraft(false);
            editor.setEditingDocument(false);
        };
        callbacks_.prepareGroundBlendMask = [this](std::string_view name) -> std::optional<std::string> {
            ++prepareMaskCalls;
            preparedMask = name;
            return "NewMask";
        };
        callbacks_.createGroundSplatMap = [this] {
            ++addCalls;
            if (!editor.addGroundSplat({
                    .name = "Ground 2", .base = "GroundRock", .detail = "GroundGrass",
                    .mask = "AddedMask", .color = { 0.8f, 0.2f, 0.3f } })) {
                return false;
            }
            painter.close();
            editor.setGroundAssignmentPainting(true);
            return true;
        };
        callbacks_.openGroundPainting = [this] {
            ++paintCalls;
            return openSelectedMask();
        };
        callbacks_.createGroundBlendMask = [this] {
            ++newMaskCalls;
            const auto* selected = editor.selectedGroundSplat();
            if (!selected) return false;
            const auto index = static_cast<std::size_t>(selected - editor.groundSplats().data());
            auto edited = *selected;
            edited.mask = "NewMask";
            if (!editor.updateGroundSplat(index, edited)) return false;
            return openSelectedMask();
        };
        // Tab selection and first-window sizing settle on the following frame.
        (void)frame();
        (void)frame();
    }

    ~EditorPanel()
    {
        ImGui::DestroyContext(context_);
        ImGui::SetCurrentContext(previousContext_);
    }

    struct Frame {
        std::string text;
        std::optional<ImVec2> buttonCenter;
        std::vector<Icon> icons;
    };

    Frame frame(const char* locateButton = nullptr, std::optional<Widget> widget = std::nullopt)
    {
        ImGui::SetCurrentContext(context_);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({ 0, 0 }, ImGuiCond_Always);
        ImGui::SetNextWindowSize({ 1500, 5900 }, ImGuiCond_Always);
        ImGui::Begin("Editor regression", nullptr,
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove);
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        ImGuiWindow* targetWindow = widget ? widget->window : window;
        const ImGuiID buttonId = widget ? widget->id : locateButton ? ImGui::GetID(locateButton) : 0;
        if (buttonId != 0) {
            // Navigation records the real item bounds by ID, so tests need no
            // hard-coded pixel positions or special production-side hooks.
            context_->NavWindow = targetWindow;
            ImGui::SetNavID(buttonId, ImGuiNavLayer_Main,
                targetWindow->NavRootFocusScopeId, ImRect());
            context_->NavIdIsAlive = false;
        }
        icons_.clear();
        // Respect collapsed sections while recording their visible text.
        ImGui::LogToBuffer(0);
        allocationTracker::beginFrame(static_cast<std::uint64_t>(ImGui::GetFrameCount()));
        ui_.draw(editor, overworld_, painter, bindings_, callbacks_, {}, &moodLibrary_, defaultPalette);
        allocationTracker::endFrame();
        Frame result { .text = context_->LogBuffer.c_str(), .icons = icons_ };
        if (buttonId != 0 && context_->NavId == buttonId && context_->NavIdIsAlive) {
            const ImRect rect = ImGui::WindowRectRelToAbs(targetWindow,
                targetWindow->NavRectRel[ImGuiNavLayer_Main]);
            result.buttonCenter = rect.GetCenter();
        }
        ImGui::LogFinish();
        ImGui::End();
        ImGui::Render();
        return result;
    }

    void click(const char* label)
    {
        const auto located = frame(label);
        const std::string_view text(label);
        const auto visibleLabel = text.substr(0, text.find("##"));
        if (!located.buttonCenter || located.text.find(visibleLabel) == std::string::npos) {
            throw std::runtime_error(std::string("Missing editor button: ") + label);
        }
        clickAt(*located.buttonCenter);
    }

    void clickPaletteControl(const char* label)
    {
        (void)frame();
        ImGuiWindow* window = ImGui::FindWindowByName("Editor regression");
        const auto located = frame(nullptr, Widget { ImHashStr(label, 0, paletteScope_), window });
        const std::string_view text(label);
        const auto visibleLabel = text.substr(0, text.find("##"));
        if (!located.buttonCenter || located.text.find(visibleLabel) == std::string::npos) {
            throw std::runtime_error(std::string("Missing palette control: ") + label);
        }
        clickAt(*located.buttonCenter);
    }

    void chooseComboItem(const char* combo, const char* item)
    {
        click(combo);
        chooseOpenComboItem(item);
    }

    void chooseOpenComboItem(const char* item)
    {
        (void)frame();
        ImGuiWindow* popup = ImGui::FindWindowByName("##Combo_00");
        if (!popup || !popup->Active) throw std::runtime_error("Missing combo popup");
        const auto located = frame(nullptr, Widget { popup->GetID(item), popup });
        if (!located.buttonCenter) throw std::runtime_error("Missing combo choice");
        clickAt(*located.buttonCenter);
    }

    void chooseSavedMood(std::size_t index)
    {
        click("Mood");
        (void)frame();
        ImGuiWindow* popup = ImGui::FindWindowByName("##Combo_00");
        if (!popup || !popup->Active) throw std::runtime_error("Missing mood combo");
        const ImGuiID scope = popup->GetID(&moodLibrary_.entries().at(index));
        const auto located = frame(nullptr, Widget { ImHashStr("##libraryMood", 0, scope), popup });
        if (!located.buttonCenter) throw std::runtime_error("Missing saved mood menu entry");
        clickAt(*located.buttonCenter);
    }

    void typeText(const char* text)
    {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        (void)frame();
    }

    void increaseRedChannel(const char* colorLabel)
    {
        ImGuiWindow* window = ImGui::FindWindowByName("Editor regression");
        const ImGuiID red = ImHashStr("##X", 0, window->GetID(colorLabel));
        const auto located = frame(nullptr, Widget { red, window });
        if (!located.buttonCenter) throw std::runtime_error(std::string("Missing color editor: ") + colorLabel);
        auto& io = ImGui::GetIO();
        const ImVec2 center = *located.buttonCenter;
        io.AddMousePosEvent(center.x, center.y);
        (void)frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        (void)frame();
        io.AddMousePosEvent(center.x + 64.0f, center.y);
        (void)frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        (void)frame();
    }

    std::optional<BoardLighting> lightingPreview() const { return ui_.lightingPreview(editor); }
    const MoodLibrary& moodLibrary() const { return moodLibrary_; }

    void clickToolTab(const char* label)
    {
        (void)frame();
        ImGuiWindow* window = ImGui::FindWindowByName("Editor regression");
        const ImGuiID tabBar = ImHashStr("PuzzleEditorToolTabs", 0, window->ID);
        const auto located = frame(nullptr, Widget { ImHashStr(label, 0, tabBar), window });
        if (!located.buttonCenter) throw std::runtime_error(std::string("Missing tool tab: ") + label);
        clickAt(*located.buttonCenter);
        (void)frame();
    }

    void clickToolControl(const char* label)
    {
        (void)frame();
        ImGuiWindow* window = ImGui::FindWindowByName("Editor regression");
        const ImGuiID tabBar = ImHashStr("PuzzleEditorToolTabs", 0, window->ID);
        const ImGuiID tab = ImHashStr("Tile Decorations", 0, tabBar);
        const auto located = frame(nullptr, Widget { ImHashStr(label, 0, tab), window });
        if (!located.buttonCenter || located.text.find(label) == std::string::npos) {
            throw std::runtime_error(std::string("Missing tile decoration control: ") + label);
        }
        clickAt(*located.buttonCenter);
    }

    void clickPlacedDecoration(std::size_t index)
    {
        (void)frame();
        ImGuiWindow* parent = ImGui::FindWindowByName("Editor regression");
        const ImGuiID tabBar = ImHashStr("PuzzleEditorToolTabs", 0, parent->ID);
        const char* tabName = editor.tool() == PuzzleEditor::Tool::TileDecorations
            ? "Tile Decorations" : "Mesh Decorations";
        const ImGuiID tab = ImHashStr(tabName, 0, tabBar);
        const ImGuiID child = ImHashStr("##placed_decorations", 0, tab);
        ImGuiWindow* list = nullptr;
        for (ImGuiWindow* window : context_->Windows) {
            if (window->Active && window->ParentWindow == parent && window->ChildId == child) {
                list = window;
                break;
            }
        }
        if (!list) throw std::runtime_error("Missing placed decoration list");
        const std::string label = std::to_string(index + 1) + ": " + editor.decorations().at(index).model;
        const auto located = frame(nullptr, Widget { ImHashStr(label.c_str(), 0, list->ID), list });
        if (!located.buttonCenter) throw std::runtime_error("Missing placed decoration item");
        clickAt(*located.buttonCenter);
    }

    void clickIcon(TileType tile, bool inPopup = false)
    {
        const auto visible = frame();
        const auto found = std::ranges::find_if(visible.icons, [&](const Icon& icon) {
            const bool popup = (icon.widget.window->Flags & ImGuiWindowFlags_Popup) != 0;
            return icon.tile == tile && popup == inPopup;
        });
        if (found == visible.icons.end()) throw std::runtime_error("Missing palette icon");
        const auto located = frame(nullptr, found->widget);
        if (!located.buttonCenter) throw std::runtime_error("Palette icon has no clickable bounds");
        clickAt(*located.buttonCenter);
    }

    void clickAt(ImVec2 center)
    {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(center.x, center.y);
        (void)frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        (void)frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        (void)frame();
    }

    bool shows(std::string_view label)
    {
        return frame().text.find(label) != std::string::npos;
    }

    RenderTexture maskTexture(std::string_view name) const
    {
        return manifest_.findTextureIdByName(name);
    }

    PuzzleEditor editor;
    LightingPalette defaultPalette;
    SplatPainter painter;
    int resumeCampaignCalls = 0;
    int addCalls = 0;
    int paintCalls = 0;
    int newMaskCalls = 0;
    int prepareMaskCalls = 0;
    std::string preparedMask;

private:
    bool openSelectedMask()
    {
        const auto* selected = editor.selectedGroundSplat();
        if (!selected) return false;
        editor.setGroundAssignmentPainting(false);
        editor.showGroundAssignmentColors() = false;
        return painter.open({
            .documentPath = project_.path() / "levels" / "level0" / "screen0.scr",
            .boardTilesWide = editor.documentWidth(),
            .boardTilesHigh = editor.documentHeight(),
            .sourceAssetRoot = project_.path() / "assets",
            .textureName = selected->mask,
        }, manifest_);
    }

    ImGuiContext* previousContext_;
    ImGuiContext* context_;
    ScopedTestDirectory project_ { "splat-ui-regression" };
    MoodLibrary moodLibrary_ { project_.path() / "moods.json" };
    AssetManifest manifest_;
    OverworldMapEditor overworld_;
    PuzzleEditorDebugUi ui_;
    InputBindings bindings_ = defaultInputBindings();
    PuzzleEditorDebugUi::Callbacks callbacks_;
    std::vector<Icon> icons_;
    ImGuiID paletteScope_ = 0;
};

void steadyFramesTakeNoMemory()
{
    allocationTracker::setWarmup(0);
    for (const auto tool : { PuzzleEditor::Tool::Tiles, PuzzleEditor::Tool::Decorations,
             PuzzleEditor::Tool::TileDecorations, PuzzleEditor::Tool::Selectors }) {
        EditorPanel panel(PuzzleEditor::Tool::Tiles);
        int x = 0;
        for (const TileType tile : { TileType::PressurePlate, TileType::Gate, TileType::LecternSouth,
                 TileType::LockPlate, TileType::PistonNorth, TileType::Elevator }) {
            panel.editor.setSelectedTile(tile);
            CHECK(panel.editor.paintCell({ x % 4, x / 4, 0 }));
            ++x;
        }
        panel.editor.setTool(tool);
        allocationTracker::reset();
        for (int i = 0; i < 4; ++i) (void)panel.frame();
        CHECK(allocationTracker::totals().count > 0); // or nothing is counted at all
        // Twice a second the editor looks for changed files, which does take
        // memory, so the frames are judged by the best of them.
        auto fewest = std::numeric_limits<std::uint64_t>::max();
        for (int i = 0; i < 8 && fewest > 0; ++i) {
            allocationTracker::reset();
            (void)panel.frame();
            fewest = std::min<std::uint64_t>(fewest, allocationTracker::totals().count);
        }
        CHECK(fewest == 0);
        if (fewest != 0) allocationTracker::writeReport(stdout);
    }
}

void resumeCampaignIsAvailableFromEditorAndDraft()
{
    TEST("resumeCampaignIsAvailableFromEditorAndDraft");
    EditorPanel panel;
    panel.editor.setEditingDocument(true);
    panel.click("Resume Campaign");
    CHECK(panel.resumeCampaignCalls == 1);
    CHECK(!panel.shows("Resume Campaign"));

    panel.editor.setPlayingDraft(true);
    panel.click("Resume Campaign");
    CHECK(panel.resumeCampaignCalls == 2);
    CHECK(!panel.shows("Resume Campaign"));
}

void boardLightingControlsEditTheDraft()
{
    TEST("boardLightingControlsEditTheDraft");
    EditorPanel panel;
    panel.editor.setEditingDocument(false);
    panel.click("Lighting");
    CHECK(!panel.editor.lighting());
    panel.chooseComboItem("Mood", "Moonlight");
    const BoardLighting moonlight { .mood = LightingMood::Moonlight };
    CHECK(panel.editor.lighting() == moonlight);
    CHECK(panel.editor.editingDocument());

    panel.click("Sun Azimuth");
    const auto turned = panel.editor.lighting();
    CHECK(turned && turned->sunAzimuthDegrees != moonlight.sunAzimuthDegrees);
    CHECK(turned && turned->mood == moonlight.mood);
    CHECK(panel.editor.tryUndoEdit());
    CHECK(panel.editor.lighting() == moonlight);

    panel.click("Sun Tilt");
    const auto tilted = panel.editor.lighting();
    CHECK(tilted && tilted->sunTiltDegrees != moonlight.sunTiltDegrees);
    panel.click("Reset Lighting to Default");
    CHECK(!panel.editor.lighting());
    CHECK(panel.editor.tryUndoEdit());
    CHECK(panel.editor.lighting() == tilted);
}

void customMoodPreviewSaveReuseAndCancel()
{
    TEST("customMoodPreviewSaveReuseAndCancel");
    EditorPanel panel;
    panel.defaultPalette.sunIntensity = 0.75f;
    panel.click("Lighting");
    panel.click("Customize Mood");
    CHECK(panel.lightingPreview()->palette() == panel.defaultPalette);
    panel.chooseComboItem("Start From", "Golden hour");
    CHECK(panel.lightingPreview()->palette() == paletteFor(LightingMood::GoldenHour));
    CHECK(panel.lightingPreview()->palette().skyTint.x > 1.0f);
    panel.click("Sun Intensity");
    CHECK(panel.lightingPreview()->palette().sunIntensity != paletteFor(LightingMood::GoldenHour).sunIntensity);
    panel.click("Ground Fog");
    CHECK(panel.lightingPreview()->palette().groundFog != paletteFor(LightingMood::GoldenHour).groundFog);
    CHECK(!panel.editor.lighting());
    panel.click("Cancel Mood Edits");
    CHECK(!panel.lightingPreview());
    CHECK(!panel.editor.lighting());
    CHECK(panel.moodLibrary().entries().empty());

    panel.click("Customize Mood");
    panel.chooseComboItem("Start From", "Moonlight");
    panel.click("Ambient Intensity");
    panel.click("Ground Fog");
    const auto beforeColor = panel.lightingPreview()->palette();
    panel.increaseRedChannel("Ground Fog Color");
    const LightingPalette edited = panel.lightingPreview()->palette();
    CHECK(edited.groundFogColor.x > beforeColor.groundFogColor.x);
    CHECK(edited.atmosphereColor == beforeColor.atmosphereColor);
    CHECK(edited.groundFog == beforeColor.groundFog);
    CHECK(edited.groundFog != paletteFor(LightingMood::Moonlight).groundFog);
    panel.click("Mood Name");
    panel.typeText("Blue ##mist");
    panel.click("Save & Apply Mood");
    const NamedLightingMood expected { "Blue ##mist", edited };
    CHECK(!panel.lightingPreview());
    CHECK(panel.editor.lighting() && panel.editor.lighting()->customMood == expected);
    CHECK(panel.moodLibrary().entries() == std::vector<NamedLightingMood> { expected });
    CHECK(panel.shows("Blue ##mist"));
    CHECK(panel.editor.tryUndoEdit());
    CHECK(!panel.editor.lighting());
    panel.chooseSavedMood(0);
    CHECK(panel.editor.lighting() && panel.editor.lighting()->customMood == expected);
    panel.click("Customize Mood");
    panel.chooseComboItem("Start From", "Overcast");
    panel.click("Update & Apply Mood");
    CHECK(panel.moodLibrary().entries().size() == 1);
    CHECK(panel.moodLibrary().entries().front().palette == paletteFor(LightingMood::Overcast));
    panel.click("Customize Mood");
    CHECK(panel.lightingPreview()->palette() == paletteFor(LightingMood::Overcast));
    panel.chooseComboItem("Start From", "Daylight");
    panel.click("Cancel Mood Edits");
    panel.chooseSavedMood(0);
    // Updating the shared palette and reselecting the current link do not add
    // local history. Undo goes back to the previous board lighting.
    CHECK(panel.editor.tryUndoEdit());
    CHECK(!panel.editor.lighting());
    panel.chooseSavedMood(0);
    panel.click("Customize Mood");
    panel.editor.newDocument(3, 3, false);
    CHECK(!panel.lightingPreview());
    CHECK(!panel.shows("Cancel Mood Edits"));
    CHECK(!panel.editor.lighting());
}

void addSplatKeepsMaskPaintingAvailable()
{
    TEST("addSplatKeepsMaskPaintingAvailable");
    EditorPanel panel;
    CHECK(panel.shows("Paint Blend Mask"));
    panel.click("Add Splat Map");
    CHECK(panel.addCalls == 1);
    CHECK(panel.editor.groundSplats().size() == 2);
    CHECK(panel.editor.selectedGroundSplat()->name == "Ground 2");
    CHECK(panel.editor.groundAssignmentPainting());
    CHECK(panel.shows("Paint Blend Mask"));
    panel.click("Paint Blend Mask");
    CHECK(panel.paintCalls == 1);
    CHECK(!panel.editor.groundAssignmentPainting());
    CHECK(panel.painter.active());
    CHECK(panel.painter.texture() == panel.maskTexture("AddedMask"));
    CHECK(panel.shows("Stop Painting"));
    CHECK(panel.shows("Save Map"));

    // Assignment painting can also be re-entered independently of Add.
    panel.click("Paint Tile Assignments");
    CHECK(panel.editor.groundAssignmentPainting());
    CHECK(!panel.painter.active());
    CHECK(panel.shows("Paint Blend Mask"));
    panel.click("Paint Blend Mask");
    CHECK(panel.paintCalls == 2);
    CHECK(!panel.editor.groundAssignmentPainting());
    CHECK(panel.painter.active());
}

void brushSelectsEveryRgbaTextureLayer()
{
    TEST("brushSelectsEveryRgbaTextureLayer");
    EditorPanel panel;
    CHECK(panel.shows("Texture 0 (R)"));
    CHECK(panel.shows("Texture 1 (G)"));
    CHECK(panel.shows("Texture 2 (B)"));
    CHECK(panel.shows("Texture 3 (A)"));
    panel.click("Paint Blend Mask");
    panel.click("Texture 0 (R)##brush");
    CHECK(panel.painter.brush().color == SplatCanvas::BrushColor::Layer0);
    panel.click("Texture 1 (G)##brush");
    CHECK(panel.painter.brush().color == SplatCanvas::BrushColor::Layer1);
    panel.click("Texture 2 (B)##brush");
    CHECK(panel.painter.brush().color == SplatCanvas::BrushColor::Layer2);
    panel.click("Texture 3 (A)##brush");
    CHECK(panel.painter.brush().color == SplatCanvas::BrushColor::Layer3);
    CHECK(panel.painter.active());
}

void selectingCustomMaskUsesPreparedCopy()
{
    TEST("selectingCustomMaskUsesPreparedCopy");
    EditorPanel panel;
    panel.chooseComboItem("Blend Mask", "AddedMask");
    CHECK(panel.prepareMaskCalls == 1);
    CHECK(panel.preparedMask == "AddedMask");
    CHECK(panel.editor.selectedGroundSplat()->mask == "NewMask");
    CHECK(!panel.painter.active());
}

void newMaskActionUsesSelectedSplat()
{
    TEST("newMaskActionUsesSelectedSplat");
    EditorPanel panel;
    panel.click("Add Splat Map");
    CHECK(panel.editor.groundAssignmentPainting());
    CHECK(panel.shows("New Blend Mask"));
    panel.click("New Blend Mask");
    CHECK(panel.newMaskCalls == 1);
    CHECK(panel.editor.groundSplats().size() == 2);
    CHECK(panel.editor.groundSplats()[0].mask == "InitialMask");
    CHECK(panel.editor.selectedGroundSplat()->mask == "NewMask");
    CHECK(!panel.editor.groundAssignmentPainting());
    CHECK(panel.painter.active());
    CHECK(panel.painter.texture() == panel.maskTexture("NewMask"));
    CHECK(panel.shows("Stop Painting"));
}

bool iconIsInPopup(const EditorPanel::Icon& icon)
{
    return (icon.widget.window->Flags & ImGuiWindowFlags_Popup) != 0;
}

void terrainSectionCollapsesWithWallsAndFences()
{
    TEST("terrainSectionCollapsesWithWallsAndFences");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    const auto expanded = panel.frame();
    const auto terrainIconCount = [](const EditorPanel::Frame& frame) {
        return std::ranges::count_if(frame.icons, [](const EditorPanel::Icon& icon) {
            return !iconIsInPopup(icon) && editorTilePalette::isTerrain(icon.tile);
        });
    };
    CHECK(terrainIconCount(expanded) == 15);
    panel.clickIcon(TileType::CrumblingFloor);
    CHECK(panel.editor.selectedTile() == TileType::CrumblingFloor);
    CHECK(panel.shows("The floor breaks when a hero, enemy, or object moves off it."));
    CHECK(panel.shows("A hero who pushes a rock off can fall through."));
    panel.clickIcon(TileType::FenceNorth);
    CHECK(panel.editor.selectedTile() == TileType::FenceNorth);
    CHECK(panel.shows("Each fence blocks movement in both directions."));
    CHECK(expanded.text.find("Terrain") < expanded.text.find("Randomize Ground"));
    CHECK(expanded.text.find("Randomize Ground") < expanded.text.find("Randomize Walls"));
    CHECK(expanded.text.find("Miscellaneous") != std::string::npos);
    CHECK(expanded.text.find("Randomize Walls") < expanded.text.find("Miscellaneous"));
    panel.clickPaletteControl("Terrain");
    const auto collapsed = panel.frame();
    CHECK(terrainIconCount(collapsed) == 0);
    CHECK(collapsed.text.find("Randomize Ground") == std::string::npos);
    CHECK(collapsed.text.find("Randomize Walls") == std::string::npos);
    CHECK(panel.shows("Paint Blend Mask"));
    panel.clickPaletteControl("Terrain");
    panel.clickIcon(TileType::Wall);
    const auto quarryPicker = panel.frame();
    CHECK(static_cast<std::size_t>(std::ranges::count_if(quarryPicker.icons, [](const EditorPanel::Icon& icon) {
        return iconIsInPopup(icon) && tileTypeIsWall(icon.tile) && !tileTypeIsCliffWall(icon.tile);
    })) == wallStoneVariantCount);
    panel.clickIcon(TileType::WallStone08, true);
    CHECK(panel.editor.selectedTile() == TileType::WallStone08);
    CHECK(terrainIconCount(panel.frame()) == 15);
}

void roundRockBrushAppearsInRocksAndExplainsWaterBehavior()
{
    TEST("roundRockBrushAppearsInRocksAndExplainsWaterBehavior");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    const auto frame = panel.frame();
    CHECK(std::ranges::count_if(frame.icons, [](const EditorPanel::Icon& icon) {
        return !iconIsInPopup(icon) && icon.tile == TileType::RoundRock;
    }) == 1);
    const auto rock = std::ranges::find_if(frame.icons, [](const auto& icon) {
        return !iconIsInPopup(icon) && icon.tile == TileType::Rock;
    });
    const auto roundRock = std::ranges::find_if(frame.icons, [](const auto& icon) {
        return !iconIsInPopup(icon) && icon.tile == TileType::RoundRock;
    });
    CHECK(rock != frame.icons.end() && roundRock != frame.icons.end());
    if (rock != frame.icons.end() && roundRock != frame.icons.end()) {
        CHECK(roundRock - rock == 1);
    }
    CHECK(frame.text.find("Round Rock") == std::string::npos);
    panel.clickIcon(TileType::RoundRock);
    CHECK(panel.editor.selectedTile() == TileType::RoundRock);
    CHECK(panel.editor.tool() == PuzzleEditor::Tool::Tiles);
    CHECK(panel.shows("Round rocks push like ordinary rocks on land."));
    CHECK(std::ranges::none_of(panel.frame().icons, iconIsInPopup));
}

void gemsAndReceiversHaveSelectableBrushesAndExplainBeamPower()
{
    TEST("gemsAndReceiversHaveSelectableBrushesAndExplainBeamPower");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    const auto frame = panel.frame();
    for (const auto tile : { TileType::Gem, TileType::GemReceiver }) {
        CHECK(std::ranges::count_if(frame.icons, [&](const EditorPanel::Icon& icon) {
            return !iconIsInPopup(icon) && icon.tile == tile;
        }) == 1);
    }
    panel.clickIcon(TileType::Gem);
    CHECK(panel.editor.selectedTile() == TileType::Gem);
    CHECK(panel.shows("Gems are pushable, non-organic objects."));
    panel.clickIcon(TileType::GemReceiver);
    CHECK(panel.editor.selectedTile() == TileType::GemReceiver);
    CHECK(panel.shows("Every gem receiver must contain a gem for beams to turn on."));
    CHECK(std::ranges::none_of(panel.frame().icons, iconIsInPopup));
}

void coveredElevatorOffersOneOtherStop()
{
    TEST("coveredElevatorOffersOneOtherStop");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    panel.editor.addLayerAbove();
    panel.editor.addLayerAbove();
    panel.clickIcon(TileType::Elevator);
    CHECK(panel.editor.selectedTile() == TileType::Elevator);
    CHECK(panel.editor.setCell({ 1, 1, 1 }, TileType::Elevator));
    CHECK(panel.editor.setCell({ 1, 1, 1 }, TileType::Rock));
    CHECK(panel.shows("Stand on it and use Activate"));
    CHECK(panel.shows("Starting layer: 1"));
    CHECK(panel.editor.elevators().size() == 1);
    if (panel.editor.elevators().empty()) return;
    const auto initial = panel.editor.elevators().front().levels;
    panel.clickPaletteControl("Other Stop");
    panel.chooseOpenComboItem("3");
    CHECK(panel.editor.elevators().front().levels == (std::vector<int>{ 1, 3 }));
    CHECK(panel.editor.tryUndoEdit());
    CHECK(panel.editor.elevators().front().levels == initial);
}

void waterTilesSectionOffersLilyPadsAndDirectionalStreams()
{
    TEST("waterTilesSectionOffersLilyPadsAndDirectionalStreams");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    const auto waterIconCount = [](const EditorPanel::Frame& frame) {
        return std::ranges::count_if(frame.icons, [](const EditorPanel::Icon& icon) {
            return !iconIsInPopup(icon) &&
                (icon.tile == TileType::LilyPad || tileTypeIsWaterStream(icon.tile));
        });
    };
    const auto expanded = panel.frame();
    CHECK(expanded.text.find("Water Tiles") != std::string::npos);
    CHECK(expanded.text.find("Place only on water.") != std::string::npos);
    CHECK(waterIconCount(expanded) == 2);

    panel.clickIcon(TileType::LilyPad);
    CHECK(panel.editor.selectedTile() == TileType::LilyPad);
    CHECK(panel.editor.tool() == PuzzleEditor::Tool::Tiles);
    CHECK(panel.shows("Lily pads can be placed only on water."));
    CHECK(std::ranges::none_of(panel.frame().icons, iconIsInPopup));

    panel.clickIcon(TileType::StreamUp);
    CHECK(panel.editor.selectedTile() == TileType::StreamUp);
    CHECK(panel.editor.tool() == PuzzleEditor::Tool::Tiles);
    CHECK(panel.shows("Water streams can be placed only on water."));
    for (int turn = 1; turn <= 4; ++turn) {
        panel.clickPaletteControl("Rotate");
        const auto expected = rotateTileType(TileType::StreamUp, turn);
        CHECK(panel.editor.selectedTile() == expected);
        const auto rotated = panel.frame();
        CHECK(waterIconCount(rotated) == 2);
        CHECK(std::ranges::none_of(rotated.icons, iconIsInPopup));
        CHECK(std::ranges::count_if(rotated.icons, [](const EditorPanel::Icon& icon) {
            return tileTypeIsWaterStream(icon.tile);
        }) == 1);
        panel.clickIcon(expected);
        CHECK(panel.editor.selectedTile() == expected);
    }

    // Collapsing this section hides both water brushes without affecting the
    // terrain or Miscellaneous section, and catches duplicate brush entries.
    panel.clickPaletteControl("Water Tiles");
    const auto collapsed = panel.frame();
    CHECK(waterIconCount(collapsed) == 0);
    CHECK(std::ranges::any_of(collapsed.icons, [](const EditorPanel::Icon& icon) {
        return !iconIsInPopup(icon) && icon.tile == TileType::Ground;
    }));
    CHECK(std::ranges::any_of(collapsed.icons, [](const EditorPanel::Icon& icon) {
        return !iconIsInPopup(icon) && icon.tile == TileType::Wall;
    }));
    panel.clickPaletteControl("Water Tiles");
    CHECK(waterIconCount(panel.frame()) == 2);
    CHECK(panel.editor.selectedTile() == TileType::StreamUp);
}

void terrainPickersKeepEveryStyleAndRecentBrushes()
{
    TEST("terrainPickersKeepEveryStyleAndRecentBrushes");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    for (const TileType family : { TileType::Ground, TileType::CliffWall }) {
        const auto* group = editorTilePalette::groupFor(family);
        CHECK(group != nullptr);
        if (!group) continue;
        const bool ground = family == TileType::Ground;
        CHECK(group->variants().size() == (ground ? groundRockVariantCount : cliffWallVariantCount));
        for (const TileType variant : group->variants()) {
            const auto selected = panel.editor.selectedTile();
            const auto displayed = group->contains(selected) ? selected : family;
            panel.clickIcon(displayed);
            const auto picker = panel.frame();
            CHECK(static_cast<std::size_t>(std::ranges::count_if(picker.icons, [&](const EditorPanel::Icon& icon) {
                return iconIsInPopup(icon) && group->contains(icon.tile);
            })) == group->variants().size());
            panel.clickIcon(variant, true);
            CHECK(panel.editor.selectedTile() == variant);
            CHECK(panel.editor.tool() == PuzzleEditor::Tool::Tiles);
            CHECK(std::ranges::find(panel.editor.recentTiles(), variant) != panel.editor.recentTiles().end());
        }
    }
    panel.clickPaletteControl("Terrain");
    panel.editor.setSelectedTile(TileType::WallStone03);
    const auto& recent = panel.editor.recentTiles();
    const auto groundRecent = std::ranges::find(recent, TileType::GroundRock10);
    CHECK(groundRecent != recent.end());
    if (groundRecent != recent.end()) {
        const auto slot = static_cast<std::size_t>(groundRecent - recent.begin());
        const std::string label = std::to_string(slot + 1) + " " +
            std::string(tileTypeName(*groundRecent)) + "##recent" + std::to_string(slot);
        panel.clickPaletteControl(label.c_str());
        CHECK(panel.editor.selectedTile() == TileType::GroundRock10);
    }
    CHECK(panel.editor.setCell({ 0, 0, 1 }, TileType::Air));
    CHECK(panel.editor.setCell({ 0, 0, 0 }, TileType::GroundRock09));
    CHECK(panel.editor.pickTile({ 0, 0, 0 }) == TileType::GroundRock09);
    CHECK(panel.editor.selectedTile() == TileType::GroundRock09);
    CHECK(!panel.shows("Randomize Ground"));
    panel.clickPaletteControl("Terrain");
    CHECK(std::ranges::any_of(panel.frame().icons, [](const EditorPanel::Icon& icon) {
        return !iconIsInPopup(icon) && icon.tile == TileType::GroundRock09;
    }));
}

void directionalFamiliesUseOneBrushAndRotateWithoutPickers()
{
    TEST("directionalFamiliesUseOneBrushAndRotateWithoutPickers");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    std::size_t families = 0;
    bool rotatedOrangeEmitter = false;
    bool rotatedPinkEmitter = false;
    bool rotatedBlueEmitter = false;
    bool rotatedYellowEmitter = false;
    bool rotatedRedEmitter = false;
    for (const auto& group : editorTilePalette::groups) {
        if (!group.rotationOnly) continue;
        ++families;
        rotatedOrangeEmitter |= group.contains(TileType::BeamEmitterOrangeNorth);
        rotatedPinkEmitter |= group.contains(TileType::BeamEmitterPinkNorth);
        rotatedBlueEmitter |= group.contains(TileType::BeamEmitterBlueNorth);
        rotatedYellowEmitter |= group.contains(TileType::BeamEmitterYellowNorth);
        rotatedRedEmitter |= group.contains(TileType::BeamEmitterRedNorth);
        panel.editor.setSelectedTile(TileType::Ground);
        panel.clickIcon(group.tiles.front());
        CHECK(panel.editor.selectedTile() == group.tiles.front());
        for (int turn = 1; turn <= 4; ++turn) {
            panel.clickPaletteControl("Rotate");
            const auto expected = rotateTileType(group.tiles.front(), turn);
            CHECK(panel.editor.selectedTile() == expected);
            const auto displayed = panel.frame();
            CHECK(std::ranges::none_of(displayed.icons, iconIsInPopup));
            CHECK(std::ranges::count_if(displayed.icons, [&](const EditorPanel::Icon& icon) {
                return group.contains(icon.tile);
            }) == 1);
            CHECK(std::ranges::any_of(displayed.icons, [&](const EditorPanel::Icon& icon) {
                return icon.tile == expected;
            }));
            // The name the editor shows, which for the two kinds of mirror
            // is not the name they are stored under.
            CHECK(displayed.text.find(tileTypeDisplayName(expected)) != std::string::npos);
            // A rotated brush still selects the same family and opens no menu.
            panel.clickIcon(expected);
            CHECK(panel.editor.selectedTile() == expected);
            CHECK(std::ranges::none_of(panel.frame().icons, iconIsInPopup));
        }
    }
    CHECK(families == 32);
    CHECK(rotatedOrangeEmitter);
    CHECK(rotatedPinkEmitter);
    CHECK(rotatedBlueEmitter);
    CHECK(rotatedYellowEmitter);
    CHECK(rotatedRedEmitter);
    CHECK(panel.shows("A lever stays on or off until activated again."));
}

void rotateControlKeepsArtAndBehaviorVariants()
{
    TEST("rotateControlKeepsArtAndBehaviorVariants");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    for (const auto tile : { TileType::GroundRock09, TileType::WallStone03,
             TileType::CliffWall02, TileType::WardrobeBard,
             TileType::RotatorCounterClockwise }) {
        panel.editor.setSelectedTile(tile);
        // A wardrobe leads one way or the other.
        const uint32_t turns = tileTypeIsWardrobe(tile) ? 2 : 4;
        for (uint32_t turn = 1; turn <= 4; ++turn) {
            panel.clickPaletteControl("Rotate");
            CHECK(panel.editor.selectedTile() == tile);
            CHECK(panel.editor.selectedTileQuarterTurns() == turn % turns);
            CHECK(panel.shows("Rotation: " + std::to_string((turn % turns) * 90U) + " degrees"));
        }
        const auto* group = editorTilePalette::groupFor(tile);
        CHECK(group && !group->rotationOnly);
        panel.clickIcon(tile);
        CHECK(std::ranges::any_of(panel.frame().icons, iconIsInPopup));
        panel.clickIcon(tile, true);
    }
}

void terrainRandomizeButtonsKeepAssignmentsAndUndo()
{
    TEST("terrainRandomizeButtonsKeepAssignmentsAndUndo");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    panel.editor.resizeDocument(20, 6, false);
    for (int x = 0; x < 20; ++x) {
        CHECK(panel.editor.setCell({ x, 0, 0 }, TileType::GroundRock03));
        CHECK(panel.editor.setCell({ x, 1, 0 }, TileType::CliffWall02));
        CHECK(panel.editor.setCell({ x, 2, 0 }, TileType::WallStone03));
    }
    panel.click("Add Splat Map");
    CHECK(panel.editor.paintGroundSplat({ 3, 0, 0 }));
    CHECK(panel.editor.paintGroundSplat({ 3, 1, 0 }));
    panel.editor.setSelectedTile(TileType::GroundRock09);
    panel.editor.setActiveLayer(1);
    const auto before = panel.editor.documentDefinition();
    panel.clickPaletteControl("Randomize Ground");
    const auto groundRandomized = panel.editor.documentDefinition();
    CHECK(groundRandomized.layers != before.layers);
    CHECK(groundRandomized.layers[0][1] == before.layers[0][1]);
    CHECK(groundRandomized.layers[0][2] == before.layers[0][2]);
    CHECK(groundRandomized.groundSplats == before.groundSplats);
    CHECK(groundRandomized.groundPaint == before.groundPaint);
    CHECK(panel.editor.selectedTile() == TileType::GroundRock09);
    CHECK(panel.editor.activeLayer() == 1);
    CHECK(panel.editor.tryUndoEdit());
    CHECK(panel.editor.documentDefinition() == before);
    CHECK(panel.editor.tryRedoEdit());
    CHECK(panel.editor.documentDefinition() == groundRandomized);

    panel.clickPaletteControl("Randomize Walls");
    const auto wallsRandomized = panel.editor.documentDefinition();
    CHECK(wallsRandomized.layers != groundRandomized.layers);
    CHECK(wallsRandomized.layers[0][0] == groundRandomized.layers[0][0]);
    CHECK(wallsRandomized.groundSplats == before.groundSplats);
    CHECK(wallsRandomized.groundPaint == before.groundPaint);
    for (int x = 0; x < 20; ++x) {
        const auto cliff = charToTileType(wallsRandomized.layers[0][1][static_cast<std::size_t>(x)]);
        const auto stone = charToTileType(wallsRandomized.layers[0][2][static_cast<std::size_t>(x)]);
        CHECK(cliff && tileTypeIsCliffWall(*cliff));
        CHECK(stone && tileTypeIsWall(*stone) && !tileTypeIsCliffWall(*stone));
    }
    CHECK(panel.editor.selectedTile() == TileType::GroundRock09);
    CHECK(panel.editor.activeLayer() == 1);
    CHECK(panel.editor.tryUndoEdit());
    CHECK(panel.editor.documentDefinition() == groundRandomized);
    CHECK(panel.editor.tryRedoEdit());
    CHECK(panel.editor.documentDefinition() == wallsRandomized);
}

void tileDecorationTabChoosesBrushAndKeepsPlacedListsSeparate()
{
    TEST("tileDecorationTabChoosesBrushAndKeepsPlacedListsSeparate");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    panel.clickToolTab("Tile Decorations");
    CHECK(panel.editor.tool() == PuzzleEditor::Tool::TileDecorations);
    CHECK(panel.shows("Placed Tile Decorations (0)"));
    panel.clickToolControl("Pebbles");
    panel.clickToolControl("Two adjacent edges");
    panel.clickToolControl("Variation 4");
    panel.clickToolControl("Rotate Right");
    CHECK(panel.editor.selectedTileDecorationModel() == "TileDecorationPebblesCorner04");
    CHECK(panel.editor.tileDecorationBrush().quarterTurns == 1);
    CHECK(panel.shows("Edges: East + South"));
    CHECK(panel.editor.placeDecoration({ 2, 1, 1 }));
    CHECK(panel.shows("Placed Tile Decorations (1)"));
    CHECK(!panel.editor.selectedDecorationIndex());
    CHECK(!panel.shows("Transform: TileDecorationPebblesCorner04"));
    panel.clickPlacedDecoration(0);
    CHECK(panel.editor.selectedDecorationIndex() == 0U);
    CHECK(panel.shows("Transform: TileDecorationPebblesCorner04"));
    panel.clickToolControl("Duplicate");
    CHECK(panel.editor.decorations().size() == 2);
    panel.clickToolControl("Delete");
    CHECK(panel.editor.decorations().size() == 1);
    panel.clickToolControl("Cancel Placement");
    CHECK(!panel.editor.placingDecoration());
    panel.clickToolControl("Place Selected");
    CHECK(panel.editor.placingDecoration());
    CHECK(panel.editor.tileDecorationBrush().quarterTurns == 1);

    panel.clickToolTab("Mesh Decorations");
    CHECK(panel.editor.tool() == PuzzleEditor::Tool::Decorations);
    CHECK(panel.shows("Placed Meshes (0)"));
    CHECK(!panel.shows("Transform: TileDecorationPebblesCorner04"));
    panel.editor.setSelectedDecorationModel("Hero");
    CHECK(panel.editor.placeDecoration({ 0, 0, 0 }));
    CHECK(panel.shows("Placed Meshes (1)"));
    CHECK(!panel.shows("Transform: Hero"));
    panel.clickPlacedDecoration(1);
    CHECK(panel.shows("Transform: Hero"));
    panel.clickToolTab("Tile Decorations");
    CHECK(panel.editor.tool() == PuzzleEditor::Tool::TileDecorations);
    CHECK(panel.shows("Placed Tile Decorations (1)"));
    CHECK(!panel.shows("Transform: Hero"));
    CHECK(panel.editor.selectedTileDecorationModel() == "TileDecorationPebblesCorner04");
    CHECK(panel.editor.tileDecorationBrush().quarterTurns == 1);
    panel.clickToolControl("Grass");
    panel.clickToolControl("Two opposite edges");
    panel.clickToolControl("Variation 2");
    panel.clickToolControl("Rotate Left");
    CHECK(panel.editor.selectedTileDecorationModel() == "TileDecorationGrassStrip02");
    CHECK(panel.editor.tileDecorationBrush().quarterTurns == 0);
    CHECK(panel.shows("Edges: North + South"));
    CHECK(panel.editor.selectedDecorationModel() == "Hero");

    panel.clickToolControl("Random");
    CHECK(panel.editor.tileDecorationBrush().randomVariation);
    CHECK(panel.shows("New variation after each placement"));
    CHECK(panel.shows("R: rotate brush while placing"));
    const auto preview = panel.editor.decorationPlacementPreview({ 3, 2, 1 });
    CHECK(preview.has_value());
    const auto explicitlySelected = panel.editor.selectedDecorationIndex();
    CHECK(panel.editor.placeDecoration({ 3, 2, 1 }));
    if (preview) CHECK(panel.editor.decorations().back() == *preview);
    CHECK(panel.editor.selectedDecorationIndex() == explicitlySelected);
    CHECK(!panel.shows("Transform: TileDecorationGrassStrip"));
    const auto nextVariant = panel.editor.tileDecorationBrush().variant;
    panel.clickToolControl("Rotate Right");
    CHECK(panel.editor.tileDecorationBrush().randomVariation);
    CHECK(panel.editor.tileDecorationBrush().variant == nextVariant);
    CHECK(panel.editor.tileDecorationBrush().quarterTurns == 1);
    panel.clickToolControl("Variation 3");
    CHECK(!panel.editor.tileDecorationBrush().randomVariation);
    CHECK(panel.editor.tileDecorationBrush().variant == 2);

    // World selection requests a tab switch while the old tab is still active.
    CHECK(panel.editor.selectDecoration(1));
    (void)panel.frame();
    CHECK(panel.shows("Placed Meshes (1)"));
    CHECK(panel.editor.tool() == PuzzleEditor::Tool::Decorations);
    CHECK(panel.editor.selectDecoration(0));
    (void)panel.frame();
    CHECK(panel.shows("Placed Tile Decorations (2)"));
    CHECK(panel.editor.tool() == PuzzleEditor::Tool::TileDecorations);
}

void decorationListsAndInspectorsRespectLayerLock()
{
    TEST("decorationListsAndInspectorsRespectLayerLock");
    EditorPanel panel(PuzzleEditor::Tool::TileDecorations);
    panel.editor.setLayerLocked(false);
    panel.editor.setTileDecorationBrush({
        TileDecorations::Style::Grass, TileDecorations::Layout::Edge, 0, 0,
    });
    CHECK(panel.editor.placeDecoration({ 0, 0, 0 }));
    CHECK(panel.editor.placeDecoration({ 0, 0, 1 }));
    panel.editor.setSelectedDecorationModel("Hero");
    CHECK(panel.editor.placeDecoration({ 1, 0, 0 }));
    CHECK(panel.editor.placeDecoration({ 1, 0, 1 }));
    CHECK(panel.editor.selectDecoration(0));
    panel.editor.setActiveLayer(1);
    panel.editor.setLayerLocked(true);
    CHECK(panel.shows("Placed Tile Decorations (1)"));
    CHECK(!panel.shows("Transform: TileDecorationGrassEdge01"));
    CHECK(!panel.shows("1: TileDecorationGrassEdge01"));
    CHECK(panel.shows("2: TileDecorationGrassEdge01"));
    panel.clickPlacedDecoration(1);
    CHECK(panel.editor.selectedDecorationIndex() == 1U);
    CHECK(panel.shows("Transform: TileDecorationGrassEdge01"));

    panel.clickToolTab("Mesh Decorations");
    CHECK(panel.shows("Placed Meshes (1)"));
    CHECK(!panel.shows("3: Hero"));
    CHECK(panel.shows("4: Hero"));
    panel.clickPlacedDecoration(3);
    CHECK(panel.editor.selectedDecorationIndex() == 3U);
    CHECK(panel.shows("Transform: Hero"));
    panel.editor.setActiveLayer(0);
    CHECK(!panel.shows("Transform: Hero"));
    CHECK(panel.shows("Placed Meshes (1)"));
    CHECK(panel.shows("3: Hero"));
    CHECK(!panel.shows("4: Hero"));
    panel.clickPlacedDecoration(2);
    CHECK(panel.editor.selectedDecorationIndex() == 2U);
    CHECK(panel.shows("Transform: Hero"));

    panel.editor.setLayerLocked(false);
    CHECK(panel.shows("Placed Meshes (2)"));
    panel.clickToolTab("Tile Decorations");
    CHECK(panel.shows("Placed Tile Decorations (2)"));
    CHECK(panel.editor.decorations().size() == 4);
}

void mossAndLeavesPaletteOffersEveryLayoutAndVariation()
{
    TEST("mossAndLeavesPaletteOffersEveryLayoutAndVariation");
    for (const auto& [style, styleLabel, prefix] : {
             std::tuple { TileDecorations::Style::Moss, "Moss", "TileDecorationMoss" },
             std::tuple { TileDecorations::Style::Leaves, "Fallen Leaves", "TileDecorationLeaves" },
         }) {
        EditorPanel panel(PuzzleEditor::Tool::TileDecorations);
        panel.clickToolControl(styleLabel);
        CHECK(panel.editor.tileDecorationBrush().style == style);
        for (const auto& [label, name] : {
                 std::pair { "One edge", "Edge" },
                 std::pair { "Two adjacent edges", "Corner" },
                 std::pair { "Two opposite edges", "Strip" },
                 std::pair { "Three edges", "End" },
             }) {
            panel.clickToolControl(label);
            for (int variant = 1; variant <= 4; ++variant) {
                const std::string variation = "Variation " + std::to_string(variant);
                panel.clickToolControl(variation.c_str());
                const std::string expected = std::string(prefix) + std::string(name) +
                    "0" + std::to_string(variant);
                CHECK(panel.editor.selectedTileDecorationModel() == expected);
                CHECK(!panel.editor.tileDecorationBrush().randomVariation);
                CHECK(panel.editor.placingDecoration());
            }
        }
        panel.clickToolControl("Rotate Right");
        CHECK(panel.editor.tileDecorationBrush().quarterTurns == 1);
        CHECK(panel.shows("Edges: North + East + South"));
        for (uint8_t turns = 2; turns <= 4; ++turns) {
            panel.clickToolControl("Rotate Right");
            CHECK(panel.editor.tileDecorationBrush().quarterTurns == turns % 4);
        }
        panel.clickToolControl("Random");
        CHECK(panel.editor.tileDecorationBrush().randomVariation);
        const auto preview = panel.editor.decorationPlacementPreview({ 3, 2, 1 });
        CHECK(preview.has_value());
        CHECK(panel.editor.placeDecoration({ 3, 2, 1 }));
        if (preview) CHECK(panel.editor.decorations().back() == *preview);
        CHECK(panel.editor.decorations().back().model.starts_with(std::string(prefix) + "End"));
        CHECK(!panel.editor.selectedDecorationIndex());
        if (preview) CHECK(panel.editor.selectedTileDecorationModel() != preview->model);
        panel.clickPlacedDecoration(0);
        CHECK(panel.editor.selectedDecorationIndex() == 0U);
        CHECK(panel.editor.tool() == PuzzleEditor::Tool::TileDecorations);
        CHECK(panel.shows(std::string("Transform: ") + prefix + "End"));
    }
}

void fencePaletteBuildsSeparatePartsAndKeepsRandomPreviewStable()
{
    TEST("fencePaletteBuildsSeparatePartsAndKeepsRandomPreviewStable");
    EditorPanel panel(PuzzleEditor::Tool::Tiles);
    panel.editor.setLayerLocked(false);
    panel.editor.setSelectedTile(TileType::CliffWall);
    CHECK(panel.editor.paintCell({ 1, 1, 0 }));
    panel.clickToolTab("Tile Decorations");
    panel.clickToolControl("Wooden Fence");
    panel.clickToolControl("One edge");
    panel.clickToolControl("Variation 3");
    CHECK(panel.editor.selectedTileDecorationModel() == "TileDecorationFenceSlats03");
    panel.clickToolControl("Random");
    const auto preview = panel.editor.decorationPlacementPreviews({ 1, 1, 1 });
    CHECK(preview.size() >= 3);
    CHECK(panel.editor.decorationPlacementPreviews({ 1, 1, 1 }) == preview);
    CHECK(panel.editor.placeDecoration({ 1, 1, 1 }));
    CHECK(panel.editor.decorations() == preview);
    CHECK(panel.editor.tileDecorationBrush().randomVariation);
    CHECK(!panel.editor.selectedDecorationIndex());
    const auto nextVariant = panel.editor.tileDecorationBrush().variant;
    panel.clickToolControl("Rotate Right");
    CHECK(panel.editor.tileDecorationBrush().variant == nextVariant);
    CHECK(panel.editor.tileDecorationBrush().quarterTurns == 1);
    CHECK(panel.shows("Edges: East"));
    panel.clickToolControl("Cancel Placement");
    CHECK(!panel.editor.placingDecoration());
    panel.clickToolControl("Place Selected");
    CHECK(panel.editor.placingDecoration());
    CHECK(panel.editor.tileDecorationBrush().variant == nextVariant);
    panel.clickToolTab("Mesh Decorations");
    CHECK(panel.shows("Placed Meshes (0)"));
    panel.clickToolTab("Tile Decorations");
    panel.clickToolControl("Variation 1");
    CHECK(!panel.editor.tileDecorationBrush().randomVariation);
    CHECK(panel.editor.selectedTileDecorationModel() == "TileDecorationFenceSlats01");
    const auto beforeRandomize = panel.editor.documentDefinition();
    panel.clickToolControl("Randomize Fences");
    const auto randomized = panel.editor.documentDefinition();
    CHECK(randomized.decorations != beforeRandomize.decorations);
    CHECK(panel.editor.tryUndoEdit());
    CHECK(panel.editor.documentDefinition() == beforeRandomize);
    CHECK(panel.editor.tryRedoEdit());
    CHECK(panel.editor.documentDefinition() == randomized);
}

void incompleteFenceKitDoesNotEnablePlacement()
{
    TEST("incompleteFenceKitDoesNotEnablePlacement");
    EditorPanel panel(PuzzleEditor::Tool::Tiles, false);
    panel.editor.setLayerLocked(false);
    CHECK(panel.editor.setCell({ 1, 1, 0 }, TileType::Wall));
    panel.clickToolTab("Tile Decorations");
    panel.clickToolControl("Wooden Fence");
    CHECK(panel.shows("This decoration is missing from the asset manifest."));
    CHECK(!panel.editor.placingDecoration());
    CHECK(!panel.editor.placeDecoration({ 1, 1, 1 }));
    CHECK(panel.editor.decorations().empty());
    panel.clickToolControl("Grass");
    CHECK(panel.editor.placingDecoration());
}

void hiddenDockedTabsDeferTheirCallbacks()
{
    TEST("hiddenDockedTabsDeferTheirCallbacks");
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGuiContext* context = ImGui::CreateContext();
    struct Cleanup {
        ImGuiContext* previous;
        ImGuiContext* context;
        ~Cleanup()
        {
            DebugUi::clearTabs();
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }
    } cleanup { previous, context };
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = { 1280.0f, 720.0f };
    io.DeltaTime = 1.0f / 60.0f;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.Fonts->Build();
    io.Fonts->SetTexID(1);
    DebugUi::clearTabs();
    DebugUi::initialize();
    int summaryCalls = 0;
    int browserCalls = 0;
    int hiddenCalls = 0;
    const auto content = [&](int& calls) {
        ++calls;
        const ImGuiWindow* window = ImGui::GetCurrentWindow();
        if (window->DockIsActive && !window->DockTabIsVisible) {
            ++hiddenCalls;
        }
        ImGui::TextUnformatted("Content is loaded only when this tab is shown.");
    };
    DebugUi::addTab("Summary", [&] { content(summaryCalls); });
    DebugUi::addTab("Asset Browser", [&] { content(browserCalls); });
    const auto frame = [] {
        ImGui::NewFrame();
        (void)DebugUi::draw({});
        ImGui::Render();
    };

    // Newly created ImGui windows permit submission for sizing, including
    // hidden dock tabs. Those tabs must not initiate file or GPU loads.
    frame();
    CHECK(hiddenCalls == 0);
    CHECK(summaryCalls + browserCalls <= 1);
    frame();
    frame();
    CHECK(hiddenCalls == 0);
    CHECK(summaryCalls + browserCalls > 0);

    // Programmatic focus still selects a previously hidden tab and begins
    // its lazy content work once it becomes the visible dock tab.
    const int beforeFocus = browserCalls;
    DebugUi::requestTabFocus("Asset Browser");
    frame();
    frame();
    frame();
    CHECK(browserCalls > beforeFocus);
    CHECK(hiddenCalls == 0);

    // Floating tool windows are independently visible and keep their normal
    // callback behavior instead of being treated as unselected dock tabs.
    ImGuiWindow* browser = ImGui::FindWindowByName("Asset Browser");
    CHECK(browser != nullptr);
    if (browser) {
        ImGui::SetWindowDock(browser, 0, ImGuiCond_Always);
        const int beforeUndock = browserCalls;
        frame();
        frame();
        CHECK(browserCalls > beforeUndock);
    }
}

} // namespace
#endif

int main()
{
#if SOKOBAN_ENABLE_DEBUG_UI
    try {
        steadyFramesTakeNoMemory();
        resumeCampaignIsAvailableFromEditorAndDraft();
        boardLightingControlsEditTheDraft();
        customMoodPreviewSaveReuseAndCancel();
        addSplatKeepsMaskPaintingAvailable();
        brushSelectsEveryRgbaTextureLayer();
        selectingCustomMaskUsesPreparedCopy();
        newMaskActionUsesSelectedSplat();
        terrainSectionCollapsesWithWallsAndFences();
        waterTilesSectionOffersLilyPadsAndDirectionalStreams();
        roundRockBrushAppearsInRocksAndExplainsWaterBehavior();
        gemsAndReceiversHaveSelectableBrushesAndExplainBeamPower();
        coveredElevatorOffersOneOtherStop();
        terrainPickersKeepEveryStyleAndRecentBrushes();
        directionalFamiliesUseOneBrushAndRotateWithoutPickers();
        rotateControlKeepsArtAndBehaviorVariants();
        terrainRandomizeButtonsKeepAssignmentsAndUndo();
        tileDecorationTabChoosesBrushAndKeepsPlacedListsSeparate();
        decorationListsAndInspectorsRespectLayerLock();
        mossAndLeavesPaletteOffersEveryLayoutAndVariation();
        fencePaletteBuildsSeparatePartsAndKeepsRandomPreviewStable();
        incompleteFenceKitDoesNotEnablePlacement();
        hiddenDockedTabsDeferTheirCallbacks();
    } catch (const std::exception& error) {
        std::cerr << "Editor ImGui regression failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << checks << " ImGui editor checks, " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
#else
    std::cout << "Editor UI is disabled in this build\n";
    return 77;
#endif
}
