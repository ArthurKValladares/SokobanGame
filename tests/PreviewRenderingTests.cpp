#include "ScopedTestDirectory.hpp"
#include "UiTextSearch.hpp"
#include "GroundGpuFixture.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/CampaignLibrary.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/FrameArena.hpp"
#include "engine/GateEffect.hpp"
#include "engine/GroundGeometry.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/Localization.hpp"
#include "engine/MakerDraftStore.hpp"
#include "engine/MakerSession.hpp"
#include "engine/MakerViewportCamera.hpp"
#include "engine/PerformanceFixtures.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/RenderFrameBuilder.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/RockScratchConfig.hpp"
#include "engine/Rules.hpp"
#include "engine/TileThumbnailBake.hpp"
#include "engine/TileThumbnailPaths.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/IslandShadow.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/PngWriter.hpp"
#include "engine/render/RenderAssetRequirements.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/Tonemap.hpp"
#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanRenderer.hpp"
#include "engine/render/WaterGeometry.hpp"
#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/LecternDialog.hpp"
#include "engine/ui/OptionsMenu.hpp"
#include "engine/ui/TitleScreen.hpp"
#include "engine/ui/MakerElevatorShaft.hpp"
#include "engine/ui/MakerScreenBoundaries.hpp"
#include "engine/ui/MakerOptions.hpp"
#include "engine/ui/MakerPaletteVariants.hpp"
#include "engine/ui/MakerTileGraphView.hpp"
#include "engine/ui/MakerView.hpp"
#include "engine/ui/SelectorPrompt.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiTheme.hpp"

#include <SDL3/SDL.h>
#if SOKOBAN_ENABLE_DEBUG_UI
#include <imgui.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using namespace sokoban;

void verify(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

RenderFrameData scene(Vec4 floorColor, bool water, bool mainWorld = false)
{
    RenderFrameData frame;
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.boardWidth = 4;
    frame.boardHeight = 4;
    frame.boardDepth = 2;
    frame.cameraPitchDegrees = 60.0f;
    frame.lighting.ambient = { .color = { 1.0f, 1.0f, 1.0f }, .intensity = 1.0f };
    frame.tiles.push_back({
        .position = mainWorld ? Vec2 { -30.0f, -30.0f } : Vec2 { 0.0f, 0.0f },
        .size = mainWorld ? Vec2 { 64.0f, 64.0f } : Vec2 { 4.0f, 4.0f },
        .color = floorColor,
        .height = 1.0f,
        .showGrid = false,
        .affectsCameraFit = !mainWorld,
    });
    if (water) {
        frame.waterSurfaces.push_back({
            .position = { 0.0f, 0.0f },
            .size = { 4.0f, 4.0f },
            .color = { 0.1f, 0.4f, 0.6f, 0.5f },
            .elevation = 1.82f,
        });
        frame.waterGridBounds = { .width = 4, .height = 4 };
        frame.waterRendering.reflectionStrength = 0.0f;
        frame.waterRendering.refractionStrength = 0.0f;
        frame.waterRendering.underwaterCausticStrength = 0.0f;
        // Show the sampled floor directly to make the refraction source
        // independent of artistic water tuning.
        frame.waterRendering.visualizeCausticsOnly = true;
    }
    return frame;
}

double difference(const ImageData& left, const ImageData& right,
    uint32_t xBegin, uint32_t yBegin, uint32_t xEnd, uint32_t yEnd)
{
    uint64_t total = 0;
    for (uint32_t y = yBegin; y < yEnd; ++y) {
        for (uint32_t x = xBegin; x < xEnd; ++x) {
            const std::size_t pixel = (std::size_t(y) * left.width + x) * 4;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                total += static_cast<uint64_t>(std::abs(
                    std::to_integer<int>(left.rgba[pixel + channel]) -
                    std::to_integer<int>(right.rgba[pixel + channel])));
            }
        }
    }
    return double(total) / (double(xEnd - xBegin) * double(yEnd - yBegin) * 3.0);
}

void saveRippleEvidence(const std::filesystem::path& path, const ImageData& image);

void verifyPaperPatterns(const ImageData& lattice, const ImageData& diamonds, UiRect panel)
{
    // Average small blocks to suppress individual grains and quantization.
    // Measure variation about each patch's own RGB mean so a different flat
    // paper color cannot stand in for a printed pattern.
    constexpr uint32_t block = 4;
    const auto width = static_cast<uint32_t>(panel.size.x * 0.2f);
    const auto height = static_cast<uint32_t>(panel.size.y * 0.2f);
    const uint32_t samples = (width / block) * (height / block);
    verify(samples >= 16, "The pattern sample is too small");
    const auto blockMean = [&](const ImageData& image, uint32_t x, uint32_t y, std::size_t channel) {
        int total = 0;
        for (uint32_t row = y; row < y + block; ++row) {
            const auto start = (std::size_t(row) * image.width + x) * 4 + channel;
            for (uint32_t col = 0; col < block; ++col)
                total += std::to_integer<int>(image.rgba[start + col * 4]);
        }
        return static_cast<double>(total) / (block * block);
    };
    struct Contrast {
        std::array<double, 3> sums {};
        double squares = 0.0;

        void add(std::size_t channel, double value) {
            sums[channel] += value;
            squares += value * value;
        }

        double rms(uint32_t count) const {
            double variance = squares / count;
            for (double sum : sums) variance -= (sum / count) * (sum / count);
            return std::sqrt(std::max(0.0, variance / 3.0));
        }
    };
    // The 3-by-3 grid covers the center, all four sides and all four corners.
    // Leave a margin on the outside so borders and shadows are excluded.
    for (float v : { 0.025f, 0.40f, 0.775f }) {
        for (float u : { 0.025f, 0.40f, 0.775f }) {
            const auto left = static_cast<uint32_t>(panel.position.x + u * panel.size.x);
            const auto top = static_cast<uint32_t>(panel.position.y + v * panel.size.y);
            Contrast latticeInk, diamondInk, patternDifference;
            for (uint32_t y = top; y + block <= top + height; y += block) {
                for (uint32_t x = left; x + block <= left + width; x += block) {
                    for (std::size_t channel = 0; channel < 3; ++channel) {
                        const double a = blockMean(lattice, x, y, channel);
                        const double b = blockMean(diamonds, x, y, channel);
                        latticeInk.add(channel, a);
                        diamondInk.add(channel, b);
                        patternDifference.add(channel, a - b);
                    }
                }
            }
            const double a = latticeInk.rms(samples);
            const double b = diamondInk.rms(samples);
            const double delta = patternDifference.rms(samples);
            std::cout << "Paper patch (" << u << ", " << v << ") lattice=" << a
                      << ", diamonds=" << b << ", spatial difference=" << delta << '\n';
            verify(std::min(a, b) > 0.55 && std::max(a, b) < 4.0,
                "Paper pattern is missing or too prominent in an interior patch");
            // Compare spatial shapes after allowing a change in base tint
            // and overall strength: matching shapes are highly correlated.
            const double correlation = (a * a + b * b - delta * delta) / (2.0 * a * b);
            verify(std::abs(correlation) < 0.92,
                "The lattice and diamond papers share the same interior pattern");
        }
    }
}

void verifyPaperButton(const ImageData& image, const UiDrawCommand& button)
{
    verify(button.paper == UiPaper::Focused, "The focused button lost its raised paper style");
    const auto firstPixel = [](float start, float length, int direction) {
        // Pixel centers in the rectangular half-open interval [start, end).
        return direction > 0 ? static_cast<int>(std::ceil(start - 0.5f))
            : static_cast<int>(std::ceil(start + length - 0.5f)) - 1;
    };
    const float scale = button.lattice.scale;
    const int middle = static_cast<int>(std::lround(6.0f * scale));
    for (int dy : { 1, -1 }) {
        for (int dx : { 1, -1 }) {
            const int x = firstPixel(button.rect.position.x, button.rect.size.x, dx);
            const int y = firstPixel(button.rect.position.y, button.rect.size.y, dy);
            const auto pixel = [&](int u, int v) {
                return (std::size_t(y + dy * v) * image.width + std::size_t(x + dx * u)) * 4;
            };
            const auto contrast = [&](int u, int v, int refU, int refV) {
                const auto a = pixel(u, v), b = pixel(refU, refV);
                int peak = 0;
                for (std::size_t c = 0; c < 3; ++c)
                    peak = std::max(peak, std::abs(std::to_integer<int>(image.rgba.at(a + c))
                        - std::to_integer<int>(image.rgba.at(b + c))));
                return peak;
            };
            // Verify the very corner is filled against the surrounding paper
            // and that both outer edges differ from the button fill.
            verify(contrast(1, 1, -4, middle) > 40 &&
                   contrast(0, middle, middle, middle) > 12 &&
                   contrast(middle, 0, middle, middle) > 12,
                "A start action corner is transparent or its rectangular outline is missing");

            // The brass marker is centered on the left edge, clear of both corners.
            if (dx > 0) {
                const auto stripe = pixel(static_cast<int>(4.0f * scale),
                    static_cast<int>(button.rect.size.y * 0.5f));
                verify(std::to_integer<int>(image.rgba.at(stripe)) >
                       std::to_integer<int>(image.rgba.at(stripe + 1)) + 15,
                    "The focused button is missing its brass edge");
            }
            const int inset = static_cast<int>(std::ceil(3.0f * scale));
            for (int v = inset; v <= 10.0f * scale; ++v) {
                for (int u = inset; u <= 10.0f * scale; ++u) {
                    verify(contrast(u, v, middle, middle) <= 1,
                        "A focused start action has an ornament inside its frame");
                }
            }
        }
    }
}

void verifyMenuOverlays(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache,
    const std::optional<std::filesystem::path>& evidence, bool motion)
{
    verify(SDL_SetWindowSize(window, 1280, 720), SDL_GetError());
    SDL_PumpEvents();
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    const auto extent = renderer.renderExtent();
    const Vec2 viewport { static_cast<float>(extent.width), static_cast<float>(extent.height) };
    const auto puzzle = Puzzle::loadFromFile(root / "campaign/overworld/screen1.scr");
    GameplaySession session;
    session.reset(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const PresentationSettings settings;
    const auto world = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = puzzle, .state = session.state(),
        .projectedState = session.state(), .presentation = presentation, .settings = settings,
    });
    renderer.waitForAssets(renderAssetRequirementsForFrame(world));
    if (evidence) std::filesystem::create_directories(*evidence);
    UiContext ui(font);
    const auto render = [&](const RenderFrameData& frame, const UiDrawData& data) {
        renderer.beginDebugUiFrame();
        renderer.drawFrame(renderer.prepareFrame(frame), data, true);
        verify(!renderer.hasFatalFailure(), "Menu composition failed");
        return renderer.captureRenderedFrame();
    };
    const auto capture = [&](std::string_view name, auto draw) {
        ui.beginFrame(viewport, {}, false, false);
        draw();
        ui.endFrame();
        const auto paper = std::ranges::find(ui.drawData().commands, UiDrawKind::PanelPaper, &UiDrawCommand::kind);
        verify(paper != ui.drawData().commands.end() && paper->rect.position.x > 0 &&
            paper->rect.position.y > 0 && paper->rect.size.x < viewport.x * 0.9f,
            "The popup did not leave a visible margin for gameplay");
        const auto empty = render(RenderFrameData {}, ui.drawData());
        auto composed = render(world, ui.drawData());
        verify(difference(empty, composed, 0, 0,
            static_cast<uint32_t>(paper->rect.position.x), extent.height) > 1.0,
            "The menu covered the playable scene outside its paper panel");
        if (evidence && !motion) saveRippleEvidence(*evidence / name, composed);
        return composed;
    };
    const UserSettings userSettings;
    const float uiScale = userSettings.video.uiScale();
    TitleScreen title;
    title.setCampaigns({ { "official", "Official Campaign", false } }, "official");
    title.setSaveSlots({ { SaveSlotState::Ready }, {}, {} }, 0);
    title.open();
    const auto start = capture("start.png", [&] { (void)title.draw(ui, viewport, {}, uiScale); });
    const auto& commands = ui.drawData().commands;
    const auto isButton = [](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::LatticeSurface &&
            command.lattice.shape == UiSurfaceShape::Plain;
    };
    verify(std::ranges::count_if(commands, isButton) == 6,
        "The start menu is missing a visible action button");
    const auto selection = std::ranges::find_if(commands, [&](const UiDrawCommand& command) {
        return isButton(command) && command.color == uiTheme::accent;
    });
    verify(selection != commands.end(), "The start menu has no focused action surface");
    verifyPaperButton(start, *selection);
    if (motion) {
        // Start with bare gameplay. Drive the same pointer and popup lifetime as
        // the game, including closing the menu on release of Continue.
        if (evidence) std::filesystem::create_directories(*evidence / "motion");
        UiContext animated(font);
        const UiRect button = selection->rect;
        const Vec2 center = button.position + button.size * 0.5f;
        const auto buttonDifference = [&](const ImageData& a, const ImageData& b) {
            return difference(a, b, static_cast<uint32_t>(button.position.x),
                static_cast<uint32_t>(button.position.y),
                static_cast<uint32_t>(button.position.x + button.size.x),
                static_cast<uint32_t>(button.position.y + button.size.y));
        };
        constexpr int open = 4, hover = 17, press = 28, release = 32, frames = 45;
        ImageData idle, hovered;
        title.close();
        for (int index = 0; index < frames; ++index) {
            if (index == open) title.open();
            UiPointerInput pointer;
            if (index >= hover) pointer.position = center;
            pointer.down = index >= press && index < release;
            if (index == press) pointer.pressedAt = center;
            if (index == release) pointer.releasedAt = center;
            animated.beginFrame(viewport, pointer, 1.0f / 30.0f);
            if (index >= open && index <= release) {
                const auto action = title.draw(animated, viewport, {}, uiScale);
                if (index == release) {
                    verify(action && std::holds_alternative<sokoban::title::Continue>(*action),
                        "Continue failed to activate after the animated press");
                    title.close();
                }
            }
            animated.endFrame();
            auto image = render(world, animated.drawData());
            if (evidence) saveRippleEvidence(*evidence / "motion" /
                ("frame-" + std::to_string(1000 + index).substr(1) + ".png"), image);
            if (index == open - 1) idle = image;
            if (index == open + 1 || index == release + 1) {
                verify(difference(idle, image, 0, 0, image.width, image.height) > 1.0 &&
                    difference(start, image, 0, 0, image.width, image.height) > 0.1,
                    "The menu skipped an intermediate popup frame");
            }
            if (index == press - 1) {
                verify(buttonDifference(start, image) > 1.0, "Continue did not respond to hover");
                hovered = image;
            }
            if (index == release - 1)
                verify(buttonDifference(hovered, image) > 1.0, "Continue did not respond to press");
            if (index == frames - 1)
                verify(difference(idle, image, 0, 0, image.width, image.height) < 1.0,
                    "The closing menu left pixels over gameplay");
        }
        return;
    }
    OptionsMenuView options;
    OptionsMenuState mainPage { .open = true, .page = OptionsMenuPage::Main };
    const auto mainRows = optionsMenuRows(mainPage, userSettings);
    const auto scaleRow = std::ranges::find(mainRows, OptionsMenuRowId::UiScale, &OptionsMenuRow::id);
    verify(scaleRow != mainRows.end(), "Options is missing the UI Scale slider");
    mainPage.selectedRow = static_cast<int>(scaleRow - mainRows.begin());
    capture("ui-scale.png", [&] { (void)options.draw(ui, viewport, mainPage, userSettings); });
    capture("settings.png", [&] {
        (void)options.draw(ui, viewport, { .open = true, .page = OptionsMenuPage::Audio }, userSettings);
    });
    OptionsMenuState graphics { .open = true, .page = OptionsMenuPage::Graphics };
    const auto rows = optionsMenuRows(graphics, userSettings);
    const auto stepper = std::ranges::find(rows, OptionsMenuRowId::FrameRateLimit, &OptionsMenuRow::id);
    verify(stepper != rows.end(), "Graphics settings are missing the frame rate stepper");
    graphics.selectedRow = static_cast<int>(stepper - rows.begin());
    capture("graphics.png", [&] { (void)options.draw(ui, viewport, graphics, userSettings); });
    const InputPromptCatalog prompts;
    const GamepadPresentation xbox { .type = SDL_GAMEPAD_TYPE_XBOXONE };
    OptionsMenuState controls { .open = true, .page = OptionsMenuPage::Controls };
    capture("keyboard-controls.png", [&] {
        (void)options.draw(ui, viewport, controls, userSettings, &prompts, &xbox);
    });
    controls.controlsBindingDevice = BindingDeviceClass::Gamepad;
    capture("gamepad-controls.png", [&] {
        (void)options.draw(ui, viewport, controls, userSettings, &prompts, &xbox);
    });
    LecternDialog lectern;
    constexpr std::string_view instructions =
        "Press <!Move Up!> to push the stone forward.\n"
        "Press <!Undo!> to take back a move.";
    LecternDialog::PromptContext input { .bindings = &userSettings.input, .prompts = &prompts };
    capture("lectern.png", [&] {
        lectern.draw(ui, viewport, instructions, input, uiScale);
    });
    input.deviceClass = BindingDeviceClass::Gamepad;
    input.gamepad = xbox;
    capture("lectern-gamepad.png", [&] {
        lectern.draw(ui, viewport, instructions, input, uiScale);
    });
    constexpr std::string_view passage =
        "Find the goal before moving a stone.\n"
        "Look for a path to the marked tile.\n"
        "Keep the approach clear.\n\n"
        "Walk around the stone to change direction.\n"
        "Stand on the side opposite the goal.\n\n"
        "Check the next tile before you push.\n"
        "A wall can block your way back.\n"
        "Leave a path for your next move.\n\n"
        "Work backward from the goal.\n"
        "Where must the stone be before the final push?\n"
        "Where will you need to stand?\n\n"
        "Undo a push to try another path.\n"
        "Return to the lectern to read these notes again.";
    const auto drawPassage = [&] { lectern.draw(ui, viewport, passage, {}, uiScale); };
    ui.beginFrame(viewport, {}, false, false);
    drawPassage();
    ui.endFrame();
    std::vector<UiRect> pageButtons;
    for (const auto& command : ui.drawData().commands)
        if (isButton(command)) pageButtons.push_back(command.rect);
    verify(pageButtons.size() == 2, "The multi-page lectern is missing its page controls");
    std::ranges::sort(pageButtons, {}, [](UiRect button) { return button.position.x; });
    const auto clickPageButton = [&](UiRect button) {
        ui.beginFrame(viewport, button.position + button.size * 0.5f, true, true);
        drawPassage();
        ui.endFrame();
    };
    clickPageButton(pageButtons.back());
    verify(lectern.takeSounds() == std::vector<UiSound> { UiSound::PageTurn },
        "Clicking Next did not turn the lectern page");
    capture("lectern-pages.png", drawPassage);
    clickPageButton(pageButtons.front());
    verify(lectern.takeSounds() == std::vector<UiSound> { UiSound::PageTurn },
        "Clicking Previous did not turn the lectern page back");
    const UiRect sample { { viewport.x * 0.28f, viewport.y * 0.18f },
                          { viewport.x * 0.44f, viewport.y * 0.64f } };
    const auto lattice = capture("paper-lattice.png", [&] { ui.panel(sample, UiPanelPattern::Lattice); });
    const auto diamonds = capture("paper-diamonds.png", [&] { ui.panel(sample, UiPanelPattern::Diamonds); });
    verifyPaperPatterns(lattice, diamonds, sample);

    // Compare identical buttons against the same paper with and without relief.
    const UiRect raised { sample.position + Vec2 { 50, 80 }, { 150, 40 } };
    const UiRect pressed { raised.position + Vec2 { 0, 80 }, raised.size };
    const auto states = capture("paper-controls.png", [&] {
        ui.panel(sample, UiPanelPattern::Plain);
        ui.buttonSurface(raised, uiTheme::field, uiTheme::rule, 1, UiPaper::Raised);
        ui.buttonSurface(pressed, uiTheme::field, uiTheme::rule, 1, UiPaper::Pressed);
    });
    const auto red = [&](Vec2 position) {
        const auto index = std::size_t(position.y) * states.width + std::size_t(position.x);
        return std::to_integer<int>(states.rgba.at(index * 4));
    };
    const Vec2 below { 75, 43 };
    verify(red(raised.position + below) + 12 < red(pressed.position + below),
        "The raised paper button needs a contact shadow that disappears when pressed");
    const Vec2 bottom = sample.position + Vec2 { 80, sample.size.y };
    verify(red(bottom + Vec2 { 0, 2 }) > 225 && red(bottom + Vec2 { 0, 6 }) > 225 &&
           red(bottom + Vec2 { 0, 4 }) < 205,
        "The two offset sheets under the popup are missing their cut edges");
}

ImageData verifyPreview(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache,
    AntiAliasingMode samples, int scale)
{
    VulkanRenderer renderer(window, root, cache, manifest, font, samples, scale,
        { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const auto capture = [&](Vec4 mainColor, Vec4 previewColor, bool water,
                             bool causticsOnly = true, std::optional<Vec3> previewFog = {},
                             std::optional<Vec3> mainFog = {}) {
        // Exercise both descriptor frame slots and retained image layouts.
        for (int frame = 0; frame < 3; ++frame) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            PuzzlePreviewOverlay::draw(ui, { 640, 360 });
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            auto preview = scene(previewColor, water);
            if (previewFog) {
                preview.lighting.groundFog = 1.0f;
                preview.lighting.groundFogColor = *previewFog;
            }
            preview.waterRendering.visualizeCausticsOnly = causticsOnly;
            if (!causticsOnly) {
                preview.waterRendering.refractionStrength =
                    RenderFrameData::defaultWaterRendering().refractionStrength;
                preview.waterRendering.reflectionStrength =
                    RenderFrameData::defaultWaterRendering().reflectionStrength;
                preview.waterRendering.underwaterCausticStrength =
                    RenderFrameData::defaultWaterRendering().underwaterCausticStrength;
            }
            auto main = scene(mainColor, false, true);
            if (mainFog) {
                main.lighting.groundFog = 1.0f;
                main.lighting.groundFogColor = *mainFog;
            }
            // The opaque comparison measures the inset composite before any bloom spill.
            if (!water) main.outputTransform.bloomEnabled = false;
            renderer.drawFrame(renderer.prepareFrame(
                std::move(main), std::move(preview)), ui.drawData(), true);
        }
        return renderer.captureRenderedFrame();
    };
    constexpr Vec4 red { 0.9f, 0.05f, 0.05f, 1.0f };
    constexpr Vec4 green { 0.05f, 0.9f, 0.05f, 1.0f };
    constexpr Vec4 blue { 0.05f, 0.05f, 0.9f, 1.0f };
    const ImageData redWorld = capture(red, blue, true);
    const ImageData greenWorld = capture(green, blue, true);
    const ImageData greenFloor = capture(green, green, true);
    const uint32_t xBegin = redWorld.width * 2 / 5;
    const uint32_t xEnd = redWorld.width * 3 / 5;
    const uint32_t yBegin = redWorld.height * 2 / 5;
    const uint32_t yEnd = redWorld.height * 3 / 5;
    const double worldLeak = difference(redWorld, greenWorld, xBegin, yBegin, xEnd, yEnd);
    const double floorChange = difference(greenWorld, greenFloor, xBegin, yBegin, xEnd, yEnd);
    // This band sits at the feathered inset perimeter, where the main view
    // must still be visible through the UI's preserved snapshot.
    const double featherChange = difference(redWorld, greenWorld,
        redWorld.width / 8, redWorld.height / 4,
        redWorld.width / 8 + redWorld.width / 50, redWorld.height * 3 / 4);
    std::cout << "Preview scale " << scale << ": world leak=" << worldLeak
              << ", floor change=" << floorChange << ", feather change=" << featherChange << '\n';
    verify(worldLeak < 0.1, "Preview water sampled the main world instead of its opaque floor");
    verify(floorChange > 20.0, "Preview water did not show changes to its solid floor");
    verify(featherChange > 5.0, "Preview feather lost the preserved main view");
    const ImageData tintedRedWorld = capture(red, blue, true, false);
    const ImageData tintedGreenWorld = capture(green, blue, true, false);
    verify(difference(tintedRedWorld, tintedGreenWorld, xBegin, yBegin, xEnd, yEnd) < 0.1,
        "Tinted refracting preview water leaked the main world");
    // No water or translucent geometry requests a depth publication on these
    // frames. Ground fog must request the preview's depth itself.
    constexpr Vec3 whiteFog { 1.0f, 1.0f, 1.0f };
    constexpr Vec3 greenFog { 0.05f, 0.9f, 0.05f };
    const ImageData opaque = capture(red, blue, false);
    const ImageData foggy = capture(red, blue, false, true, whiteFog);
    const double fogChange = difference(opaque, foggy, xBegin, yBegin, xEnd, yEnd);
    std::cout << "Opaque preview ground fog at scale " << scale << ": " << fogChange << '\n';
    verify(fogChange > 1.0, "Ground fog did not change the opaque puzzle selector preview");
    const uint32_t insetWidth = static_cast<uint32_t>(static_cast<float>(opaque.width) * PuzzlePreviewOverlay::scale);
    const uint32_t insetHeight = static_cast<uint32_t>(static_cast<float>(opaque.height) * PuzzlePreviewOverlay::scale);
    const uint32_t insetX = (opaque.width - insetWidth) / 2U;
    const uint32_t insetY = (opaque.height - insetHeight) / 2U;
    // At half scale, tonemapping linearly upsamples the scene to the display,
    // then capture linearly downsamples it. A capture pixel can therefore
    // include its immediate scene neighbors. At native scale it samples only itself.
    const uint32_t filterRadius = scale < 100 ? 1U : 0U;
    const uint32_t left = insetX - filterRadius;
    const uint32_t right = insetX + insetWidth + filterRadius;
    const uint32_t top = insetY - filterRadius;
    const uint32_t bottom = insetY + insetHeight + filterRadius;
    verify(difference(opaque, foggy, 0, 0, opaque.width, top) == 0.0 &&
            difference(opaque, foggy, 0, bottom, opaque.width, opaque.height) == 0.0 &&
            difference(opaque, foggy, 0, top, left, bottom) == 0.0 &&
            difference(opaque, foggy, right, top, opaque.width, bottom) == 0.0,
        "Puzzle selector ground fog changed the main world outside the inset's sampling footprint");

    const ImageData tintedPreview = capture(red, blue, false, true, greenFog);
    verify(difference(foggy, tintedPreview, xBegin, yBegin, xEnd, yEnd) > 1.0,
        "Changing only the ground fog color did not tint the preview");
    const ImageData whiteMain = capture(red, blue, false, true, greenFog, whiteFog);
    const ImageData greenMain = capture(red, blue, false, true, greenFog, greenFog);
    verify(difference(whiteMain, greenMain, xBegin, 0, xEnd, top) > 1.0,
        "Changing only the ground fog color did not tint the main view");
    verify(difference(whiteMain, greenMain, xBegin, yBegin, xEnd, yEnd) == 0.0,
        "The main view's ground fog color tinted the selected screen");
    return capture(red, blue, true, false);
}

void verifyMakerThumbnail(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const VkExtent2D extent = renderer.renderExtent();
    const Vec2 viewport { static_cast<float>(extent.width), static_cast<float>(extent.height) };
    constexpr UiRect picture { { 32.0f, 32.0f }, { 100.0f, 100.0f } };
    const auto draw = [&](RenderTexture texture, float cornerRadius = 0.0f) {
        ui.beginFrame(viewport, {}, false, false);
        ui.rect(picture, { 0.1f, 0.2f, 0.3f, 1.0f });
        ui.textureImage(picture, texture, { {}, { 1.0f, 1.0f } },
            { 1.0f, 1.0f, 1.0f, 1.0f }, {}, cornerRadius);
        ui.endFrame();
        renderer.beginDebugUiFrame();
        // Capture reads the display image before the shipping swapchain's UI pass.
        renderer.drawFrame(renderer.prepareFrame(RenderFrameData {}), ui.drawData(), true);
        verify(!renderer.hasFatalFailure(), "Native thumbnail frame failed to render");
    };

    verify(renderer.makerTileThumbnail(TileType::Air).isNone(), "Air has a native thumbnail");
    draw(noTexture);
    const auto fallback = renderer.captureRenderedFrame();

    const auto loadThumbnail = [&](TileType tile) {
        verify(renderer.makerTileThumbnail(tile).isNone(), "A thumbnail was loaded synchronously");
        RenderTexture texture;
        for (int frame = 0; frame < 100 && texture.isNone(); ++frame) {
            texture = renderer.makerTileThumbnail(tile);
            draw(texture);
            SDL_Delay(5);
        }
        verify(!texture.isNone(), "The staged thumbnail never became available");
        verify(renderer.makerTileThumbnail(tile) == texture,
            "Repeated thumbnail requests did not preserve the texture handle");
        auto image = renderer.captureRenderedFrame();
        verify(difference(fallback, image, 44, 44, 120, 120) > 10.0,
            "The native UI did not sample the uploaded thumbnail");
        return image;
    };
    const auto wall = loadThumbnail(TileType::Wall);
    const auto water = loadThumbnail(TileType::Water);
    verify(difference(wall, water, 44, 44, 120, 120) > 5.0,
        "Wall and water sampled the same thumbnail");

    draw(renderer.makerTileThumbnail(TileType::Wall), 16.0f);
    const auto rounded = renderer.captureRenderedFrame();
    for (uint32_t y : { 32U, 129U }) {
        for (uint32_t x : { 32U, 129U }) {
            verify(difference(fallback, wall, x, y, x + 3, y + 3) > 10.0,
                "The square thumbnail did not fill its corner");
            verify(difference(fallback, rounded, x, y, x + 3, y + 3) < 0.1,
                "The rounded thumbnail did not reveal the background at its corner");
        }
    }
    verify(difference(wall, rounded, 48, 48, 116, 116) < 0.1,
        "Rounding changed the thumbnail interior");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a native thumbnail error");
}

// The widest range of intensities in any RGB channel within a captured patch.
int patchColorRange(const ImageData& image, UiRect patch)
{
    const auto left = static_cast<uint32_t>(std::ceil(patch.position.x));
    const auto top = static_cast<uint32_t>(std::ceil(patch.position.y));
    const auto right = static_cast<uint32_t>(std::floor(patch.position.x + patch.size.x));
    const auto bottom = static_cast<uint32_t>(std::floor(patch.position.y + patch.size.y));
    verify(left < right && top < bottom && right <= image.width && bottom <= image.height,
        "The Maker style sample is outside the captured image");
    std::array<int, 3> low { 255, 255, 255 }, high {};
    for (uint32_t y = top; y < bottom; ++y) {
        for (uint32_t x = left; x < right; ++x) {
            const auto pixel = (std::size_t(y) * image.width + x) * 4;
            for (std::size_t c = 0; c < 3; ++c) {
                const int value = std::to_integer<int>(image.rgba[pixel + c]);
                low[c] = std::min(low[c], value);
                high[c] = std::max(high[c], value);
            }
        }
    }
    return std::max({ high[0] - low[0], high[1] - low[1], high[2] - low[2] });
}

// The Maker's tile graph with the shipped campaign: as it opens, with a tile and
// a line pointed at, with a tile selected, filtered, and as lists.
void captureTileUsage(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& scratch,
    const std::filesystem::path& evidence)
{
    std::filesystem::create_directories(evidence);
    const CampaignLibrary library(scratch / "saves", root / "campaign");
    library.preparePuzzleLibrary();
    const auto campaigns = library.list();
    verify(!campaigns.empty(), "The shipped campaign is missing");
    const MakerDraftStore drafts(scratch / "saves" / "maker-drafts");
    std::vector<MakerTileGraph::Puzzle> puzzles;
    const auto ids = library.puzzleIds(campaigns.front());
    for (const auto& saved : drafts.listPuzzles()) {
        if (std::ranges::find(ids, saved.id) != ids.end())
            puzzles.push_back({ saved.id, saved.name, makerPuzzleTiles(drafts.loadById(saved.id)) });
    }
    for (const Vec2 size : { Vec2 { 1920, 1080 }, Vec2 { 1280, 720 }, Vec2 { 800, 600 } }) {
        verify(SDL_SetWindowSize(window, static_cast<int>(size.x), static_cast<int>(size.y)), SDL_GetError());
        SDL_PumpEvents();
        VulkanRenderer renderer(window, root, scratch / "cache.bin", manifest, font,
            AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
        const auto extent = renderer.renderExtent();
        const Vec2 viewport { static_cast<float>(extent.width), static_cast<float>(extent.height) };
        const MakerSession maker;
        const PresentationSettings settings;
        auto scene = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = maker.editor(), .settings = settings,
            .allowBoardExpansion = false,
        });
        scene.skyCloudsEnabled = false;
        renderer.waitForAssets(renderAssetRequirementsForFrame(scene));
        UiContext ui(font);
        MakerTileGraphView view;
        view.open(puzzles, 0);
        const MakerViewInput input {
            .tileThumbnail = [&](TileType tile) { return renderer.makerTileThumbnail(tile); },
        };
        const auto capture = [&](std::string_view name, UiPointerInput pointer) {
            // Thumbnails are baked over several frames.
            for (int frame = 0; frame < 45; ++frame) {
                ui.beginFrame(viewport, pointer);
                ui.setSceneViewport(MakerView::layout(viewport).board);
                (void)view.draw(ui, viewport, 1.0f, campaigns.front().name, input);
                ui.endFrame();
                renderer.beginDebugUiFrame();
                renderer.drawFrame(renderer.prepareFrame(scene), ui.drawData(), true);
                verify(!renderer.hasFatalFailure(), "The tile graph failed to render");
                pointer.pressedAt.reset();
                pointer.releasedAt.reset();
            }
            saveRippleEvidence(evidence / (std::to_string(extent.width) + "-" + std::string(name) + ".png"),
                renderer.captureRenderedFrame());
        };
        MakerView workspace;
        const MakerViewState state { .draftName = "Overworld",
            .campaignName = campaigns.front().name, .overworld = true };
        ui.beginFrame(viewport, {});
        ui.setSceneViewport(MakerView::layout(viewport).board);
        (void)workspace.draw(ui, MakerView::layout(viewport), state, input);
        ui.endFrame();
        renderer.beginDebugUiFrame();
        renderer.drawFrame(renderer.prepareFrame(scene), ui.drawData(), true);
        saveRippleEvidence(evidence / (std::to_string(extent.width) + "-workspace.png"),
            renderer.captureRenderedFrame());
        capture("open", { .position = { 1, 1 } });
        const auto rock = view.drawnAt(TileType::Rock);
        const auto line = view.drawnAt(TileType::Rock, TileType::PressurePlate);
        verify(rock && line, "The shipped campaign has no rocks with plates");
        capture("tile", { .position = *rock });
        capture("line", { .position = *line });
        capture("selected", { .position = *rock, .pressedAt = *rock, .releasedAt = *rock });
        const auto press = [&](std::string_view text) {
            const auto at = uiTextSearch::find(ui, font, text);
            verify(at.has_value(), "A control of the tile graph is missing");
            return UiPointerInput { .position = *at, .pressedAt = *at, .releasedAt = *at };
        };
        capture("filtered", press("Only With"));
        capture("list-tile", press("List"));
        (void)view.clearSelection();
        capture("list", { .position = { 1, 1 } });
        capture("list-fewest", press("Fewest First"));
        capture("back", press("Graph"));
        capture("puzzles", press("Puzzles"));
        capture("puzzle", press("Icy River"));
    }
}

// The Maker's Load dialog with the shipped campaign and one draft beside it.
void captureLoadDialog(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& scratch,
    const std::filesystem::path& evidence)
{
    std::filesystem::create_directories(evidence);
    const CampaignLibrary library(scratch / "saves", root / "campaign");
    library.preparePuzzleLibrary();
    const auto numbers = library.defaultPuzzleNumbers();
    const MakerDraftStore drafts(scratch / "saves" / "maker-drafts");
    std::vector<MakerPuzzleRow> puzzles { { .id = "draft", .name = "New 11 - Hard to Let Go" } };
    for (const auto& [id, number] : numbers) {
        // Libraries from before puzzles had numbers of their own keep names like this one.
        if (number == PuzzleId { 60 }) (void)drafts.renamePuzzle(id, "Level 5 Screen 5");
    }
    for (const auto& saved : drafts.listPuzzles()) {
        puzzles.push_back({ .id = saved.id, .name = saved.name, .defaultPuzzle = true, .shippedPuzzle = true,
            .number = numbers.at(saved.id) });
    }
    for (const Vec2 size : { Vec2 { 1920, 1080 }, Vec2 { 1280, 720 } }) {
        verify(SDL_SetWindowSize(window, static_cast<int>(size.x), static_cast<int>(size.y)), SDL_GetError());
        SDL_PumpEvents();
        VulkanRenderer renderer(window, root, scratch / "cache.bin", manifest, font,
            AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
        const auto extent = renderer.renderExtent();
        const Vec2 viewport { static_cast<float>(extent.width), static_cast<float>(extent.height) };
        const MakerSession maker;
        const PresentationSettings settings;
        auto scene = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = maker.editor(), .settings = settings,
            .allowBoardExpansion = false,
        });
        scene.skyCloudsEnabled = false;
        renderer.waitForAssets(renderAssetRequirementsForFrame(scene));
        for (const std::string_view first : { "New 11 - Hard to Let Go", "Level 5 Screen 5" }) {
            UiContext ui(font);
            MakerView view;
            view.beginDraftDialog(MakerDraftDialogMode::Load, first);
            for (int frame = 0; frame < 3; ++frame) {
                ui.beginFrame(viewport, {});
                (void)view.drawDraftDialog(ui, viewport, viewport.y / 720.0f,
                    { .mode = MakerDraftDialogMode::Load, .puzzles = puzzles });
                ui.endFrame();
                renderer.beginDebugUiFrame();
                renderer.drawFrame(renderer.prepareFrame(scene), ui.drawData(), true);
            }
            verify(!renderer.hasFatalFailure(), "The Load dialog failed to render");
            saveRippleEvidence(evidence / (std::to_string(extent.width) +
                    (first.starts_with("New") ? "-saved.png" : "-default.png")), renderer.captureRenderedFrame());
        }
    }
}

// A stroke of every preset brush on the ground, and the Maker's panel for them:
// as it opens, with the brush options, and for the fill tool.
void captureGroundBrushes(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& scratch,
    const std::filesystem::path& evidence)
{
    std::filesystem::create_directories(evidence);
    MakerSession maker;
    verify(maker.newDraft(16, 14) && maker.addGroundSplat(), "Could not prepare a board to paint");
    for (std::size_t i = 0; i < splatBrushPresets.size(); ++i) {
        auto brush = withSplatPreset({ .radiusTiles = 0.75f, .color = SplatBrush::Color::Layer1 }, splatBrushPresets[i]);
        const float y = 1.4f + 2.2f * static_cast<float>(i);
        verify(maker.beginGroundMaskStroke({ 1.5f, y }, brush, {}), "A brush could not paint");
        for (int step = 1; step <= 40; ++step) {
            const float along = static_cast<float>(step) / 40.0f;
            (void)maker.continueGroundMaskStroke(
                Vec2 { 1.5f + 13.0f * along, y + 0.5f * std::sin(along * twoPi) });
        }
        verify(maker.endStroke(), "A brush left no paint");
    }
    const auto& splat = maker.editor().groundSplats().front();
    for (const Vec2 size : { Vec2 { 1920, 1080 }, Vec2 { 1280, 720 }, Vec2 { 640, 480 } }) {
        verify(SDL_SetWindowSize(window, static_cast<int>(size.x), static_cast<int>(size.y)), SDL_GetError());
        SDL_PumpEvents();
        VulkanRenderer renderer(window, root, scratch / "cache.bin", manifest, font,
            AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
        const auto extent = renderer.renderExtent();
        const Vec2 viewport { static_cast<float>(extent.width), static_cast<float>(extent.height) };
        const PresentationSettings settings;
        auto scene = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = maker.editor(), .settings = settings,
            .allowBoardExpansion = false,
        });
        scene.skyCloudsEnabled = false;
        renderer.waitForAssets(renderAssetRequirementsForFrame(scene));
        const auto layout = MakerView::layout(viewport);
        UiContext ui(font);
        const auto capture = [&](std::string_view name, SplatBrush brush, bool options, float wheel) {
            MakerView view;
            SplatBrushPreview preview;
            const MakerViewState state {
                .canUndo = true,
                .draftName = "Brushes",
                .panel = MakerPanel::GroundPaint,
                .groundPaint = { .maps = { &splat, 1 }, .paintingMask = true, .showBrushOptions = options,
                    .brush = brush, .stroke = preview.stroke(brush) },
            };
            for (int frame = 0; frame < 45; ++frame) {
                ui.beginFrame(viewport, {});
                ui.setSceneViewport(layout.board);
                (void)view.draw(ui, layout, state, {
                    .wheelY = frame == 1 ? wheel : 0.0f,
                    .wheelPosition = layout.palette.position + layout.palette.size * 0.5f,
                    .groundTexture = [&](std::string_view texture) { return manifest.findTextureIdByName(texture); },
                });
                ui.endFrame();
                renderer.beginDebugUiFrame();
                renderer.drawFrame(renderer.prepareFrame(scene), ui.drawData(), true);
                verify(!renderer.hasFatalFailure(), "The brush panel failed to render");
            }
            verify(ui.drawData().commands.size() < config::uiFrameCommandBudget / 2, "The brush panel draws too much");
            saveRippleEvidence(evidence / (std::to_string(extent.width) + "-" + std::string(name) + ".png"),
                renderer.captureRenderedFrame());
            std::cout << name << ": " << ui.drawData().commands.size() << " UI commands\n";
        };
        for (const auto& preset : splatBrushPresets) capture(preset.name, withSplatPreset({}, preset), false, 0.0f);
        capture("options", withSplatPreset({}, splatBrushPresets.back()), true, -14.0f);
        capture("fill", { .tool = SplatBrush::Tool::Fill }, true, 0.0f);
    }
}

enum class MakerCapture { Variations, GroupMotion, GuideMotion };

void verifyMakerVariationMenus(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache,
    const std::optional<std::filesystem::path>& evidence = std::nullopt,
    MakerCapture mode = MakerCapture::Variations)
{
    if (evidence) std::filesystem::create_directories(*evidence);
    const auto save = [&](std::string_view name, const ImageData& image) {
        if (evidence) saveRippleEvidence(*evidence / name, image);
    };
    // Rendering the real Maker UI to the renderer's capture target also works
    // when the Windows desktop cannot be captured by UI automation.
    const bool animated = mode != MakerCapture::Variations;
    const Vec2 large = animated ? Vec2 { 1280, 720 } : Vec2 { 1280, 900 };
    for (const Vec2 requested : { large, Vec2 { 640, 360 } }) {
        verify(SDL_SetWindowSize(window, static_cast<int>(requested.x),
            static_cast<int>(requested.y)), SDL_GetError());
        SDL_PumpEvents();
        VulkanRenderer renderer(window, root, cache, manifest, font,
            AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
        const auto extent = renderer.renderExtent();
        const Vec2 viewport { static_cast<float>(extent.width), static_cast<float>(extent.height) };
        verify(viewport == requested, "Maker variation capture has the wrong extent");
        const auto layout = MakerView::layout(viewport);
        UiContext ui(font);
        MakerView view;
        MakerSession maker;
        const PresentationSettings settings;
        auto sceneFrame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = maker.editor(), .settings = settings,
            .allowBoardExpansion = false,
        });
        sceneFrame.skyCloudsEnabled = false;
        renderer.waitForAssets(renderAssetRequirementsForFrame(sceneFrame));
        MakerViewState state {
            .brush = maker.editor().selectedTile(),
            .layer = maker.editor().activeLayer(),
            .layerCount = maker.editor().documentDepth(),
            .draftName = "Variation preview",
        };
        const float fit = std::min(viewport.x / 480.0f, viewport.y / 400.0f);
        const auto draw = [&](UiPointerInput pointer = {}, MakerViewInput input = {},
                              MakerOptions* options = nullptr, int percent = 100) {
            input.tileThumbnail = [&](TileType tile) { return renderer.makerTileThumbnail(tile); };
            input.rockThumbnail = [&](GroundBodySet rock) { return renderer.makerRockThumbnail(rock); };
            ui.beginFrame(viewport, pointer, animated ? 1.0f / 60.0f : 0.0f);
            if (options) {
                options->update(ui, viewport, 1.0f, percent, {}, 0);
                percent = options->percent();
                input.interactive = false;
            }
            const auto preview = options || percent != 100
                ? MakerView::layout(viewport, std::min(fit, percent / 100.0f)) : layout;
            ui.setSceneViewport(preview.board);
            const auto action = view.draw(ui, preview, state, input);
            if (options) options->draw(ui, fit);
            ui.endFrame();
            renderer.beginDebugUiFrame();
            renderer.drawFrame(renderer.prepareFrame(sceneFrame), ui.drawData(), true);
            verify(!renderer.hasFatalFailure(), "Maker variation UI failed to render");
            if (action.tile) {
                state.brush = *action.tile;
                state.tileDecoration.reset();
            }
            if (action.tileDecoration) state.tileDecoration = action.tileDecoration;
            if (action.randomTileVariation) state.randomTileVariation = *action.randomTileVariation;
            if (action.groundRock) state.groundRock = *action.groundRock;
            return action;
        };
        const auto capture = [&] {
            for (int repeat = 0; repeat < 3; ++repeat) (void)draw();
            return renderer.captureRenderedFrame();
        };
        const auto click = [&](Vec2 point) {
            return draw({ .position = point, .pressedAt = point, .releasedAt = point });
        };
        const auto search = [&](std::string_view query) {
            verify(view.focusTileSearch(), "Maker variation search could not take focus");
            auto* edit = view.activeTextEdit();
            verify(edit != nullptr, "Maker variation search has no text editor");
            edit->setText(query);
            (void)draw();
            view.blurTileSearch();
        };
        const auto panelBounds = [&] {
            const auto frontToBack = ui.drawData().commands | std::views::reverse;
            const auto panel = std::ranges::find_if(frontToBack,
                [](const UiDrawCommand& command) {
                    return command.kind == UiDrawKind::PanelPaper;
                });
            verify(panel != frontToBack.end() && view.variationMenuOpen(), "Maker variation panel was not drawn");
            verify(panel->panelPattern == UiPanelPattern::Plain,
                "The Maker variation popup requested printed paper");
            return panel->rect;
        };
        const auto verifyPlainPaper = [&](const ImageData& image, UiRect panel) {
            // The palette and variation popup both reserve a clear left margin.
            // Probe a long strip to catch faint repeating motifs and paper grain.
            const UiRect margin { panel.position + Vec2 { 3, 9 }, { 4, std::min(94.0f, panel.size.y - 18.0f) } };
            verify(patchColorRange(image, margin) <= 1,
                "The Maker panel has a printed pattern in its empty margin");
        };
        (void)draw();
        const auto& editorCommands = ui.drawData().commands;
        const auto palette = std::ranges::find(editorCommands, UiDrawKind::PanelPaper, &UiDrawCommand::kind);
        verify(palette != editorCommands.end() && palette->panelPattern == UiPanelPattern::Plain,
            "The Maker editor palette is missing its plain paper");
        verify(std::ranges::all_of(editorCommands, [](const UiDrawCommand& command) {
            return command.kind != UiDrawKind::LatticeSurface || command.lattice.shape == UiSurfaceShape::Plain;
        }), "A Maker editor control requested an ornamented border");
        const auto toolbarButton = std::ranges::find_if(editorCommands, [&](const UiDrawCommand& command) {
            return command.kind == UiDrawKind::LatticeSurface && command.rect.size.x >= 48 &&
                ui.contains(layout.toolbar, command.rect.position + command.rect.size * 0.5f);
        });
        verify(toolbarButton != editorCommands.end(), "No Maker toolbar button was drawn");
        const auto editorImage = renderer.captureRenderedFrame();
        verifyPlainPaper(editorImage, palette->rect);
        // Cross the old square's inner strokes in a corner clear of the label.
        // Extending to the outer boundary must still find the button outline.
        const Vec2 button = toolbarButton->rect.position;
        verify(patchColorRange(editorImage, { button + Vec2 { 2, 2 }, { 11, 4 } }) <= 1 &&
               patchColorRange(editorImage, { button + Vec2 { 2, 0 }, { 11, 6 } }) > 5,
            "The Maker toolbar button needs a plain fill and a visible outer border");
        const auto guideToggle = layout.palette.position + Vec2 { requested.x < 1000 ? 61.0f : 76.0f, 23 };
        const auto waitForThumbnail = [&](TileType tile) {
            for (int frame = 0; frame < 100 && renderer.makerTileThumbnail(tile).isNone(); ++frame) {
                (void)draw();
                SDL_Delay(5);
            }
        };
        state.brush = TileType::Wall;
        waitForThumbnail(state.brush);
        if (animated) {
            const bool guideMotion = mode == MakerCapture::GuideMotion;
            waitForThumbnail(TileType::FenceNorth);
            if (!guideMotion) {
                // Include thumbnails that enter the viewport as Basics folds.
                waitForThumbnail(TileType::Rogue);
                waitForThumbnail(TileType::Knight);
            }
            const std::string directory = guideMotion ? "guide-motion" : "group-motion";
            if (evidence) std::filesystem::create_directories(*evidence / directory);
            constexpr int toggle = 18, restore = 60, frames = 96;
            const Vec2 target = guideMotion ? guideToggle : layout.palette.position + Vec2 { 60, 88 + 14 };
            const VkRect2D sidebar {
                .offset = { 0, static_cast<int32_t>(layout.toolbar.size.y) },
                .extent = { static_cast<uint32_t>(layout.board.position.x),
                    static_cast<uint32_t>(layout.footer.position.y - layout.toolbar.size.y) },
            };
            // Sample the lower half above the tabs for the guide, or the rows
            // below Basics for a group. Avoid thumbnails and the scrollbar.
            const auto labelDifference = [&](const ImageData& a, const ImageData& b) {
                const Vec2 origin = layout.palette.position - Vec2 { 0, layout.toolbar.size.y };
                const float top = guideMotion ? layout.palette.size.y * 0.5f : 88 + 28 + 4;
                const float bottom = guideMotion ? layout.palette.size.y - 40 : 88 + 28 + 4 * 32;
                return difference(a, b, static_cast<uint32_t>(origin.x + 50),
                    static_cast<uint32_t>(origin.y + top),
                    static_cast<uint32_t>(origin.x + layout.palette.size.x - 32),
                    static_cast<uint32_t>(origin.y + bottom));
            };
            ImageData initial, moving, toggled;
            for (int index = 0; index < frames; ++index) {
                UiPointerInput pointer;
                if (index >= toggle - 10 && index <= restore + 4) pointer.position = target;
                pointer.down = (index >= toggle - 3 && index < toggle) ||
                    (index >= restore - 3 && index < restore);
                if (index == toggle - 3 || index == restore - 3) pointer.pressedAt = target;
                if (index == toggle || index == restore) pointer.releasedAt = target;
                const auto action = draw(pointer);
                verify(!action.tile && action.command == MakerCommand::None,
                    "Toggling the palette changed the editing tool");
                auto image = renderer.captureRenderedFrame(sidebar);
                save(directory + "/frame-" + std::to_string(1000 + index).substr(1) + ".png", image);
                if (index == 0) {
                    initial = std::move(image);
                } else if (index == toggle + 4) {
                    moving = std::move(image);
                } else if (index == restore - 4) {
                    toggled = std::move(image);
                    verify(labelDifference(initial, toggled) > 1.0,
                        guideMotion ? "The Wall guide did not open" : "Basics did not collapse");
                    verify(labelDifference(initial, moving) > 1.0 && labelDifference(toggled, moving) > 1.0,
                        guideMotion ? "The Wall guide skipped its opening animation" :
                                      "Basics skipped the intermediate collapse frame");
                } else if (index == restore + 4) {
                    verify(labelDifference(initial, image) > 1.0 && labelDifference(toggled, image) > 1.0,
                        guideMotion ? "The Wall guide skipped its closing animation" :
                                      "Basics skipped the intermediate expansion frame");
                } else if (index == frames - 1) {
                    verify(labelDifference(initial, image) < 1.0,
                        guideMotion ? "The Wall guide did not close" : "Basics did not return to its original layout");
                }
            }
            break;
        }
        const ImageData tiles = capture();
        const auto toggleGuide = [&] {
            const auto action = click(guideToggle);
            verify(!action.tile && action.command == MakerCommand::None,
                "Toggling the tile guide changed the editing tool");
            return capture();
        };
        const ImageData guide = toggleGuide();
        const auto paletteDifference = [&](const ImageData& first, const ImageData& second) {
            // Thumbnails arrive asynchronously. Compare the stable label column.
            const auto end = layout.palette.position + layout.palette.size;
            return difference(first, second,
                static_cast<uint32_t>(layout.palette.position.x + 50),
                static_cast<uint32_t>(layout.palette.position.y + 48),
                static_cast<uint32_t>(end.x),
                static_cast<uint32_t>(end.y - 40));
        };
        verify(paletteDifference(tiles, guide) > 1.0, "The tile guide did not appear");
        const ImageData restored = toggleGuide();
        verify(paletteDifference(tiles, restored) < 1.0, "The tile guide did not return space to the list");
        if (requested.x >= 1000) {
            // Sample the empty label margin where Rock meets End at 100%.
            // Both faces should stay flat right up to the one-pixel divider.
            const Vec2 seam = layout.palette.position + Vec2 { 120, 88 + 28 + 3 * 32 };
            verify(patchColorRange(restored, { seam - Vec2 { 0, 5 }, { 24, 5 } }) <= 1 &&
                   patchColorRange(restored, { seam + Vec2 { 0, 1 }, { 24, 5 } }) <= 1 &&
                   patchColorRange(restored, { seam, { 24, 2 } }) > 5,
                "The Maker tile group needs one thin divider without per-row shadows");
        }
        save(requested.x < 1000 ? "compact-tiles.png" : "tiles.png", restored);
        save(requested.x < 1000 ? "compact-guide.png" : "tile-guide.png", guide);
        MakerOptions options;
        const auto optionsCapture = [&](int percent) {
            (void)draw({}, {}, &options, percent);
            const auto commands = ui.drawData().commands | std::views::reverse;
            const auto popup = std::ranges::find(commands, UiDrawKind::PanelPaper, &UiDrawCommand::kind);
            verify(popup != commands.end() && popup->panelPattern == UiPanelPattern::Plain &&
                popup->rect.position.x > layout.palette.size.x, "Missing Maker options beside the palette");
            const auto image = renderer.captureRenderedFrame();
            verifyPlainPaper(image, popup->rect);
            save(requested.x < 1000 ? "compact-options.png" :
                (percent == 100 ? "maker-options.png" : "maker-options-large.png"), image);
            return popup->rect;
        };
        const auto optionsPanel = optionsCapture(150);
        if (requested.x >= 1000) {
            verify(optionsCapture(100) == optionsPanel, "Maker options moved with the editor scale");
            if (evidence) {
                const auto largePalette = MakerView::layout(viewport, 1.5f).palette;
                const auto hover = [&](const char* name, Vec2 local) {
                    (void)draw({ .position = largePalette.position + local * 1.5f }, {}, nullptr, 150);
                    save(name, renderer.captureRenderedFrame());
                };
                hover("hover-rock.png", { 85, 196 });
                hover("hover-properties.png", { largePalette.size.x / 1.5f * 0.59f, largePalette.size.y / 1.5f - 19 });
                // Leave Basics and Rails open around four consecutive collapsed headings.
                Vec2 header = layout.palette.position + Vec2 { 60, 88 + 28 + 4 * 32 + 6 + 14 };
                for (int group = 0; group < 4; ++group) {
                    (void)click(header);
                    header.y += 28 + 2;
                }
                waitForThumbnail(TileType::MinecartGate);
                save("tile-groups.png", capture());
                const auto captureGroups = [&](const char* name) {
                    (void)draw({}, {}, nullptr, 150);
                    const auto largeLayout = MakerView::layout(viewport, 1.5f);
                    save(name, renderer.captureRenderedFrame(VkRect2D {
                        .offset = { 0, static_cast<int32_t>(largeLayout.toolbar.size.y) },
                        .extent = { static_cast<uint32_t>(largeLayout.board.position.x),
                            static_cast<uint32_t>(largeLayout.footer.position.y - largeLayout.toolbar.size.y) },
                    }));
                };
                captureGroups("dropdowns-open.png");
                // Close Basics, Rails, Powerups and Decorations via their arrow ends.
                for (int group : { 0, 5, 6, 7 }) {
                    const Vec2 arrow { layout.palette.size.x - 32, 102.0f + 30.0f * group };
                    (void)click(layout.palette.position + arrow);
                }
                captureGroups("dropdowns-closed.png");
            }
        }
        state.tileDecoration = TileDecorations::Brush {
            .style = TileDecorations::Style::Grass, .quarterTurns = 1,
        };
        search("grass decorations");
        const Vec2 dot = layout.palette.position + Vec2 { layout.palette.size.x - 31, 135 };
        (void)click(dot);
        verify(view.variationMenuOpen(), "Grass variation dot did not open its popup");
        const ImageData grass = capture();
        const auto panel = panelBounds();
        verifyPlainPaper(grass, panel);
        const auto& popupCommands = ui.drawData().commands;
        verify(std::ranges::any_of(popupCommands, [&](const UiDrawCommand& command) {
            return command.kind == UiDrawKind::LatticeSurface && command.lattice.shape == UiSurfaceShape::Plain &&
                ui.contains(panel, command.rect.position + command.rect.size * 0.5f);
        }), "The variation choices are missing their plain controls");
        verify(std::ranges::all_of(popupCommands, [](const UiDrawCommand& command) {
            return command.kind != UiDrawKind::LatticeSurface || command.lattice.shape == UiSurfaceShape::Plain;
        }), "A variation option requested an ornamented border");
        verify(panel.position.x >= 0 && panel.position.y >= 0 &&
                panel.position.x + panel.size.x <= viewport.x &&
                panel.position.y + panel.size.y <= viewport.y,
            "Maker variation popup extends past the viewport");
        if (requested.x < 1000) {
            save("compact-orientations.png", grass);
            // Four layout choices and five mesh choices fit this viewport.
            // Keyboard navigation can still reach Random without changing rotation.
            for (int option = 0; option < 8; ++option)
                (void)draw({}, { .navigation = { .next = true } });
            const auto random = draw({}, { .navigation = { .activate = true } });
            verify(random.tileDecoration && random.tileDecoration->randomVariation,
                "Compact Maker popup could not select Random");
            verify(random.tileDecoration->quarterTurns == 1,
                "Choosing Random changed the decoration brush's manual rotation");
            save("compact-random.png", capture());
            continue;
        }
        save("grass-orientations.png", grass);
        const Vec2 cornerChoice = panel.position + Vec2 { 87, 81 };
        const auto corner = click(cornerChoice);
        verify(corner.tileDecoration &&
                corner.tileDecoration->layout == TileDecorations::Layout::Corner &&
                corner.tileDecoration->quarterTurns == 1,
            "Grass layout icon did not select the pictured corner while keeping rotation");
        const ImageData selectedCorner = capture();
        const auto x = static_cast<uint32_t>(cornerChoice.x);
        const auto y = static_cast<uint32_t>(cornerChoice.y);
        verify(difference(grass, selectedCorner, x - 18, y - 18, x + 18, y + 18) > 2.0,
            "Selected decoration layout has no visible GPU feedback");
        save("grass-corner-east.png", selectedCorner);
        verify(view.closeVariationMenu(), "Grass variation popup could not close");

        state.tileDecoration = TileDecorations::Brush {
            .style = TileDecorations::Style::Fence, .quarterTurns = 3,
        };
        search("wooden fence");
        (void)click(dot);
        verify(view.variationMenuOpen(), "Fence variation dot did not open its popup");
        (void)capture();
        const auto fencePanel = panelBounds();
        verify(fencePanel.size.y < 150,
            "Fence variation popup still contains redundant layout or rotation controls");
        const auto randomFence = click(fencePanel.position + Vec2 { 228, 80 });
        verify(randomFence.tileDecoration && randomFence.tileDecoration->randomVariation &&
                randomFence.tileDecoration->quarterTurns == 3,
            "Fence Random choice did not keep the manual rotation");
        save("fence-mesh.png", capture());
        verify(view.closeVariationMenu(), "Fence variation popup could not close");

        // Rock is chosen in the tile's menu, and tiles of different rock stand
        // side by side on one board without any splat map.
        PuzzleEditor rocks;
        rocks.newDocument(6, 5, false);
        const auto place = [&](TileType tile, GroundRock rock, std::initializer_list<GridPosition3> cells) {
            rocks.setSelectedTile(tile);
            rocks.setSelectedGroundRock(rock);
            for (const auto cell : cells) (void)rocks.paintCell(cell);
        };
        const auto tint = [](std::size_t index) { return groundRockColors[index].color; };
        // Paint the same columns across both cliff variants and the ground.
        // Adjacent Crags share maps but must keep independent tints.
        const std::array<GroundRock, 5> columns {{
            { GroundBodySet::Crags, tint(9) }, { GroundBodySet::Crags, tint(2) },
            { GroundBodySet::Ledges, tint(4) }, { GroundBodySet::Boulders, tint(8) },
            { GroundBodySet::Earth, tint(1) },
        }};
        for (int column = 1; column <= static_cast<int>(columns.size()); ++column) {
            const auto rock = columns[column - 1];
            place(TileType::Ground, rock, { { column, 4, 0 }, { column, 3, 0 } });
            place(TileType::CliffWall, rock, { { column, 1, 1 } });
            place(TileType::CliffWall02, rock, { { column, 2, 1 } });
        }
        sceneFrame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = rocks, .settings = settings, .allowBoardExpansion = false,
        });
        sceneFrame.skyCloudsEnabled = false;
        // Even, white light, so the tints read as they were chosen.
        sceneFrame.lighting = {
            .sun = { .direction = normalize(Vec3 { -0.35f, 0.65f, 0.9f }), .color = { 1, 1, 1 }, .intensity = 1.4f },
            .ambient = { .color = { 1, 1, 1 }, .intensity = 0.7f },
        };
        for (const auto& tile : sceneFrame.tiles) {
            if (!tile.groundBody) continue;
            const auto rock = columns.at(tile.cell.x - 1);
            const std::string name(groundBodyTextureNames[static_cast<std::size_t>(rock.body)]);
            const auto& maps = tile.groundSplat;
            verify(tile.groundBodyCliff == (tile.cell.z == 1) && maps &&
                    maps->body == rock.body && maps->rockColor == rock.color &&
                    maps->rock == manifest.textureIdByName(name) &&
                    maps->rockNormal == manifest.textureIdByName(name + "Normal") &&
                    maps->rockOrm == manifest.textureIdByName(name + "Orm") &&
                    maps->rockHeight == manifest.textureIdByName(name + "Height"),
                "Maker rendered a different rock, tint or map set than was painted");
        }
        verify(std::ranges::count_if(sceneFrame.tiles, &RenderFrameData::Tile::groundBody) == 4 * std::ssize(columns),
            "A painted ground or cliff tile fell back to Classic");
        renderer.waitForAssets(renderAssetRequirementsForFrame(sceneFrame));
        state.tileDecoration.reset();
        state.brush = TileType::Ground;
        search("ground");
        (void)click(dot);
        for (const GroundBodySet rock : groundBodySets) {
            for (int frame = 0; rock != GroundBodySet::Classic && frame < 200 &&
                 renderer.makerRockThumbnail(rock).isNone(); ++frame) {
                (void)draw();
                SDL_Delay(5);
            }
            verify(rock == GroundBodySet::Classic || !renderer.makerRockThumbnail(rock).isNone(),
                "A rock type has no picture");
        }
        for (const TileType tile : makerPaletteVariants::tileVariants(TileType::Ground)) waitForThumbnail(tile);
        save("rock-classic.png", capture());
        const Vec2 rockMenu = panelBounds().position;
        verify(click(rockMenu + Vec2 { 137, 81 }).groundRock.has_value(), "Crags could not be chosen");
        (void)click(rockMenu + Vec2 { 116, 146 });
        verify((state.groundRock == GroundRock { GroundBodySet::Crags, tint(2) }), "Slate could not be chosen");
        save("rock-crags-slate.png", capture());
        verify(view.closeVariationMenu(), "Ground variation popup could not close");
        state.brush = TileType::CliffWall;
        search("cliff wall");
        (void)click(dot);
        verify(view.variationMenuOpen(), "Cliff Wall variation dot did not open its popup");
        for (const TileType tile : makerPaletteVariants::tileVariants(TileType::CliffWall)) waitForThumbnail(tile);
        save("rock-cliffs.png", capture());
        verify(view.closeVariationMenu(), "Cliff Wall variation popup could not close");
        state.brush = TileType::Ground;
        state.groundRock = {};

        state.tileDecoration = TileDecorations::Brush { .style = TileDecorations::Style::Kelp };
        search("underwater");
        save("underwater-palette.png", capture());
        search("kelp");
        (void)click(dot);
        verify(view.variationMenuOpen(), "Kelp variation dot did not open its popup");
        save("underwater-kelp.png", capture());
        verify(panelBounds().size.y < 150,
            "An underwater piece fills its tile, so its popup should offer no edge layouts");
        verify(view.closeVariationMenu(), "Kelp variation popup could not close");

        state.tileDecoration.reset();
        state.brush = TileType::BeamEmitterBlueWest;
        search("beam orange");
        (void)click(dot);
        verify(view.variationMenuOpen(), "Beam variation dot did not open its popup");
        const ImageData beams = capture();
        const auto beamPanel = panelBounds();
        verify(beamPanel.size.y < 150,
            "Beam variation popup still contains redundant direction controls");
        const auto channel = [&](Vec2 point, std::size_t color) {
            const std::size_t index = (static_cast<std::size_t>(point.y) * beams.width +
                static_cast<std::size_t>(point.x)) * 4 + color;
            return std::to_integer<int>(beams.rgba[index]);
        };
        const Vec2 green = beamPanel.position + Vec2 { 29, 73 };
        const Vec2 orange = beamPanel.position + Vec2 { 77, 73 };
        const Vec2 blue = beamPanel.position + Vec2 { 173, 73 };
        const Vec2 red = beamPanel.position + Vec2 { 276, 80 };
        const Vec2 redRight = red + Vec2 { 13, 0 };
        verify(channel(green, 1) > channel(green, 0) + 25 &&
                channel(orange, 0) > channel(orange, 2) + 25 &&
                channel(blue, 2) > channel(blue, 0) + 25 &&
                channel(red, 0) > channel(red, 1) + 25 &&
                channel(redRight, 0) > channel(redRight, 1) + 25,
            "Beam color swatches are not visibly distinct in the GPU capture");
        save("beam-colors.png", beams);
        const auto redAction = click(redRight);
        verify(redAction.tile == TileType::BeamEmitterRedWest,
            "The right side of the red beam swatch is clipped or cannot be selected");
        const auto orangeAction = click(beamPanel.position + Vec2 { 84, 80 });
        verify(orangeAction.tile == TileType::BeamEmitterOrangeWest,
            "Beam color selection did not retain the chosen direction");
        verify(view.closeVariationMenu(), "Beam variation popup could not close");

        state.brush = TileType::GroundRock04;
        state.quarterTurns = 2;
        search("ground");
        (void)click(dot);
        verify(view.variationMenuOpen(), "Ground variation dot did not open its popup");
        const auto* ground = editorTilePalette::groupFor(TileType::Ground);
        verify(ground != nullptr, "Ground variants are missing from the tile palette");
        bool loaded = false;
        for (int frame = 0; frame < 100 && !loaded; ++frame) {
            loaded = std::ranges::all_of(ground->variants(), [&](TileType tile) {
                return !renderer.makerTileThumbnail(tile).isNone();
            });
            (void)draw();
            if (!loaded) SDL_Delay(5);
        }
        verify(loaded, "Ground variant thumbnails did not finish loading");
        const ImageData groundImage = capture();
        const auto groundPanel = panelBounds();
        verify(std::ranges::count_if(ui.drawData().commands, [&](const UiDrawCommand& command) {
            return command.kind == UiDrawKind::TextureImage &&
                ui.contains(groundPanel, command.rect.position + command.rect.size * 0.5f);
        }) >= 10, "Ground variation popup did not draw all ten staged thumbnails");
        save("ground-variations.png", groundImage);
        const auto randomGround = click(groundPanel.position + Vec2 { 137, 295 });
        verify(randomGround.randomTileVariation == true &&
                randomGround.tile == TileType::GroundRock04,
            "Ground variation popup could not select the Random mesh brush");
        save("ground-random.png", capture());
        const auto fixedGround = click(groundPanel.position + Vec2 { 87, 195 });
        verify(fixedGround.randomTileVariation == false &&
                fixedGround.tile == TileType::GroundRock02,
            "Choosing a fixed ground mesh did not disable Random");
        verify(view.closeVariationMenu(), "Ground variation popup could not close");

        state.brush = TileType::ConveyorLeft;
        search("conveyor");
        const auto conveyor = click(dot);
        verify(!view.variationMenuOpen() && conveyor.tile == TileType::ConveyorLeft,
            "A rotation-only tile still has a variation submenu");
    }
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a Maker variation popup error");
}

void verifyMakerOverworldProjection(VulkanRenderer& renderer,
    const AssetManifest& manifest, UiRect viewport, FontAtlas& font)
{
    MakerSession maker;
    verify(maker.newOverworldDraft(9, 7), "Could not create the overworld fixture");
    maker.selectTile(TileType::Player);
    verify(maker.beginStroke({ 1, 1 }) && maker.endStroke(),
        "Could not place the fixture Lorekeeper");
    verify(maker.setCameraAngles(CameraAngles { 48.0f, -25.0f }),
        "Could not set the fixture board camera");
    maker.selectTile(TileType::Wall);

    const PresentationSettings settings;
    auto activeFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = maker.editor(), .settings = settings,
        .allowBoardExpansion = false, .overworldScreen = maker.currentScreenId(),
        .allowOverworldScreenExpansion = maker.showFullOverworld(),
    });
    activeFrame.cameraExtent = RenderFrameData::CameraExtent { -1, -1, -1, 11, 9, 3 };
    const auto prepared = renderer.prepareFrame(std::move(activeFrame));
    constexpr GridPosition3 newCell { 9, 2, 1 };
    const auto cursor = renderer.projectToPixels(prepared, { 9.5f, 2.5f, 2.0f }, viewport);
    verify(cursor.has_value(), "The empty adjacent screen lies outside the native board viewport");
    verify(!renderer.pickIsoGridCell(prepared, *cursor, viewport),
        "The empty adjacent cell unexpectedly has pick geometry");
    const auto picked = renderer.pickIsoGridCellOnPlane(prepared, *cursor, viewport,
        static_cast<int>(maker.editor().activeLayer()));
    verify(picked == newCell && maker.previewCell(*picked, MakerSession::StrokeMode::Brush) == newCell,
        "Empty overworld space did not resolve to the adjacent brush cell");

    verify(maker.beginStroke(*picked, MakerSession::StrokeMode::Brush) && maker.endStroke(),
        "Painting the empty adjacent cell did not create an overworld screen");
    const auto& layout = maker.overworldLayout();
    verify(layout.screens.size() == 2, "An adjacent brush stroke must create exactly one screen");
    const auto adjacent = std::ranges::find(layout.screens, OverworldSlot { 1, 0 }, &OverworldScreenSpec::slot);
    verify(adjacent != layout.screens.end(), "The new screen was created in the wrong slot");
    const auto* definition = maker.overworldDefinition(adjacent->id);
    verify(definition && charToTileType(definition->layers[1][2][0]) == TileType::Wall,
        "The new screen did not contain the tile that created it");

    const std::array neighbors { RenderFrameBuilder::EditorInput::OverworldNeighbor {
        .screen = adjacent->id, .origin = { 9, 0 }, .width = 9, .height = 7, .definition = definition,
    } };
    auto shown = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = maker.editor(), .settings = settings,
        .allowBoardExpansion = false, .overworldScreen = maker.currentScreenId(), .overworldNeighbors = neighbors,
    });
    verify(std::ranges::any_of(shown.tiles, [&](const RenderFrameData::Tile& tile) {
        return tile.cell == newCell && !tile.pickOnly && !tile.isEditorPreview;
    }), "The new screen's tile was not included in its neighboring editor frame");

    shown.cameraExtent = RenderFrameData::CameraExtent { 0, 0, 0, 18, 7, 2 };
    const auto twoScreens = renderer.prepareFrame(std::move(shown));
    const auto project = [&](Vec3 point) { return renderer.projectToPixels(twoScreens, point, viewport); };
    const auto extent = renderer.renderExtent();
    const Vec2 size { static_cast<float>(extent.width), static_cast<float>(extent.height) };
    UiContext ui(font);
    ui.beginFrame(size, UiPointerInput {});
    ui.rect({ {}, size }, { 0, 0, 0, 1 });
    drawMakerScreenBoundaries(ui, viewport, maker, 1.0f, project);
    ui.endFrame();
    renderer.beginDebugUiFrame();
    renderer.drawFrame(twoScreens, ui.drawData(), true);
    const auto image = renderer.captureRenderedFrame();
    const auto greenAt = [&](Vec3 point) {
        const auto pixel = project(point);
        verify(pixel && pixel->x >= 0 && pixel->y >= 0 &&
            pixel->x < image.width && pixel->y < image.height, "Projected boundary sample is outside the capture");
        const auto index = static_cast<std::size_t>(pixel->y) * image.width + static_cast<std::size_t>(pixel->x);
        return std::to_integer<int>(image.rgba.at(4 * index + 1));
    };
    for (const float y : { 1.5f, 3.5f, 5.5f }) {
        verify(greenAt({ 9.0f, y, 1.0f }) > 100, "The shared screen boundary is missing in the GPU capture");
        verify(greenAt({ 8.0f, y, 1.0f }) < 10, "The boundary covers a grid line inside the screen");
    }
    const auto playtest = maker.buildOverworldPlaytestMap();
    verify(playtest && playtest->screens().size() == 2 &&
            playtest->board().tileAt(newCell) == TileType::Wall,
        "Test Play did not compose the two authored overworld screens");
}

void verifyMakerOverworldNeighborPicking(VulkanRenderer& renderer,
    const AssetManifest& manifest, UiRect viewport)
{
    constexpr Vec3 blue { 0.14f, 0.46f, 0.89f };
    constexpr Vec3 orange { 0.91f, 0.32f, 0.10f };
    constexpr GridPosition3 here { 2, 2, 1 };
    constexpr GridPosition3 northLocal { 3, 3, 1 };
    constexpr GridPosition3 north { 3, -4, 1 };
    constexpr GridPosition3 other { 7, 2, 1 };
    constexpr GridPosition3 selector { 7, -3, 1 };
    const auto makeScreen = [] {
        return Puzzle::Definition {
            .layers = {
                std::vector<std::string>(7, std::string(9, tileTypeToChar(TileType::Ground))),
                std::vector<std::string>(7, std::string(9, tileTypeToChar(TileType::Air))),
            },
        };
    };
    auto center = makeScreen();
    center.layers[1][2][2] = tileTypeToChar(TileType::PortalEast);
    center.portals.push_back({ .cell = here, .color = blue, .overworldPair = 1 });
    center.cameraAngles = CameraAngles { 30.0f, 0.0f };
    auto neighbor = makeScreen();
    neighbor.layers[1][3][3] = tileTypeToChar(TileType::PortalSouth);
    neighbor.layers[1][2][7] = tileTypeToChar(TileType::PortalNorth);
    neighbor.portals.push_back({ .cell = northLocal, .color = blue, .overworldPair = 1 });
    neighbor.portals.push_back({ .cell = other, .color = blue });
    neighbor.selectors.push_back({ .id = 1, .cell = { 7, 4, 1 }, .draftName = "Neighbor Puzzle" });
    const std::array neighbors { RenderFrameBuilder::EditorInput::OverworldNeighbor {
        .screen = 2, .origin = { 0, -7 }, .width = 9, .height = 7, .definition = &neighbor,
    } };

    PuzzleEditor editor;
    editor.enableExplicitLinkEditing();
    editor.loadOverworldDraft(std::move(center), 1);
    const PresentationSettings settings;
    const auto build = [&](bool pickNeighbors) {
        auto frame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = settings,
            .allowBoardExpansion = false, .overworldScreen = 1, .overworldNeighbors = neighbors,
            .linkColorPreview = RenderFrameBuilder::EditorInput::LinkColorPreview {
                .kind = RenderFrameBuilder::EditorInput::LinkColorPreview::Kind::Portal,
                .original = blue, .color = orange, .overworldPortalPair = 1,
            },
            .pickOverworldPortals = pickNeighbors,
            .pickOverworldSelectors = pickNeighbors,
        });
        frame.cameraExtent = RenderFrameData::CameraExtent { -1, -8, -1, 11, 16, 3 };
        return frame;
    };

    auto frame = build(true);
    const auto checkTint = [&](GridPosition3 cell, Vec3 color) {
        const auto aperture = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
            return tile.portalAperture && tile.cell == cell;
        });
        verify(aperture != frame.tiles.end() &&
                Vec3 { aperture->color.x, aperture->color.y, aperture->color.z } == color,
            "Portal color preview did not follow the explicit pair");
    };
    checkTint(here, orange);
    checkTint(north, orange);
    checkTint({ other.x, other.y - 7, other.z }, blue);

    const auto prepared = renderer.prepareFrame(std::move(frame));
    const auto northCursor = renderer.projectToPixels(prepared, { 3.5f, -3.0f, 1.8f }, viewport);
    const auto activeCursor = renderer.projectToPixels(prepared, { 3.0f, 2.5f, 1.8f }, viewport);
    verify(northCursor && activeCursor, "Portal fixture did not fit in the native viewport");
    verify(renderer.pickIsoPortalCell(prepared, *northCursor, viewport) == north,
        "The visible northern portal aperture could not be selected");
    verify(renderer.pickIsoPortalCell(prepared, *activeCursor, viewport) == here,
        "The active screen's portal aperture could not be selected");
    verify(renderer.pickIsoGridCell(prepared, *northCursor, viewport) != north,
        "The ordinary active-screen picker unexpectedly included the neighbor");
    const auto selectorCursor = renderer.projectToPixels(prepared, { 7.5f, -2.5f, 1.05f }, viewport);
    verify(selectorCursor && renderer.pickIsoGridCell(prepared, *selectorCursor, viewport) == selector,
        "The visible neighboring Puzzle Selector could not be selected");
    const auto passive = renderer.prepareFrame(build(false));
    verify(!renderer.pickIsoPortalCell(passive, *northCursor, viewport),
        "A passive neighboring portal became selectable");
    verify(renderer.pickIsoGridCell(passive, *selectorCursor, viewport) != selector,
        "A passive neighboring Puzzle Selector became selectable");
}

void verifyMakerViewportNavigation(VulkanRenderer& renderer,
    const AssetManifest& manifest, UiRect viewport)
{
    MakerSession maker;
    verify(maker.newDraft(10, 8), "Could not create the viewport fixture");
    maker.selectTile(TileType::Wall);
    verify(maker.beginStroke({ 4, 3 }) && maker.endStroke(), "Could not paint the viewport fixture wall");
    verify(maker.setCameraAngles(CameraAngles { 40.0f, -22.0f }), "Could not set an authored camera for the fixture");
    const auto authored = maker.editor().documentDefinition();

    MakerViewportCamera camera;
    const PresentationSettings settings;
    const auto prepare = [&] {
        auto frame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = maker.editor(), .settings = settings,
            .allowBoardExpansion = false,
        });
        frame.cameraExtent = RenderFrameData::CameraExtent { -1, -1, -1, 12, 10, 3 };
        camera.apply(frame);
        return renderer.prepareFrame(std::move(frame));
    };
    const auto project = [&](const VulkanRenderer::PreparedFrame& frame, Vec3 point) {
        const auto pixel = renderer.projectToPixels(frame, point, viewport);
        verify(pixel.has_value(), "Could not project the Maker viewport fixture point");
        return *pixel;
    };
    constexpr Vec3 wallTop { 4.5f, 3.5f, 2.0f };
    constexpr Vec3 adjacentTop { 5.5f, 3.5f, 2.0f };
    constexpr GridPosition3 wall { 4, 3, 1 };
    const auto initial = prepare();
    const Vec2 anchor = project(initial, wallTop);
    const float originalSpacing = length(project(initial, adjacentTop) - anchor);

    camera.zoom(2.0f, anchor, viewport);
    const auto zoomed = prepare();
    verify(length(project(zoomed, wallTop) - anchor) < 0.02f,
        "Zooming moved the world point beneath the cursor");
    verify(length(project(zoomed, adjacentTop) - anchor) > originalSpacing * 1.4f,
        "Zoom did not enlarge the board");
    constexpr Vec2 pan { 31.0f, -16.0f };
    camera.pan(pan, viewport.size);
    const auto panned = prepare();
    const Vec2 moved = project(panned, wallTop);
    verify(length(moved - anchor - pan) < 0.02f, "Pan did not follow the pointer's displacement");
    verify(renderer.pickIsoGridCell(panned, moved, viewport) == wall,
        "Ordinary tile picking broke after pan and zoom");
    verify(renderer.pickIsoGridCellOnPlane(panned, moved, viewport, wall.z) == wall,
        "Plane picking broke after pan and zoom");

    camera.toggleTopDown();
    camera.frameSelection(wall, { 5, 4, 1 });
    const auto framed = prepare();
    verify(framed.cameraForward.z < -0.999f, "The top-down toggle did not produce an overhead view");
    verify(length(project(framed, { 5.0f, 4.0f, 2.0f }) - viewport.position - viewport.size * 0.5f) < 0.02f,
        "Frame Selection did not center the selected rectangle");
    verify(length(project(framed, adjacentTop) - project(framed, wallTop)) > originalSpacing * 2.0f,
        "Frame Selection did not fit the selected rectangle instead of the whole board");
    verify(renderer.pickIsoGridCell(framed, project(framed, wallTop), viewport) == wall,
        "The top-down view did not pick the framed tile");

    camera.resetFraming();
    verify(camera.topDown(), "Resetting the frame changed the chosen view angle");
    camera.toggleTopDown();
    const auto restored = prepare();
    verify(length(project(restored, wallTop) - anchor) < 0.02f,
        "Returning to the authored isometric view did not restore the original framing");
    verify(maker.editor().documentDefinition() == authored, "Viewport navigation changed authored draft data");
}

void verifyMakerWiringProjection(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, AssetManifest manifest, const std::filesystem::path& cache,
    const std::optional<std::filesystem::path>& evidence)
{
    if (evidence) {
        // Show the entire sidebar when comparing the two properties panels.
        verify(SDL_SetWindowSize(window, 1280, 720), SDL_GetError());
        SDL_PumpEvents();
    }
    const auto boardCapture = evidence
        ? manifest.addTexture({ .name = "MakerBoardCapture", .path = manifest.textures().front().path,
              .filter = TextureFilter::Linear })
        : noTexture;
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    if (evidence) {
        // Publish the upload during the following frames so the texture is
        // ready to receive the captured board when we compose the screenshot.
        RenderAssetRequirements textures;
        textures.requireTexture(boardCapture);
        renderer.waitForAssets(textures);
    }
    PuzzleEditor editor;
    editor.enableExplicitLinkEditing();
    editor.newDocument(9, 8, false);
    const GridPosition3 gate { 6, 2, 1 };
    const GridPosition3 plate { 4, 4, 1 };
    const GridPosition3 portal { 2, 5, 1 };
    verify(editor.setCell(gate, TileType::Gate), "Could not place the fixture gate");
    verify(editor.setCell(plate, TileType::PressurePlate), "Could not place the fixture plate");
    verify(editor.setCell(portal, TileType::PortalSouth), "Could not place the fixture portal");
    using Endpoint = PuzzleEditor::LinkEndpoint;
    using Kind = PuzzleEditor::LinkEndpointKind;
    const Endpoint gateEndpoint { gate, Kind::Device };
    verify(editor.connectLinkEndpoints({ plate, Kind::Source }, gateEndpoint),
        "Could not wire the fixture plate to the gate");
    constexpr Vec3 committedColor { 0.04f, 0.12f, 0.9f };
    constexpr Vec3 candidateColor { 0.93f, 0.08f, 0.04f };
    verify(editor.recolorLinkGroup(gateEndpoint, committedColor),
        "Could not set the fixture's committed link color");
    const PresentationSettings settings;
    const auto prepared = renderer.prepareFrame(RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = settings, .allowBoardExpansion = false,
    }));
    constexpr UiRect nativeViewport { { 228.0f, 74.0f }, { 400.0f, 225.0f } };
    const auto check = [&](Vec3 anchor, GridPosition3 cell) {
        const auto pixel = renderer.projectToPixels(prepared, anchor, nativeViewport);
        verify(pixel.has_value(), "Could not project a Maker link endpoint");
        verify(renderer.pickIsoGridCell(prepared, *pixel, nativeViewport) == cell,
            "The link marker misses its native board pick target");
    };
    check({ 6.5f, 2.5f, 1.55f }, gate);
    check({ 4.5f, 4.5f, 1.01f }, plate);
    check({ 2.5f, 6.0f, 1.80f }, portal);

    const GridPosition3 lower { 4, 3, 1 };
    const GridPosition3 upper { 4, 3, 2 };
    verify(editor.setCell(lower, TileType::RotatorCounterClockwise), "Could not place a lower endpoint");
    verify(editor.setCell(upper, TileType::Wall), "Could not place an occluding upper tile");
    editor.setActiveLayer(lower.z);
    const auto isolated = renderer.prepareFrame(RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = settings, .allowBoardExpansion = false,
        .isolateActiveLayer = true,
    }));
    const auto lowerMarker = renderer.projectToPixels(isolated, { 4.5f, 3.5f, 1.04f }, nativeViewport);
    verify(lowerMarker && renderer.pickIsoGridCell(isolated, *lowerMarker, nativeViewport) == lower,
        "Layer isolation did not expose the lower endpoint");
    verify(!editor.layerLocked(), "Layer isolation modified the editor document");

    // Draw the board itself without labels or swatches. Fix the camera above
    // the two endpoints so a pixel check can isolate each visible surface.
    editor.markDraftSaved();
    const auto committed = editor.documentDefinition();
    const auto history = editor.historyStats();
    using Preview = RenderFrameBuilder::EditorInput::LinkColorPreview;
    const VkExtent2D extent = renderer.renderExtent();
    const UiRect viewport { {}, { static_cast<float>(extent.width), static_cast<float>(extent.height) } };
    UiDrawData ui;
    ui.viewportSize = viewport.size;
    std::optional<Vec2> gateCenter;
    std::optional<Vec2> plateCenter;
    const auto render = [&](std::optional<Preview> preview) {
        auto frame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = editor, .settings = settings,
            .allowBoardExpansion = false, .linkColorPreview = preview,
        });
        frame.skyCloudsEnabled = false;
        frame.cameraOverride = RenderFrameData::CameraOverride {
            .position = { 4.5f, 4.0f, 10.0f }, .forward = { 0.0f, 0.0f, -1.0f },
            .verticalFovDegrees = 48.0f,
        };
        renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
        for (int repeat = 0; repeat < 3; ++repeat) {
            const auto preparedFrame = renderer.prepareFrame(frame);
            gateCenter = renderer.projectToPixels(preparedFrame, { 6.5f, 2.5f, 1.97f }, viewport);
            plateCenter = renderer.projectToPixels(preparedFrame, { 4.5f, 4.5f, 1.05f }, viewport);
            renderer.beginDebugUiFrame();
            renderer.drawFrame(preparedFrame, ui);
            verify(!renderer.hasFatalFailure(), "Link color preview frame failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    const auto baseline = render(std::nullopt);
    const auto preview = render(Preview {
        .kind = Preview::Kind::Device, .original = committedColor, .color = candidateColor,
    });
    const auto restored = render(std::nullopt);
    const auto localDifference = [&](const ImageData& right, std::optional<Vec2> center) {
        constexpr uint32_t radius = 8;
        constexpr float radiusPixels = static_cast<float>(radius);
        verify(center && center->x >= radiusPixels && center->y >= radiusPixels &&
                center->x + radiusPixels <= static_cast<float>(baseline.width) &&
                center->y + radiusPixels <= static_cast<float>(baseline.height) &&
                baseline.width == right.width && baseline.height == right.height,
            "Link color pixel sample fell outside the rendered board");
        const auto x = static_cast<uint32_t>(center->x);
        const auto y = static_cast<uint32_t>(center->y);
        return difference(baseline, right, x - radius, y - radius, x + radius, y + radius);
    };
    const double gateChange = localDifference(preview, gateCenter);
    const double plateChange = localDifference(preview, plateCenter);
    std::cout << "Maker link color preview: gate change=" << gateChange
              << ", plate change=" << plateChange << '\n';
    verify(gateChange > 2.0, "Live preview did not recolor the displayed gate");
    verify(plateChange > 2.0, "Live preview did not recolor the displayed pressure plate");
    verify(localDifference(restored, gateCenter) < 0.1 && localDifference(restored, plateCenter) < 0.1,
        "Clearing the live preview did not restore the displayed link colors");
    const auto afterPreview = editor.historyStats();
    verify(!editor.dirty() && editor.documentDefinition() == committed &&
            afterPreview.undoRecords == history.undoRecords && afterPreview.redoRecords == history.redoRecords,
        "Live preview changed the Maker document or its edit history");

    editor.newDocument(6, 6, false);
    editor.addLayerAbove();
    editor.addLayerAbove();
    const GridPosition3 elevator { 3, 3, 1 };
    verify(editor.setCell(elevator, TileType::Elevator), "Could not place the fixture elevator");
    const std::array stops { 1, 3 };
    auto shaftFrame = RenderFrameBuilder::buildEditor({
        .manifest = manifest, .editor = editor, .settings = settings, .allowBoardExpansion = false,
        .elevatorRoutePreview = RenderFrameBuilder::EditorInput::ElevatorRoutePreview { elevator, stops },
    });
    shaftFrame.cameraOverride = RenderFrameData::CameraOverride {
        .position = { 7.5f, -5.0f, 5.8f }, .forward = normalize(Vec3 { -4.0f, 8.5f, -3.3f }),
        .verticalFovDegrees = 40.0f,
    };
    const auto layout = MakerView::layout(viewport.size);
    const auto shaftViewport = MakerView::sceneViewport(layout.board, viewport.size);
    renderer.waitForAssets(renderAssetRequirementsForFrame(shaftFrame));
    const auto shaftScene = renderer.prepareFrame(shaftFrame);
    const auto project = [&](Vec3 top) { return renderer.projectToPixels(shaftScene, top, shaftViewport); };
    FrameArena shaftArena("test", 4096);
    const auto layers = projectMakerElevatorShaft(shaftArena, elevator, editor.documentDepth(), shaftViewport, project);
    verify(!makerElevatorShaftNeedsElevation(layers, layout.scale), "The fixture shaft is not selectable");
    verify(renderer.pickIsoGridCell(shaftScene, *layers[elevator.z], shaftViewport) == elevator,
        "The shaft marker misses the rendered elevator");
    // Native Maker blits the tonemapped world into its viewport, then draws
    // the UI. Readback sees that world before the blit. Map the marker into
    // the source image and measure actual platform pixels against bare terrain.
    ui.sceneViewport = shaftViewport;
    const auto captureWorld = [&](const VulkanRenderer::PreparedFrame& board) {
        renderer.beginDebugUiFrame();
        renderer.drawFrame(board, ui);
        verify(!renderer.hasFatalFailure(), "The elevator fixture failed to render");
        return renderer.captureRenderedFrame();
    };
    const auto platforms = captureWorld(shaftScene);
    auto bareFrame = shaftFrame;
    const auto omitted = std::ranges::remove(bareFrame.tiles, manifest.modelForTile(TileType::Elevator),
        &RenderFrameData::Tile::model);
    bareFrame.tiles.erase(omitted.begin(), omitted.end());
    const auto bare = captureWorld(renderer.prepareFrame(std::move(bareFrame)));
    for (const int layer : stops) {
        const Vec2 local = *layers[layer] - shaftViewport.position;
        const auto x = static_cast<uint32_t>(local.x * static_cast<float>(platforms.width) / shaftViewport.size.x);
        const auto y = static_cast<uint32_t>(local.y * static_cast<float>(platforms.height) / shaftViewport.size.y);
        constexpr uint32_t radius = 3;
        verify(x >= radius && y >= radius && x + radius <= platforms.width && y + radius <= platforms.height,
            "The marker sample falls outside the board");
        verify(difference(platforms, bare, x - radius, y - radius, x + radius, y + radius) > 4.0,
            "A shaft marker misses the visible pixels of its platform");
    }
    if (evidence) {
        std::filesystem::create_directories(*evidence);
        // The capture target precedes the native swapchain blit. Reproduce
        // that blit into the destination rectangle before drawing the real UI.
        verify(renderer.updateTexture(boardCapture, platforms), "Could not upload the board capture");
        UiContext placementUi(font);
        MakerView view;
        view.beginElevatorPlacement();
        placementUi.beginFrame(viewport.size, {}, false, false);
        placementUi.rect(viewport, { 0.012f, 0.015f, 0.019f, 1.0f });
        placementUi.textureImage(shaftViewport, boardCapture);
        (void)view.drawElevatorPlacement(placementUi, layout, {
            .scene = shaftViewport, .cell = elevator, .layerCount = editor.documentDepth(),
            .projectedLayers = layers, .selectedLayer = stops.back(),
        });
        placementUi.endFrame();
        renderer.beginDebugUiFrame();
        renderer.drawFrame(renderer.prepareFrame(RenderFrameData {}), placementUi.drawData(), true);
        verify(!renderer.hasFatalFailure(), "The elevator placement view failed to render");
        saveRippleEvidence(*evidence / "elevator-place-stops.png", renderer.captureRenderedFrame());

        const auto captureProperties = [&](MakerPanel panel, const char* file,
                                           std::optional<BoardWater> water = std::nullopt) {
            placementUi.beginFrame(viewport.size, {}, false, false);
            placementUi.textureImage(shaftViewport, boardCapture);
            (void)view.draw(placementUi, layout, {
                .brush = TileType::Elevator,
                .layer = static_cast<uint32_t>(elevator.z),
                .layerCount = editor.documentDepth(),
                .panel = panel,
                .tilePanel = { .cell = elevator, .tile = TileType::Elevator,
                    .elevatorOtherLayer = stops.back(), .rotationQuarterTurns = 0U },
                .levelPanel = { .water = water, .hasBoardWater = water.has_value() },
            }, {
                // The water section is at the end of the panel.
                .wheelY = water ? -20.0f : 0.0f,
                .wheelPosition = layout.palette.position + layout.palette.size * 0.5f,
            });
            placementUi.endFrame();
            renderer.beginDebugUiFrame();
            renderer.drawFrame(renderer.prepareFrame(RenderFrameData {}), placementUi.drawData(), true);
            verify(!renderer.hasFatalFailure(), "The properties panel failed to render");
            saveRippleEvidence(*evidence / file, renderer.captureRenderedFrame());
        };
        captureProperties(MakerPanel::TileProperties, "elevator-properties.png");
        captureProperties(MakerPanel::LevelProperties, "level-properties.png");
        captureProperties(MakerPanel::LevelProperties, "level-properties-water.png",
            BoardWater { .color = { 0.10f, 0.55f, 0.62f }, .clarity = 0.62f });

        const auto captureCamera = [&](const MakerCameraDialogState& state, const char* file) {
            placementUi.beginFrame(viewport.size, {}, false, false);
            placementUi.textureImage(shaftViewport, boardCapture);
            (void)view.draw(placementUi, layout, { .layerCount = editor.documentDepth() }, { .interactive = false });
            view.beginCameraDialog();
            (void)view.drawCameraDialog(placementUi, layout, state);
            placementUi.endFrame();
            renderer.beginDebugUiFrame();
            renderer.drawFrame(renderer.prepareFrame(RenderFrameData {}), placementUi.drawData(), true);
            verify(!renderer.hasFatalFailure(), "The camera panel failed to render");
            saveRippleEvidence(*evidence / file, renderer.captureRenderedFrame());
        };
        // The board as the panel previews it, before and after ground is
        // added around it at the zoom it had.
        const auto showBoard = [&] {
            auto frame = RenderFrameBuilder::buildEditor({ .manifest = manifest, .editor = editor,
                .settings = settings, .allowBoardExpansion = false });
            renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
            verify(renderer.updateTexture(boardCapture, captureWorld(renderer.prepareFrame(std::move(frame)))),
                "Could not upload the zoomed board");
        };
        editor.newDocument(8, 5, false);
        verify(editor.setCell({ 3, 1, 1 }, TileType::Rock) && editor.setCell({ 6, 3, 1 }, TileType::PressurePlate),
            "Could not dress the zoomed board");
        const BoardZoom board = editor.automaticZoom();
        editor.setZoom(board);
        showBoard();
        captureCamera({ .canDetach = true, .canZoom = true, .automaticZoom = board }, "camera-panel.png");
        for (int y = -3; y < 8; ++y) {
            for (int x = -4; x < 12; ++x) {
                if (x >= 0 && x < 8 && y >= 0 && y < 5) continue;
                const auto origin = editor.zoom()->cell;
                verify(editor.setCell({ x + origin.x, y + origin.y, 0 }, TileType::Ground),
                    "Could not surround the zoomed board");
            }
        }
        auto zoom = editor.zoom().value();
        zoom.setFramedTiles(zoom.framedTiles() + 1.3f);
        editor.setZoom(zoom);
        showBoard();
        const MakerCameraDialogState zoomed { .canDetach = true, .canZoom = true, .zoom = zoom,
            .automaticZoom = editor.automaticZoom(), .selectionZoom = board };
        captureCamera(zoomed, "camera-panel-zoom.png");
        // The Resize Board panel with the board as it previews the choice.
        const auto captureResize = [&](std::initializer_list<Vec2> clicks, const char* file) {
            const auto draw = [&](UiPointerInput pointer) {
                placementUi.beginFrame(viewport.size, pointer);
                placementUi.textureImage(shaftViewport, boardCapture);
                (void)view.draw(placementUi, layout, { .layerCount = editor.documentDepth() }, { .interactive = false });
                (void)view.drawDraftDialog(placementUi, viewport.size, layout.scale,
                    { .mode = MakerDraftDialogMode::ResizeBoard, .resizePreviewPanel = layout.palette });
                placementUi.endFrame();
            };
            view.beginResizeBoardDialog(editor.documentWidth(), editor.documentHeight());
            const float scale = std::min({ layout.scale, layout.palette.size.x / 190.0f, layout.palette.size.y / 400.0f });
            for (const Vec2 spot : clicks) {
                const Vec2 position = layout.palette.position + Vec2 { 14.0f * scale +
                    spot.x * (layout.palette.size.x - 28.0f * scale), spot.y * scale };
                draw({ .position = position, .pressedAt = position, .releasedAt = position });
            }
            auto frame = RenderFrameBuilder::buildEditor({ .manifest = manifest, .editor = editor,
                .settings = settings, .allowBoardExpansion = false, .resizePreview = view.boardResize() });
            renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
            verify(renderer.updateTexture(boardCapture, captureWorld(renderer.prepareFrame(std::move(frame)))),
                "Could not upload the resized board");
            draw({});
            renderer.beginDebugUiFrame();
            renderer.drawFrame(renderer.prepareFrame(RenderFrameData {}), placementUi.drawData(), true);
            verify(!renderer.hasFatalFailure(), "The Resize Board panel failed to render");
            saveRippleEvidence(*evidence / file, renderer.captureRenderedFrame());
        };
        constexpr Vec2 widthMore { 0.92f, 78.0f };
        constexpr Vec2 heightLess { 0.63f, 180.0f };
        constexpr Vec2 heightMore { 0.92f, 180.0f };
        constexpr Vec2 left { 0.15f, 138.0f };
        constexpr Vec2 bothColumns { 0.5f, 138.0f };
        constexpr Vec2 top { 0.15f, 240.0f };
        const auto captureResizes = [&](const std::string& suffix) {
            captureResize({}, ("resize-panel" + suffix + ".png").c_str());
            captureResize({ left, widthMore, widthMore, top, heightLess }, ("resize-left-top" + suffix + ".png").c_str());
            captureResize({ bothColumns, widthMore, heightMore }, ("resize-both" + suffix + ".png").c_str());
        };
        editor.newDocument(8, 5, false);
        verify(editor.setCell({ 3, 1, 1 }, TileType::Rock) && editor.setCell({ 6, 3, 1 }, TileType::PressurePlate) &&
                editor.setCell({ 1, 0, 1 }, TileType::Wall),
            "Could not dress the resized board");
        captureResizes("");
        // The ground keeps its pattern when its first cell changes.
        verify(editor.resizeDocument({ { -2, 0 }, { 10, 5 } }, true, [&](std::string_view name) {
            return std::optional(
                loadRgbaImage(root / manifest.textures().at(manifest.findTextureIdByName(name).index()).path));
        }), "Could not resize the board from the left");
        captureResize({}, "resize-left-applied.png");
        localization::installLanguages(loadShippedLanguages(root));
        verify(localization::setActiveLanguage("pt-BR"), "The Portuguese strings are missing");
        captureResizes("-pt");
        captureCamera(zoomed, "camera-panel-zoom-pt.png");
        verify(localization::setActiveLanguage(localization::sourceLanguageTag), "Could not return to English");
    }
    verifyMakerOverworldProjection(renderer, manifest, nativeViewport, font);
    verifyMakerOverworldNeighborPicking(renderer, manifest, nativeViewport);
    verifyMakerViewportNavigation(renderer, manifest, nativeViewport);
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a Maker link rendering error");
}

void verifyUiColorGradient(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const VkExtent2D extent = renderer.renderExtent();
    ui.beginFrame({ static_cast<float>(extent.width), static_cast<float>(extent.height) }, {}, false, false);
    constexpr UiRect gradient { { 32.0f, 32.0f }, { 180.0f, 180.0f } };
    ui.colorGradient(gradient, {
        Vec3 { 1.0f, 1.0f, 1.0f }, Vec3 { 0.0f, 1.0f, 0.0f }, Vec3 {}, Vec3 {},
    });
    ui.endFrame();
    renderer.beginDebugUiFrame();
    renderer.drawFrame(renderer.prepareFrame(RenderFrameData {}), ui.drawData(), true);
    verify(!renderer.hasFatalFailure(), "UI color gradient frame failed to render");
    const auto image = renderer.captureRenderedFrame();
    const auto checkSample = [&](uint32_t x, uint32_t y) {
        const float saturation = (static_cast<float>(x) + 0.5f - gradient.position.x) / gradient.size.x;
        const float value = 1.0f - (static_cast<float>(y) + 0.5f - gradient.position.y) / gradient.size.y;
        const std::size_t index = (static_cast<std::size_t>(y) * image.width + x) * 4;
        const int green = static_cast<int>(std::lround(value * 255.0f));
        const int redBlue = static_cast<int>(std::lround((1.0f - saturation) * value * 255.0f));
        verify(std::abs(std::to_integer<int>(image.rgba.at(index)) - redBlue) <= 2 &&
            std::abs(std::to_integer<int>(image.rgba.at(index + 1)) - green) <= 2 &&
            std::abs(std::to_integer<int>(image.rgba.at(index + 2)) - redBlue) <= 2,
            "The UI gradient sample differs from its sRGB value");
    };
    checkSample(55, 55);
    checkSample(125, 125);
    checkSample(184, 102);
    verify(vulkanDebug::validationErrorCount() == 0, "Vulkan validation reported a UI gradient error");
}

ImageData verifyResizePreview(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    auto frame = scene({ 0.24f, 0.24f, 0.24f, 1.0f }, false);
    frame.skyCloudsEnabled = false;
    frame.cameraOverride = RenderFrameData::CameraOverride {
        .position = { 2.0f, 2.0f, 8.0f }, .forward = { 0.0f, 0.0f, -1.0f },
        .verticalFovDegrees = 25.0f,
    };
    const auto hero = manifest.findModelIdByName("Knight");
    verify(hero.has_value(), "Resize preview fixture is missing the Knight model");
    frame.tiles.push_back({
        .cell = { 0, 1, 1 }, .position = { 0.75f, 1.5f },
        .color = { 0.94f, 0.07f, 0.09f, 0.56f }, .baseElevation = 1.0f, .height = 1.0f,
        .showGrid = false, .isResizePreview = true, .model = *hero,
        .animation = manifest.animationIdByName("RogueIdle"), .animationInstanceId = 1,
    });
    frame.tiles.push_back({
        .cell = { 2, 1, 1 }, .position = { 2.4f, 1.5f },
        .color = { 0.05f, 0.33f, 0.98f, 0.56f }, .baseElevation = 1.0f, .height = 0.5f,
        .showGrid = false, .isResizePreview = true, .effect = RenderSurfaceEffect::GroundSplat,
    });
    renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
    UiDrawData ui;
    ui.viewportSize = { 640.0f, 360.0f };
    const auto capture = [&](float alpha) {
        frame.tiles[1].color.w = alpha;
        frame.tiles[2].color.w = alpha;
        for (int repeat = 0; repeat < 3; ++repeat) {
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(frame), ui);
        }
        verify(!renderer.hasFatalFailure(), "Resize preview fixture failed to render");
        return renderer.captureRenderedFrame();
    };
    const ImageData clear = capture(0.0f);
    ImageData blended = capture(0.56f);
    const ImageData solid = capture(1.0f);
    verify(renderer.renderStats().unavailableModels == 0,
        "Resize preview fixture did not finish loading the Knight model");

    // Ignore edge pixels and require both tints to blend with the scene
    // beneath, even for the model's otherwise opaque authored materials.
    const auto channel = [](const ImageData& image, std::size_t pixel, std::size_t component) {
        return std::to_integer<int>(image.rgba[pixel * 4 + component]);
    };
    const auto blendedTintPixels = [&](std::size_t tintChannel) {
        const auto other = 2 - tintChannel;
        std::size_t count = 0;
        for (std::size_t pixel = 0; pixel < std::size_t(blended.width) * blended.height; ++pixel) {
            const int background = channel(clear, pixel, tintChannel);
            const int ghost = channel(blended, pixel, tintChannel);
            const int opaque = channel(solid, pixel, tintChannel);
            if (ghost > background + 8 && ghost < opaque - 8 &&
                ghost > channel(blended, pixel, other) + 28) {
                ++count;
            }
        }
        return count;
    };
    verify(blendedTintPixels(0) > 100, "Resize preview model was not blended red");
    verify(blendedTintPixels(2) > 100, "Resize preview terrain was not blended blue");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a resize preview rendering error");
    return blended;
}

struct RippleImageDifference {
    double weight = 0.0;
    double radiusPixels = 0.0;
    double peak = 0.0;
};

RippleImageDifference rippleImageDifference(const ImageData& baseline,
    const ImageData& image)
{
    double weight = 0.0;
    double weightedX = 0.0;
    double weightedY = 0.0;
    double weightedRadiusSquared = 0.0;
    double peak = 0.0;
    for (uint32_t y = 0; y < image.height; ++y) {
        for (uint32_t x = 0; x < image.width; ++x) {
            const std::size_t pixel = (std::size_t(y) * image.width + x) * 4;
            double pixelDifference = 0.0;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                pixelDifference += std::abs(
                    std::to_integer<int>(baseline.rgba[pixel + channel]) -
                    std::to_integer<int>(image.rgba[pixel + channel]));
            }
            pixelDifference /= 3.0;
            weight += pixelDifference;
            weightedX += pixelDifference * x;
            weightedY += pixelDifference * y;
            weightedRadiusSquared += pixelDifference * (double(x) * x + double(y) * y);
            peak = std::max(peak, pixelDifference);
        }
    }
    double radius = 0.0;
    if (weight > 0.0) {
        const double centerX = weightedX / weight;
        const double centerY = weightedY / weight;
        radius = std::sqrt(std::max(0.0,
            weightedRadiusSquared / weight - centerX * centerX - centerY * centerY));
    }
    return { weight, radius, peak };
}

void saveRippleEvidence(const std::filesystem::path& path, const ImageData& image)
{
    std::vector<uint8_t> pixels(image.rgba.size());
    std::transform(image.rgba.begin(), image.rgba.end(), pixels.begin(),
        [](std::byte b) { return std::to_integer<uint8_t>(b); });
    writeRgbaPng(path, image.width, image.height, pixels);
}

void capturePistonStroke(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache,
    const std::filesystem::path& output, bool buttonGoal = false)
{
    verify(SDL_SetWindowSize(window, 1280, 720), SDL_GetError());
    SDL_PumpEvents();
    for (const auto name : { "PistonBase", "PistonRod", "PistonHead" })
        verify(manifest.findModelIdByName(name).has_value(), "Missing split piston model");
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::Msaa4x, 100, { .vsync = false }, {}, false, true, true, false);
    Puzzle::Definition definition { .layers = { { ".....", ".....", "....." },
        { "  C  ", "  P  ", "    E" } } };
    constexpr GridPosition3 base { 1, 1, 1 };
    if (buttonGoal) {
        definition.layers = { { ".......", ".......", "......." },
            { "C      ", "  R    ", "       " },
            { "       ", "  E    ", "       " } };
        definition.plates = { { { 0, 0, 1 }, TileType::ButtonNorth } };
    }
    definition.layers[1][1][1] = tileTypeToChar(TileType::PistonEast);
    definition.pistons.push_back({ .cell = base,
        .pressurePlates = { buttonGoal ? GridPosition3 { 0, 0, 1 } : GridPosition3 { 2, 1, 1 } } });
    const auto puzzle = Puzzle::loadFromDefinition(definition, "piston stroke GPU capture");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.4f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    PresentationSettings settings;
    settings.applyTileScales(manifest);
    GroundGeometryCache grounds;
    UiDrawData ui;
    ui.viewportSize = { 1280, 720 };
    std::filesystem::create_directories(output);
    const auto capture = [&](std::string_view name) {
        auto frame = RenderFrameBuilder::buildGameplay({ .manifest = manifest, .puzzle = puzzle,
            .state = session.state(), .moving = session.moving(), .projectedState = session.projectedStateView(),
            .presentation = presentation, .settings = settings, .groundGeometryCache = &grounds });
        if (buttonGoal) {
            const auto goal = std::ranges::find_if(frame.tiles, [&](const auto& tile) {
                return tile.model == manifest.modelForTile(TileType::End) && !tile.isEditorPreview;
            });
            const auto rock = std::ranges::find(frame.tiles, session.state().movables.front().id,
                &RenderFrameData::Tile::renderableId);
            verify(goal != frame.tiles.end() && rock != frame.tiles.end(), "Moving goal or support disappeared");
            verify(std::abs(goal->position.x + goal->size.x * 0.5f -
                       rock->position.x - rock->size.x * 0.5f) < 0.0001f &&
                    std::abs(goal->baseElevation - rock->baseElevation - rock->height) < 0.0001f,
                "Goal detached from its rock during the piston pulse or undo");
        }
        frame.skyCloudsEnabled = false;
        frame.cameraOverride = RenderFrameData::CameraOverride { .position = { 6.6f, 6.5f, 6.4f },
            .forward = { -4.1f, -5.0f, -4.8f }, .verticalFovDegrees = 35.0f };
        renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
        for (int repeat = 0; repeat < 3; ++repeat) {
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(frame), ui, true);
        }
        verify(!renderer.hasFatalFailure() && renderer.renderStats().unavailableModels == 0,
            "Piston stroke capture failed or omitted a model");
        saveRippleEvidence(output / name, renderer.captureRenderedFrame());
    };
    capture("00-retracted.png");
    GameplayLoop::InputFrame input;
    if (buttonGoal) input.interactPressed = true;
    else input.down.pressed = true;
    (void)GameplayLoop::update(puzzle, session, presentation, input, 0.001f, true);
    verify(session.moving(), "Piston stroke did not start through GameplayLoop");
    const auto action = session.activeAction();
    std::vector<ActionControlTrack> tracks;
    for (const auto& track : action.presentation.controls) if (track.cell == base) tracks.push_back(track);
    verify(tracks.size() == 2, "Piston stroke did not record extension and retraction");
    for (const auto& [name, time] : std::array {
             std::pair { "01-extension-mid.png", tracks[0].startSeconds + tracks[0].durationSeconds * 0.5f },
             std::pair { "02-fully-extended.png", tracks[1].startSeconds },
             std::pair { "03-retraction-mid.png", tracks[1].startSeconds + tracks[1].durationSeconds * 0.5f } }) {
        presentation.seekAction(action, time);
        capture(name);
    }
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 2.0f, true);
    if (buttonGoal) {
        verify(session.state().activeButtons.empty() && !session.state().pistons.front().extended &&
                session.state().players.front().cell == GridPosition3 { 0, 0, 1 },
            "Button failed to release its piston while the hero stayed on it");
        verify(rules::endCell(puzzle, session.state(), { 2, 1, 2 }) == GridPosition3 { 3, 1, 2 },
            "Goal did not move with its piston-pushed rock");
    }
    capture("04-settled.png");
    (void)GameplayLoop::update(puzzle, session, presentation, { .undoPressed = true }, 0.001f, true);
    verify(session.moving() && session.activeAction().reversed, "Piston undo did not start");
    presentation.seekAction(session.activeAction(), action.presentation.durationSeconds - tracks[1].startSeconds);
    capture("05-undo-extended.png");
    verify(vulkanDebug::validationErrorCount() == 0, "Piston stroke capture validation error");
}

void verifyThumbnailStudio(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache,
    const std::optional<std::filesystem::path>& evidence,
    std::span<const TileType> selected = {}, bool large = false)
{
    if (evidence) {
        // The existing palette has both 330 and 825 pixel studio crops.
        verify(SDL_SetWindowSize(window, large ? 3200 : 1280, large ? 1800 : 720), SDL_GetError());
        SDL_PumpEvents();
    }
    VulkanRenderer renderer(window, root, cache, manifest, font,
        evidence ? AntiAliasingMode::Msaa4x : AntiAliasingMode::None,
        100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const VkExtent2D extent = renderer.renderExtent();
    const Vec2 viewport { static_cast<float>(extent.width), static_cast<float>(extent.height) };
    const auto pixel = [](const ImageData& image, uint32_t x, uint32_t y) {
        const std::size_t index = (static_cast<std::size_t>(y) * image.width + x) * 4;
        return std::array { std::to_integer<int>(image.rgba.at(index)),
            std::to_integer<int>(image.rgba.at(index + 1)), std::to_integer<int>(image.rgba.at(index + 2)) };
    };
    const auto maxChannelDifference = [](std::array<int, 3> first, std::array<int, 3> second) {
        return std::max({ std::abs(first[0] - second[0]), std::abs(first[1] - second[1]),
            std::abs(first[2] - second[2]) });
    };
    const auto srgbByte = [](float value) {
        const float encoded = value <= 0.0031308f ? 12.92f * value
            : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
        return static_cast<int>(std::lround(encoded * 255.0f));
    };
    const auto centerSample = [&](const ImageData& image, uint32_t col, uint32_t row) {
        return pixel(image, image.width / 4 + col * image.width / 48,
            image.height / 4 + row * image.height / 48);
    };
    const auto renderStudio = [&](const RenderFrameData& frame, bool water) {
        renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
        for (int warmup = 0; warmup < 2; ++warmup) {
            ui.beginFrame(viewport, {}, false, false);
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(frame), ui.drawData(), true);
        }
        verify(!renderer.hasFatalFailure(), "Thumbnail studio frame failed to render");
        const VkExtent2D rendered = renderer.renderedFrameExtent();
        const auto crop = tileThumbnails::cropFor(frame, rendered.width, rendered.height);
        const auto image = renderer.captureRenderedFrame(VkRect2D {
            .offset = { crop.x, crop.y }, .extent = { crop.width, crop.height },
        });
        verify(image.width >= 48 && image.width == image.height, "Invalid thumbnail studio crop");
        const Vec3 output = applyOutputTransform(tileThumbnails::backdropColor,
            frame.outputTransform.exposureEv, frame.outputTransform.curve);
        const std::array expected { srgbByte(output.x), srgbByte(output.y), srgbByte(output.z) };
        if (water) {
            for (auto y : { 0U, image.height / 2, image.height - 1 }) {
                for (auto x : { 0U, image.width / 2, image.width - 1 }) {
                    verify(maxChannelDifference(pixel(image, x, y), expected) > 12,
                        "Water did not cover the full icon");
                }
            }
        } else {
            for (auto y : { image.height / 16, image.height - 1 - image.height / 16 }) {
                for (auto x : { image.width / 16, image.width - 1 - image.width / 16 }) {
                    verify(maxChannelDifference(pixel(image, x, y), expected) <= 3,
                        "A baked thumbnail corner did not show the neutral studio backdrop");
                }
            }
        }
        uint32_t foregroundSamples = 0;
        for (uint32_t row = 0; row < 24; ++row) {
            for (uint32_t col = 0; col < 24; ++col) {
                foregroundSamples += maxChannelDifference(centerSample(image, col, row), expected) > 12 ? 1U : 0U;
            }
        }
        verify(foregroundSamples > 24, "The baked subject did not stand out against the studio backdrop");
        return image;
    };
    const auto capture = [&](TileType tile) {
        const auto frame = tileThumbnails::buildBakeFrame(tile, manifest, PresentationSettings {});
        auto image = renderStudio(frame, tileTypeIsWater(tile));
        if (evidence) {
            const auto name = std::filesystem::path(tileThumbnails::assetPathFor(tile)).filename();
            saveRippleEvidence(*evidence / name, image);
        }
        return image;
    };

    if (evidence) std::filesystem::create_directories(*evidence);
    if (!selected.empty()) {
        // Opt-in selective baking uses the same studio, crop and PNG writer
        // without rewriting the existing palette art for unrelated tiles.
        for (const TileType tile : selected) {
            // Hero starts resolve to character rigs in TileVisual. Gates
            // come from appendGateEffect and have no model binding.
            const auto model = tileTypeIsPlayerStart(tile)
                ? manifest.characterModel(characterForStartTile(tile))
                : manifest.modelForTile(tile);
            verify(tileTypeIsGate(tile) || !model.isCube(),
                "Missing selected thumbnail model");
            (void)capture(tile);
        }
        verify(vulkanDebug::validationErrorCount() == 0,
            "Vulkan validation reported a selected thumbnail error");
        return;
    }
    (void)capture(TileType::Rock);
    // These do not have tile IDs. Use the live selector binding for each
    // state, so the test covers the same artwork as the overworld.
    const auto star = [&](PuzzleSelectorStatus status, const char* name) {
        auto frame = tileThumbnails::buildBakeFrame(TileType::Rock, manifest, PresentationSettings {});
        frame.tiles.clear();
        frame.cameraPitchDegrees = 0.0f;
        constexpr int cell = tileThumbnails::subjectCell;
        renderFrameParts::appendSelector(frame, Puzzle::PuzzleSelector { .cell = { cell, cell, 0 } },
            manifest, {}, false, false, PuzzleSelectorViewState { .status = status });
        const auto image = renderStudio(frame, false);
        if (evidence) saveRippleEvidence(*evidence / name, image);
        return pixel(image, image.width / 2, image.height / 2);
    };
    const auto playable = star(PuzzleSelectorStatus::Playable, "star-playable.png");
    const auto solved = star(PuzzleSelectorStatus::Solved, "star-solved.png");
    const auto unavailable = star(PuzzleSelectorStatus::Unavailable, "star-unavailable.png");
    verify(playable[1] > playable[0] + 12 && playable[1] > playable[2] + 30,
        "Playable selector needs a green center");
    for (int i = 0; i < 3; ++i) {
        verify(solved[i] > unavailable[i] + 48, "Solved and unavailable selector centers look alike");
    }
    for (const TileType fence : { TileType::FenceNorth, TileType::FenceEast,
             TileType::FenceSouth, TileType::FenceWest }) {
        verify(!manifest.modelForTile(fence).isCube(), "Missing Fence model");
        (void)capture(fence);
    }
    const auto water = capture(TileType::Water);
    for (const auto& definition : tileTypeDefinitions()) {
        if (!tileTypeIsWater(definition.type) || definition.type == TileType::Water) continue;
        const auto stream = capture(definition.type);
        uint32_t distinctSamples = 0;
        for (uint32_t row = 0; row < 24; ++row) {
            for (uint32_t col = 0; col < 24; ++col) {
                distinctSamples += maxChannelDifference(
                    centerSample(water, col, row), centerSample(stream, col, row)) > 8 ? 1U : 0U;
            }
        }
        verify(distinctSamples > 24, "Studio thumbnail did not distinguish a current from still water");
    }
    verify(vulkanDebug::validationErrorCount() == 0, "Vulkan validation reported a studio thumbnail error");
}

void verifyIceTranslucency(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache,
    const std::optional<std::filesystem::path>& evidence)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiDrawData ui;
    ui.viewportSize = { 640, 360 };
    // A stripe passes under the middle of a real block. Its right edge lies
    // on the center column. Disable bloom and MSAA so only ice can soften it.
    constexpr Vec4 dark { .04f, .04f, .04f, 1.f };
    auto frame = scene(dark, false);
    frame.skyCloudsEnabled = false;
    frame.lighting.sun.intensity = 0.0f;
    frame.outputTransform = { .curve = TonemapCurve::Clamp, .bloomEnabled = false };
    frame.cameraOverride = RenderFrameData::CameraOverride {
        .position = { 1.5f, 1.5f, 5.f }, .forward = { 0, 0, -1 },
        .verticalFovDegrees = 28.f, .right = Vec3 { 1, 0, 0 },
    };
    frame.tiles.front().height = .9f;
    frame.tiles.push_back({ .position = { 1.15f, 0 }, .size = { .35f, 3.f },
        .color = dark, .baseElevation = .9f, .height = .1f, .showGrid = false });
    const auto capture = [&](bool stripe) {
        frame.tiles[1].color = stripe ? Vec4 { .85f, .26f, .04f, 1.f } : dark;
        renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
        ImGui::Render();
#endif
        renderer.drawFrame(renderer.prepareFrame(frame), ui);
        verify(!renderer.hasFatalFailure(), "Ice translucency frame failed to render");
        return renderer.captureRenderedFrame();
    };
    const auto floor = capture(false);
    const auto bare = capture(true);
    auto ice = tileVisual(TileType::Ice, { 1, 1, 1 }, manifest, PresentationSettings {});
    verify(!ice.model.isCube() && ice.blurBehind, "Movable ice lost its model or scene blur");
    ice.showGrid = false;
    frame.tiles.push_back(ice);
    renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
    const auto plain = capture(false);
    const auto frosted = capture(true);
    if (evidence) {
        std::filesystem::create_directories(*evidence);
        saveRippleEvidence(*evidence / "stripe.png", bare);
        saveRippleEvidence(*evidence / "ice.png", plain);
        saveRippleEvidence(*evidence / "ice-over-stripe.png", frosted);
    }
    // Subtract the same ice over a dark stripe in linear light to cancel
    // its painted surface. Measure the red signal inside and past the edge.
    const auto response = [](const ImageData& on, const ImageData& off, int offset) {
        const auto linear = [](std::byte value) {
            const double s = std::to_integer<int>(value) / 255.0;
            return s <= .04045 ? s / 12.92 : std::pow((s + .055) / 1.055, 2.4);
        };
        const auto x = static_cast<uint32_t>(static_cast<int>(on.width / 2) + offset);
        double sum = 0;
        for (uint32_t y = on.height / 2 - 12; y < on.height / 2 + 12; ++y) {
            const std::size_t i = (std::size_t(y) * on.width + x) * 4;
            sum += linear(on.rgba.at(i)) - linear(off.rgba.at(i));
        }
        return sum / 24;
    };
    const double reference = response(bare, floor, -16);
    verify(reference > .25 && std::abs(response(bare, floor, 1)) < .01,
        "Ice fixture needs a sharp edge at screen center");
    const double through = response(frosted, plain, -16);
    const double fringe = response(frosted, plain, 1);
    std::cout << "Ice transmission=" << through / reference << ", edge spill=" << fringe << '\n';
    verify(through > .25 * reference && through < .85 * reference,
        "Movable ice must transmit part of the object behind its center");
    verify(fringe > .08 * through && fringe < .65 * through &&
            std::abs(response(frosted, plain, 12)) < .01,
        "Ice must soften the background edge within the Gaussian kernel");
    verify(response(frosted, plain, 0) > fringe + .05 * through &&
            response(frosted, plain, 2) < fringe - .05 * through,
        "Ice blur must fade between neighboring pixels without repeating the edge");
    verify(vulkanDebug::validationErrorCount() == 0, "Ice translucency Vulkan validation error");
}

void verifyRobotAnimation(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache,
    const std::optional<std::filesystem::path>& evidence)
{
    const auto robot = manifest.findModelIdByName("Robot");
    verify(robot.has_value(), "Robot animation fixture is missing its production model");
    verify(manifest.model(*robot).geometry == ModelGeometry::Skinned,
        "Robot animation fixture requires the production skinned model");
    const auto drive = manifest.animationIdByName("RobotDrive");
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiDrawData ui;
    ui.viewportSize = { 640, 360 };
    const auto makeFrame = [&](float firstPhase, float secondPhase, unsigned mask = 3) {
        RenderFrameData frame;
        frame.viewMode = RenderViewMode::Isometric3D;
        frame.skyCloudsEnabled = false;
        frame.boardWidth = 6;
        frame.boardHeight = 4;
        frame.boardDepth = 2;
        frame.cameraOverride = RenderFrameData::CameraOverride {
            .position = { 5.7f, 8.4f, 4.4f },
            .forward = { -3.0f, -6.5f, -4.0f },
            .verticalFovDegrees = 29.0f,
        };
        frame.lighting.ambient = { .color = { 1, 1, 1 }, .intensity = 0.65f };
        frame.lighting.sun = { .direction = { -0.35f, -0.45f, 0.82f },
            .color = { 1, 1, 1 }, .intensity = 0.9f };
        frame.tiles.push_back({
            .position = { -2, -2 }, .size = { 10, 8 },
            .color = { 0.55f, 0.56f, 0.58f, 1 },
            .height = 0.0f, .showGrid = false,
        });
        for (unsigned index = 0; index < 2; ++index) {
            if (!(mask & (1U << index))) {
                continue;
            }
            frame.tiles.push_back({
                .position = { 1.0f + static_cast<float>(index) * 2.4f, 1.4f },
                .size = { 1, 1 }, .color = { 1, 1, 1, 1 },
                .baseElevation = 0.0f, .height = 1.0f,
                .showGrid = false, .model = *robot, .animation = drive,
                .animationInstanceId = 0x524F424F54000001ULL + index,
                .animationLoops = true, .animationCrossfades = false,
                .animationTimeSeconds = index == 0 ? firstPhase : secondPhase,
            });
        }
        return frame;
    };
    renderer.waitForAssets(renderAssetRequirementsForFrame(makeFrame(0, 0)));
    const auto capture = [&](float firstPhase, float secondPhase, unsigned mask = 3) {
        // Exercise both in-flight palette slots, including repeated poses.
        for (unsigned repeat = 0; repeat < 3; ++repeat) {
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(
                makeFrame(firstPhase, secondPhase, mask)), ui);
            verify(!renderer.hasFatalFailure(), "Robot animation frame failed to render");
            const auto loading = renderer.assetLoadingStats();
            verify(renderer.renderStats().unavailableModels == 0,
                "Robot animation dropped a resident model or its requested pose");
            verify(loading.droppedSkinningInstances == 0 && loading.droppedDrawInstances == 0,
                "Robot animation exceeded its pose or draw capacity");
            verify(loading.failedAssets == 0 && loading.pendingModels == 0 &&
                    loading.pendingAnimations == 0,
                "Robot animation assets were not completely drained before capture");
        }
        return renderer.captureRenderedFrame();
    };
    const ImageData empty = capture(0, 0, 0);
    struct PixelBounds { uint32_t left, top, right, bottom; };
    const auto footprint = [&](const ImageData& image) {
        PixelBounds bounds { image.width, image.height, 0, 0 };
        uint32_t occupied = 0;
        for (uint32_t y = 0; y < image.height; ++y) {
            for (uint32_t x = 0; x < image.width; ++x) {
                const std::size_t pixel = (std::size_t(y) * image.width + x) * 4;
                int peak = 0;
                for (unsigned channel = 0; channel < 3; ++channel) {
                    peak = std::max(peak, std::abs(
                        std::to_integer<int>(image.rgba[pixel + channel]) -
                        std::to_integer<int>(empty.rgba[pixel + channel])));
                }
                if (peak > 6) {
                    bounds.left = std::min(bounds.left, x);
                    bounds.right = std::max(bounds.right, x + 1);
                    bounds.top = std::min(bounds.top, y);
                    bounds.bottom = std::max(bounds.bottom, y + 1);
                    ++occupied;
                }
            }
        }
        verify(occupied > 400 && bounds.right > bounds.left + 20 &&
                bounds.bottom > bounds.top + 20,
            "Robot animation fixture did not draw a recognizable robot");
        return bounds;
    };
    const PixelBounds first = footprint(capture(0, 0, 1));
    const PixelBounds second = footprint(capture(0, 0, 2));
    verify(first.right < second.left || second.right < first.left,
        "Robot animation fixture overlapped its independently posed robots");
    const auto regionDifference = [](const ImageData& before, const ImageData& after,
                                     PixelBounds bounds, bool roof) {
        const uint32_t height = bounds.bottom - bounds.top;
        return difference(before, after, bounds.left,
            roof ? bounds.top : bounds.top + height / 2,
            bounds.right, roof ? bounds.top + height / 4 : bounds.bottom);
    };
    const ImageData phaseZero = capture(0, 0);
    const ImageData firstMoving = capture(0.19f, 0);
    const ImageData bothMoving = capture(0.19f, 0.41f);
    const double firstMotion = regionDifference(phaseZero, firstMoving, first, false);
    const double secondMotion = regionDifference(firstMoving, bothMoving, second, false);
    std::cout << "RobotDrive rendered track/cog differences: first=" << firstMotion
              << ", second=" << secondMotion << '\n';
    verify(firstMotion > 0.05 && secondMotion > 0.05,
        "RobotDrive changed no visible track/cog pixels at distinct phases");
    verify(regionDifference(phaseZero, firstMoving, first, true) == 0.0 &&
            regionDifference(firstMoving, bothMoving, second, true) == 0.0,
        "RobotDrive moved the rigid roof while animating its drive mechanism");
    verify(difference(phaseZero, firstMoving, second.left, second.top,
                second.right, second.bottom) == 0.0 &&
            difference(firstMoving, bothMoving, first.left, first.top,
                first.right, first.bottom) == 0.0,
        "RobotDrive reused one instance's pose for another robot");
    const ImageData frozen = capture(0.19f, 0.41f);
    verify(difference(bothMoving, frozen, 0, 0, frozen.width, frozen.height) == 0.0,
        "RobotDrive advanced while the signed travel phase was frozen");
    const ImageData looped = capture(2.0f, 2.0f);
    verify(difference(phaseZero, looped, 0, 0, looped.width, looped.height) == 0.0,
        "RobotDrive did not loop exactly at its two-second boundary");
    if (evidence) {
        std::filesystem::create_directories(*evidence);
        saveRippleEvidence(*evidence / "phase-000.png", phaseZero);
        saveRippleEvidence(*evidence / "phase-019.png", firstMoving);
        saveRippleEvidence(*evidence / "phase-041.png", bothMoving);
        saveRippleEvidence(*evidence / "frozen.png", frozen);
        saveRippleEvidence(*evidence / "looped.png", looped);
        for (unsigned index = 0; index < 32; ++index) {
            const float phase = float(index) * 2.0f / 32.0f;
            saveRippleEvidence(*evidence /
                ("drive-" + std::to_string(1000 + index).substr(1) + ".png"),
                capture(phase, -phase));
        }
        std::cout << "Robot animation evidence: " << evidence->string() << '\n';
    }
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a robot animation error");
}

double verifyInteractionOutlineImage(const ImageData& baseline,
    const ImageData& outlined, bool requireBlueSilhouette = true)
{
    verify(baseline.width == outlined.width && baseline.height == outlined.height,
        "Interaction outline changed the capture extent");
    const auto channel = [](const ImageData& image, std::size_t pixel, int component) {
        return std::to_integer<int>(image.rgba[pixel * 4 + component]);
    };
    // The warm cube is the only colored geometry. Locate its actual rasterized
    // footprint so the checks also work after the renderer changes resolution.
    uint32_t left = baseline.width;
    uint32_t top = baseline.height;
    uint32_t right = 0;
    uint32_t bottom = 0;
    uint32_t cubePixels = 0;
    for (uint32_t y = 0; y < baseline.height; ++y) {
        for (uint32_t x = 0; x < baseline.width; ++x) {
            const std::size_t pixel = std::size_t(y) * baseline.width + x;
            if (channel(baseline, pixel, 0) > channel(baseline, pixel, 1) + 30 &&
                channel(baseline, pixel, 1) > channel(baseline, pixel, 2) + 10) {
                left = std::min(left, x);
                top = std::min(top, y);
                right = std::max(right, x);
                bottom = std::max(bottom, y);
                ++cubePixels;
            }
        }
    }
    verify(cubePixels > 100, "Interaction outline fixture did not render its warm cube");
    const int margin = std::max(3, static_cast<int>(std::ceil(
        6.0 * baseline.width / 640.0)));
    verify(int(right) - int(left) > margin * 2 && int(bottom) - int(top) > margin * 2,
        "Interaction outline fixture cube is too small to test its interior");
    double weight = 0.0;
    uint32_t bluePixels = 0;
    uint32_t darkenedPixels = 0;
    for (uint32_t y = 0; y < baseline.height; ++y) {
        for (uint32_t x = 0; x < baseline.width; ++x) {
            const std::size_t pixel = std::size_t(y) * baseline.width + x;
            int total = 0;
            int peak = 0;
            for (int component = 0; component < 3; ++component) {
                const int delta = std::abs(channel(baseline, pixel, component) -
                    channel(outlined, pixel, component));
                total += delta;
                peak = std::max(peak, delta);
            }
            weight += total / 3.0;
            const bool inside = int(x) > int(left) + margin &&
                int(x) < int(right) - margin && int(y) > int(top) + margin &&
                int(y) < int(bottom) - margin;
            const bool outside = int(x) < int(left) - margin ||
                int(x) > int(right) + margin || int(y) < int(top) - margin ||
                int(y) > int(bottom) + margin;
            if (inside) {
                verify(peak <= 1, "Interaction outline repainted the cube's interior");
            }
            if (outside) {
                verify(peak <= 1, "Interaction outline changed unflagged terrain");
            }
            if (channel(baseline, pixel, 0) > channel(outlined, pixel, 0) + 10) {
                ++darkenedPixels;
            }
            // Undersampling blends the navy hull into the neutral floor. It
            // must still darken that floor and move its hue toward blue, even
            // when the resulting RGB channels differ by only one step.
            if (peak > 10 && channel(outlined, pixel, 2) > channel(outlined, pixel, 0) &&
                channel(outlined, pixel, 2) > channel(outlined, pixel, 1) &&
                channel(outlined, pixel, 0) < channel(baseline, pixel, 0)) {
                ++bluePixels;
            }
        }
    }
    verify(darkenedPixels > 8, "Interaction outline did not shade any contour pixels");
    if (requireBlueSilhouette) {
        verify(bluePixels > 8, "Interaction outline did not produce a dark blue silhouette");
    }
    // Captures have the internal render dimensions. Dividing the changed
    // color energy by image area compares the same display-pixel-width ring
    // at different render scales, while retaining antialiasing coverage.
    return weight / (double(baseline.width) * baseline.height);
}

bool verifyOpaqueModelOutlineImage(const ImageData& background, const ImageData& baseline,
    const ImageData& outlined, std::string_view label)
{
    verify(baseline.width == background.width && baseline.height == background.height &&
            baseline.width == outlined.width && baseline.height == outlined.height,
        "Opaque model outline fixture changed the capture extent");
    const auto peakDelta = [](const ImageData& first, const ImageData& second, std::size_t pixel) {
        int peak = 0;
        for (unsigned channel = 0; channel < 3; ++channel) {
            const std::size_t offset = pixel * 4 + channel;
            peak = std::max(peak, std::abs(std::to_integer<int>(first.rgba[offset]) -
                std::to_integer<int>(second.rgba[offset])));
        }
        return peak;
    };
    const std::size_t width = baseline.width;
    std::vector<uint8_t> footprint(width * baseline.height);
    for (std::size_t pixel = 0; pixel < footprint.size(); ++pixel) {
        footprint[pixel] = peakDelta(background, baseline, pixel) > 6;
    }
    std::size_t interiorPixels = 0;
    std::size_t changedInterior = 0;
    std::size_t changedExterior = 0;
    // Edge samples and post-processing can legitimately mix the silhouette
    // with its outline. Check a footprint inset from that boundary.
    constexpr std::size_t margin = 3;
    for (std::size_t y = margin; y + margin < baseline.height; ++y) {
        for (std::size_t x = margin; x + margin < width; ++x) {
            const std::size_t pixel = y * width + x;
            const int delta = peakDelta(baseline, outlined, pixel);
            if (!footprint[pixel]) {
                changedExterior += delta > 6;
                continue;
            }
            bool interior = true;
            for (std::size_t row = y - margin; interior && row <= y + margin; ++row) {
                const uint8_t* start = footprint.data() + row * width + x - margin;
                interior = std::all_of(start, start + 2 * margin + 1,
                    [](uint8_t covered) { return covered != 0; });
            }
            if (interior) {
                ++interiorPixels;
                changedInterior += delta > 3;
            }
        }
    }
    std::cout << label << ": changed interior=" << changedInterior << '/' << interiorPixels
              << ", changed exterior=" << changedExterior << '\n';
    verify(interiorPixels > 400, "Opaque model outline fixture did not draw a recognizable model");
    verify(changedExterior > 20, "Opaque model outline did not visibly extend the silhouette");
    return changedInterior == 0;
}

void verifyInteractionOutlines(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const auto makeFrame = [](bool outline, bool occluded = false) {
        RenderFrameData frame = scene({ 0.55f, 0.55f, 0.55f, 1.0f }, false);
        frame.skyCloudsEnabled = false;
        frame.lighting.sun.intensity = 0.0f;
        frame.cameraOverride = RenderFrameData::CameraOverride {
            .position = { 2.0f, 2.0f, 10.0f },
            .forward = { 0.0f, 0.0f, -1.0f },
        };
        frame.tiles.push_back({
            .position = { 1.0f, 1.0f },
            .size = { 2.0f, 2.0f },
            .color = { 0.75f, 0.33f, 0.12f, 1.0f },
            .baseElevation = 1.0f,
            .height = 1.0f,
            .showGrid = false,
            .interactionOutline = outline,
        });
        if (occluded) {
            // A larger opaque block covers the entire outlined hull. Toggling
            // the hidden object's flag must leave every output pixel intact.
            frame.tiles.push_back({
                .position = { 0.5f, 0.5f },
                .size = { 3.0f, 3.0f },
                .color = { 0.55f, 0.55f, 0.55f, 1.0f },
                .baseElevation = 3.0f,
                .height = 0.3f,
                .showGrid = false,
            });
        }
        return frame;
    };
    const auto captureFrame = [&](const RenderFrameData& frame, std::optional<UiRect> sceneViewport = {}) {
        for (int repeat = 0; repeat < 3; ++repeat) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            if (sceneViewport) ui.setSceneViewport(*sceneViewport);
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            // Coordinate labels are UI. Compose them into the display image
            // for readback, as in the native Maker thumbnail fixture.
            renderer.drawFrame(renderer.prepareFrame(frame), ui.drawData(), sceneViewport.has_value());
            verify(!renderer.hasFatalFailure(), "Interaction outline fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    const auto capture = [&](bool outline, bool occluded = false) {
        return captureFrame(makeFrame(outline, occluded));
    };
    const auto evidence = std::filesystem::current_path() / "out" / "interaction-outline-evidence";
    std::filesystem::create_directories(evidence);
    double referenceWeight = 0.0;
    uint32_t referenceWidth = 0;
    for (const auto samples : std::array { AntiAliasingMode::None, AntiAliasingMode::Msaa4x }) {
        // Establish the reference at 100% before testing undersampling.
        for (int scale : std::array { 100, 50, 75 }) {
            renderer.setAntiAliasingMode(samples);
            renderer.setRenderScalePercent(scale);
            const ImageData baseline = capture(false);
            const ImageData outlined = capture(true);
            const std::string label = std::to_string(scale) +
                (samples == AntiAliasingMode::None ? "-1x" : "-msaa4x");
            saveRippleEvidence(evidence / (label + "-baseline.png"), baseline);
            saveRippleEvidence(evidence / (label + "-outlined.png"), outlined);
            // At undersampled/MSAA edges the navy can share every covered
            // pixel with the orange face. Assert its unblended hue at 100%;
            // the other scales still require a dark contour, intact interior
            // and stable coverage rather than an impossible pure-blue pixel.
            const double weight = verifyInteractionOutlineImage(baseline, outlined, scale == 100);
            if (referenceWeight == 0.0) {
                referenceWeight = weight;
                referenceWidth = baseline.width;
            }
            verify(baseline.width == referenceWidth * static_cast<uint32_t>(scale) / 100,
                "Interaction outline fixture did not apply its requested render scale");
            std::cout << "Interaction outline " << label << ": normalized coverage=" << weight
                      << ", reference ratio=" << weight / referenceWeight << '\n';
            verify(weight > referenceWeight * 0.45 && weight < referenceWeight * 1.75,
                "Interaction outline width changed with render scale or MSAA");
            const ImageData occludedBaseline = capture(false, true);
            const ImageData occludedOutline = capture(true, true);
            verify(difference(occludedBaseline, occludedOutline, 0, 0,
                    occludedBaseline.width, occludedBaseline.height) == 0.0,
                "Interaction outline showed through an opaque occluder");
        }
    }
    renderer.setRenderScalePercent(100);
    RenderFrameData opaqueFrame = scene({ 0.18f, 0.18f, 0.18f, 1.0f }, false);
    opaqueFrame.skyCloudsEnabled = false;
    opaqueFrame.cameraOverride = RenderFrameData::CameraOverride {
        .position = { 2.4f, 5.0f, 5.8f },
        .forward = { -0.4f, -3.0f, -4.5f },
        .verticalFovDegrees = 28.0f,
    };
    bool opaqueInteriorsUnchanged = true;
    for (const auto samples : { AntiAliasingMode::None, AntiAliasingMode::Msaa4x }) {
        renderer.setAntiAliasingMode(samples);
        const ImageData background = captureFrame(opaqueFrame);
        for (const auto name : { "Knight", "EndPlate" }) {
            const auto model = manifest.findModelIdByName(name);
            verify(model.has_value(), "Opaque model outline fixture is missing a production model");
            const bool knight = std::string_view(name) == "Knight";
            opaqueFrame.tiles.push_back({
                .position = { 1.5f, 1.5f },
                .size = { 1.0f, 1.0f },
                .color = { 1.0f, 1.0f, 1.0f, 1.0f },
                .baseElevation = 1.0f,
                .height = knight ? 1.0f : config::surfaceEntityHeight,
                .showGrid = false,
                .model = *model,
                .animation = knight ? manifest.animationIdByName("RogueIdle") : noAnimation,
                .animationInstanceId = knight ? 1U : 0U,
                .animationTimeSeconds = 0.25f,
                .effect = knight ? RenderSurfaceEffect::Standard : RenderSurfaceEffect::PlateEnergy,
            });
            renderer.waitForAssets(renderAssetRequirementsForFrame(opaqueFrame));
            const ImageData baseline = captureFrame(opaqueFrame);
            verify(renderer.renderStats().unavailableModels == 0,
                "Opaque model outline fixture did not finish loading its model");
            opaqueFrame.tiles.back().interactionOutline = true;
            const ImageData outlined = captureFrame(opaqueFrame);
            const std::string label = std::string(name) +
                (samples == AntiAliasingMode::None ? "-1x" : "-msaa4x");
            saveRippleEvidence(evidence / (label + "-background.png"), background);
            saveRippleEvidence(evidence / (label + "-baseline.png"), baseline);
            saveRippleEvidence(evidence / (label + "-outlined.png"), outlined);
            opaqueInteriorsUnchanged &= verifyOpaqueModelOutlineImage(background, baseline, outlined, label);
            opaqueFrame.tiles.erase(opaqueFrame.tiles.end() - 1);
        }
    }
    verify(opaqueInteriorsUnchanged, "Opaque model outline repainted a model's interior");

    RenderFrameData transparentCube = makeFrame(false);
    transparentCube.tiles.back().blurBehind = true;
    transparentCube.tiles.back().color = { 1.0f, 0.30f, 0.03f, 0.65f };
    const ImageData transparentBaseline = captureFrame(transparentCube);
    transparentCube.tiles.back().interactionOutline = true;
    const ImageData transparentOutlined = captureFrame(transparentCube);
    saveRippleEvidence(evidence / "transparent-cube-baseline.png", transparentBaseline);
    saveRippleEvidence(evidence / "transparent-cube-outlined.png", transparentOutlined);
    // A translucent navy edge over the orange face can retain an orange hue;
    // the opaque cases above verify hue, while this case checks its coverage.
    (void)verifyInteractionOutlineImage(transparentBaseline, transparentOutlined, false);

    const auto glass = manifest.findModelIdByName("Glass");
    verify(glass.has_value(), "Interaction outline fixture is missing the Glass model");
    RenderFrameData glassFrame = makeFrame(false);
    glassFrame.tiles.back().model = *glass;
    glassFrame.tiles.back().color = { 1.0f, 1.0f, 1.0f, 1.0f };
    renderer.waitForAssets(renderAssetRequirementsForFrame(glassFrame));
    const ImageData glassBaseline = captureFrame(glassFrame);
    verify(renderer.renderStats().unavailableModels == 0,
        "Interaction outline Glass fixture did not finish loading its model");
    const uint32_t glassBaselineDraws = renderer.renderStats().drawCalls;
    glassFrame.tiles.back().interactionOutline = true;
    const ImageData glassOutlined = captureFrame(glassFrame);
    verify(renderer.renderStats().drawCalls > glassBaselineDraws,
        "Interaction outline did not draw the resident transparent Glass model");
    saveRippleEvidence(evidence / "glass-baseline.png", glassBaseline);
    saveRippleEvidence(evidence / "glass-outlined.png", glassOutlined);
    verify(difference(glassBaseline, glassOutlined, 0, 0,
            glassBaseline.width, glassBaseline.height) > 0.0,
        "Interaction outline did not visibly contour the transparent Glass model");
    // Transparent geometry contributes no self-depth. An expanded back hull
    // would consequently paint the whole center navy; a surface contour must
    // preserve the view through the broad, camera-facing part of real Glass.
    const double glassInteriorChange = difference(glassBaseline, glassOutlined,
        glassBaseline.width * 48 / 100, glassBaseline.height * 46 / 100,
        glassBaseline.width * 52 / 100, glassBaseline.height * 54 / 100);
    std::cout << "Transparent Glass: interior change=" << glassInteriorChange << '\n';
    verify(glassInteriorChange < 0.1,
        "Interaction outline filled the transparent Glass model's interior");

    for (const auto type : { TileType::Crystal, TileType::SkippingCrystal }) {
        RenderFrameData crystalFrame = makeFrame(false);
        auto& crystal = crystalFrame.tiles.back();
        crystal.model = manifest.modelForTile(type);
        verify(!crystal.model.isCube(), "Interaction outline fixture is missing a crystal model");
        crystal.color = tileColor(type);
        crystal.blurBehind = true;
        crystal.facetedInteractionOutline = true;
        renderer.waitForAssets(renderAssetRequirementsForFrame(crystalFrame));
        for (const auto samples : { AntiAliasingMode::None, AntiAliasingMode::Msaa4x }) {
            renderer.setAntiAliasingMode(samples);
            crystal.interactionOutline = false;
            const ImageData baseline = captureFrame(crystalFrame);
            crystal.interactionOutline = tileTypeHasInteractionOutline(type);
            const ImageData outlined = captureFrame(crystalFrame);
            verify(difference(baseline, outlined, 0, 0, baseline.width, baseline.height) > 0.0,
                "Interaction outline did not visibly contour a crystal model");
            verify(difference(baseline, outlined,
                    baseline.width * 48 / 100, baseline.height * 46 / 100,
                    baseline.width * 52 / 100, baseline.height * 54 / 100) < 0.1,
                "Interaction outline filled a crystal model's interior");
        }
    }

    using OccludedPieces = RenderFrameData::OccludedPieces;
    const auto verifyOccludedPiece = [&](TileType type, OccludedPieces shown,
                                         const std::string& label) {
        RenderFrameData debugFrame = makeFrame(false);
        debugFrame.tiles.erase(debugFrame.tiles.end() - 1);
        debugFrame.cameraOverride->position = { 1.5f, 1.5f, 10.0f };
        debugFrame.lighting.shadows.enabled = false;
        const ImageData floor = captureFrame(debugFrame);
        auto tile = tileVisual(type, { 1, 1, 1 }, manifest, {});
        verify(!tile.model.isCube(), "Debug silhouette fixture is missing its production model");
        tile.animationTimeSeconds = 0.25f;
        tile.animationCrossfades = false;
        debugFrame.tiles.push_back(tile);
        renderer.waitForAssets(renderAssetRequirementsForFrame(debugFrame));
        const ImageData visible = captureFrame(debugFrame);
        debugFrame.occludedPieces = shown;
        const ImageData visibleDebug = captureFrame(debugFrame);

        debugFrame.tiles.push_back({
            .position = { 0.0f, 0.0f },
            .size = { 3.0f, 3.0f },
            .color = { 0.55f, 0.55f, 0.55f, 1.0f },
            .baseElevation = 3.0f,
            .height = 0.3f,
            .showGrid = false,
        });
        debugFrame.occludedPieces = OccludedPieces::Hidden;
        const ImageData occluded = captureFrame(debugFrame);
        debugFrame.occludedPieces = shown;
        const ImageData occludedDebug = captureFrame(debugFrame);
        debugFrame.tiles.erase(debugFrame.tiles.begin() + 1);
        debugFrame.occludedPieces = OccludedPieces::Hidden;
        const ImageData wallOnly = captureFrame(debugFrame);
        saveRippleEvidence(evidence / (label + "-visible-baseline.png"), visible);
        saveRippleEvidence(evidence / (label + "-visible-debug.png"), visibleDebug);
        saveRippleEvidence(evidence / (label + "-hidden-baseline.png"), occluded);
        saveRippleEvidence(evidence / (label + "-hidden-debug.png"), occludedDebug);
        std::cout << "Checking occluded piece " << label << '\n';
        verify(difference(visible, visibleDebug, 0, 0, visible.width, visible.height) == 0.0,
            "Debug silhouette changed a fully visible entity");
        verify(difference(wallOnly, occluded, 0, 0, occluded.width, occluded.height) == 0.0,
            "Debug silhouette fixture did not fully cover its entity");

        const auto visiblyChanged = [](const ImageData& first, const ImageData& second,
                                         std::size_t offset) {
            for (std::size_t channel = 0; channel < 3; ++channel) {
                if (std::abs(std::to_integer<int>(first.rgba[offset + channel]) -
                        std::to_integer<int>(second.rgba[offset + channel])) > 6) {
                    return true;
                }
            }
            return false;
        };
        std::size_t entityPixels = 0;
        std::size_t silhouettePixels = 0;
        std::size_t overlappingPixels = 0;
        for (std::size_t offset = 0; offset < visible.rgba.size(); offset += 4) {
            const bool showsEntity = visiblyChanged(floor, visible, offset);
            const bool showsSilhouette = visiblyChanged(occluded, occludedDebug, offset);
            entityPixels += showsEntity;
            silhouettePixels += showsSilhouette;
            overlappingPixels += showsEntity && showsSilhouette;
        }
        verify(entityPixels > 50, "Debug silhouette fixture did not draw its visible entity");
        verify(overlappingPixels > 20 && silhouettePixels < entityPixels * 3,
            "Debug view did not draw a localized silhouette of the hidden entity");
    };
    for (const auto samples : { AntiAliasingMode::None, AntiAliasingMode::Msaa4x }) {
        renderer.setAntiAliasingMode(samples);
        const std::string suffix = samples == AntiAliasingMode::None ? "-1x" : "-msaa4x";
        for (const auto shown : { OccludedPieces::Outlined, OccludedPieces::Highlighted }) {
            const std::string label =
                (shown == OccludedPieces::Outlined ? "-outlined" : "-highlighted") + suffix;
            verifyOccludedPiece(TileType::End, shown, "occluded-end" + label);
            verifyOccludedPiece(TileType::Knight, shown, "occluded-knight" + label);
        }
    }
    // A crystal in a block that it fills shows as well, also with a piece on
    // the block. The near side of its box is as near as the block itself.
    const auto buriedCrystal = [&](OccludedPieces shown) {
        RenderFrameData frame = makeFrame(false);
        frame.tiles.erase(frame.tiles.end() - 1);
        const Vec3 position { 1.5f, 5.0f, 9.0f };
        frame.cameraOverride = RenderFrameData::CameraOverride {
            .position = position, .forward = normalize(Vec3 { 1.5f, 1.5f, 1.5f } - position) };
        frame.lighting.shadows.enabled = false;
        frame.occludedPieces = shown;
        frame.tiles.push_back({
            .cell = { 1, 1, 1 },
            .position = { 1.0f, 1.0f },
            .color = { 0.55f, 0.55f, 0.55f, 1.0f },
            .baseElevation = 1.0f,
            .height = 1.0f,
            .showGrid = false,
        });
        auto crystal = tileVisual(TileType::Crystal, { 1, 1, 1 }, manifest, {});
        crystal.insideTerrain = true;
        crystal.renderableId = 7;
        frame.tiles.push_back(crystal);
        frame.tiles.push_back(tileVisual(TileType::PressurePlate, { 1, 1, 2 }, manifest, {}));
        renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
        return captureFrame(frame);
    };
    for (const auto samples : { AntiAliasingMode::None, AntiAliasingMode::Msaa4x }) {
        renderer.setAntiAliasingMode(samples);
        const std::string suffix = samples == AntiAliasingMode::None ? "-1x.png" : "-msaa4x.png";
        const ImageData plain = buriedCrystal(OccludedPieces::Hidden);
        const ImageData outlined = buriedCrystal(OccludedPieces::Outlined);
        saveRippleEvidence(evidence / ("buried-crystal-baseline" + suffix), plain);
        saveRippleEvidence(evidence / ("buried-crystal-outlined" + suffix), outlined);
        verify(difference(plain, outlined, 0, 0, plain.width, plain.height) > 0.02,
            "A crystal inside a block did not show through it");
    }
    // The front of a portal hides what is behind it, although it is drawn with
    // the translucent faces. Its back is an empty hoop, and hides nothing.
    const auto withPortal = [&](float side, OccludedPieces shown) {
        constexpr GridPosition3 cell { 2, 1, 1 };
        constexpr Vec3 opening { 2.5f, 1.0f, 1.8f };
        RenderFrameData frame = makeFrame(false);
        frame.tiles.erase(frame.tiles.end() - 1);
        const Vec3 position = opening + Vec3 { 0.0f, side * 4.0f, 3.0f };
        frame.cameraOverride = RenderFrameData::CameraOverride {
            .position = position, .forward = normalize(opening - position) };
        frame.lighting.shadows.enabled = false;
        frame.occludedPieces = shown;
        // Behind the opening as the camera sees it, whichever side that is on.
        frame.tiles.push_back(tileVisual(TileType::PressurePlate,
            { cell.x, side > 0.0f ? cell.y - 1 : cell.y, cell.z }, manifest, {}));
        renderFrameParts::appendPortalVisual(frame,
            tileVisual(TileType::PortalNorth, cell, manifest, {}), TileType::PortalNorth);
        renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
        return captureFrame(frame);
    };
    const auto middleBrightness = [](const ImageData& image) {
        uint64_t sum = 0;
        uint64_t count = 0;
        for (uint32_t row = image.height * 48 / 100; row < image.height * 52 / 100; ++row) {
            for (uint32_t column = image.width * 48 / 100; column < image.width * 52 / 100; ++column) {
                for (uint32_t channel = 0; channel < 3; ++channel, ++count) {
                    sum += std::to_integer<uint32_t>(
                        image.rgba[(row * image.width + column) * 4 + channel]);
                }
            }
        }
        return static_cast<double>(sum) / static_cast<double>(count);
    };
    const auto wholeDifference = [&](const ImageData& left, const ImageData& right) {
        return difference(left, right, 0, 0, left.width, left.height);
    };
    for (const auto samples : { AntiAliasingMode::None, AntiAliasingMode::Msaa4x }) {
        renderer.setAntiAliasingMode(samples);
        const std::string suffix = samples == AntiAliasingMode::None ? "-1x.png" : "-msaa4x.png";
        const ImageData front = withPortal(1.0f, OccludedPieces::Hidden);
        const ImageData frontOutlined = withPortal(1.0f, OccludedPieces::Outlined);
        const ImageData back = withPortal(-1.0f, OccludedPieces::Hidden);
        const ImageData backOutlined = withPortal(-1.0f, OccludedPieces::Outlined);
        saveRippleEvidence(evidence / ("portal-front-baseline" + suffix), front);
        saveRippleEvidence(evidence / ("portal-front-outlined" + suffix), frontOutlined);
        saveRippleEvidence(evidence / ("portal-back-baseline" + suffix), back);
        saveRippleEvidence(evidence / ("portal-back-outlined" + suffix), backOutlined);
        std::cout << "Portal middle: front=" << middleBrightness(front)
                  << ", back=" << middleBrightness(back) << '\n';
        verify(wholeDifference(front, frontOutlined) > 0.0,
            "A plate behind the front of a portal was not outlined");
        verify(wholeDifference(back, backOutlined) == 0.0,
            "A plate in plain sight through the back of a portal was outlined");
        verify(middleBrightness(back) > middleBrightness(front) + 40.0,
            "The back of a portal looks like its front");
    }

    // An outline waits until three quarters of an object are hidden. A roof
    // covers a block from the right, seen from straight above; `besides` adds a
    // second block in plain sight.
    enum class Besides : uint8_t { Nothing, PartOfIt, AnotherObject };
    const auto underRoof = [&](float share, OccludedPieces shown, Besides besides) {
        constexpr float cameraHeight = 10.0f;
        constexpr float blockTop = 2.0f;
        constexpr float roofTop = 3.3f;
        RenderFrameData frame = makeFrame(false);
        frame.tiles.erase(frame.tiles.end() - 1);
        frame.cameraOverride->position = { 1.5f, 1.5f, cameraHeight };
        frame.lighting.shadows.enabled = false;
        frame.occludedPieces = shown;
        RenderFrameData::Tile block {
            .cell = { 1, 1, 1 },
            .position = { 1.0f, 1.0f },
            .color = { 0.4f, 0.2f, 0.1f, 1.0f },
            .baseElevation = 1.0f,
            .height = blockTop - 1.0f,
            .showGrid = false,
            .interactionOutline = true,
        };
        frame.tiles.push_back(block);
        if (besides != Besides::Nothing) {
            block.position.x -= 1.0f;
            block.renderableId = besides == Besides::AnotherObject ? 7 : 0;
            frame.tiles.push_back(block);
        }
        const float edge = (0.5f - share) * (cameraHeight - roofTop) / (cameraHeight - blockTop);
        frame.tiles.push_back({
            .position = { 1.5f + edge, 0.0f },
            .size = { 1.5f, 3.0f },
            .color = { 0.1f, 0.1f, 0.1f, 1.0f },
            .baseElevation = 3.0f,
            .height = roofTop - 3.0f,
            .showGrid = false,
        });
        return captureFrame(frame);
    };
    const auto shownUnderRoof = [&](float share, OccludedPieces shown,
                                     Besides besides = Besides::Nothing) {
        return wholeDifference(underRoof(share, OccludedPieces::Hidden, besides),
            underRoof(share, shown, besides));
    };
    for (const auto samples : { AntiAliasingMode::None, AntiAliasingMode::Msaa4x }) {
        renderer.setAntiAliasingMode(samples);
        verify(shownUnderRoof(0.70f, OccludedPieces::Outlined) == 0.0,
            "A piece was outlined with less than three quarters of it hidden");
        verify(shownUnderRoof(0.70f, OccludedPieces::Highlighted) > 0.0,
            "The debug view left out a piece that is partly hidden");
        const double fading = shownUnderRoof(0.775f, OccludedPieces::Outlined);
        const double full = shownUnderRoof(0.85f, OccludedPieces::Outlined);
        std::cout << "Outline under a roof: fading=" << fading << ", full=" << full << '\n';
        verify(fading > 0.0 && full > fading * 1.3,
            "An outline did not fade in from three quarters on");
        verify(shownUnderRoof(0.95f, OccludedPieces::Outlined, Besides::PartOfIt) == 0.0,
            "The hidden part of an object in plain sight was outlined");
        verify(shownUnderRoof(0.95f, OccludedPieces::Outlined, Besides::AnotherObject) > 0.0,
            "Another object in its cell kept a hidden piece from being outlined");
    }

    // From above, a rock covers only the foot of the one right behind it.
    const auto withRocks = [&](OccludedPieces shown) {
        RenderFrameData frame = makeFrame(false);
        frame.tiles.erase(frame.tiles.end() - 1);
        frame.cameraPitchDegrees = 30.0f;
        frame.cameraOverride.reset();
        frame.occludedPieces = shown;
        for (const int row : { 1, 2 }) {
            frame.tiles.push_back(tileVisual(TileType::Rock, { 1, row, 1 }, manifest, {}));
        }
        renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
        return captureFrame(frame);
    };
    verify(wholeDifference(withRocks(OccludedPieces::Hidden),
               withRocks(OccludedPieces::Outlined)) == 0.0,
        "A rock was outlined over the one in front of it");

    // A long label at the board's center should fill this narrow inset while
    // leaving the editor panels on both sides untouched.
    constexpr UiRect inset { {420, 96}, {80, 160} };
    auto labelFrame = makeFrame(false);
    const auto baseline = captureFrame(labelFrame, inset);
    labelFrame.debugItemLabels.push_back({ {2, 2, 1}, {123, 456, 789} });
    const auto labeled = captureFrame(labelFrame, inset);
    const auto x = [&](uint32_t value) { return value * baseline.width / 640U; };
    const auto y = [&](uint32_t value) { return value * baseline.height / 360U; };
    verify(difference(baseline, labeled, x(420), y(96), x(500), y(176)) > 1.0,
        "Maker debug coordinate label missed its projected board position");
    verify(difference(baseline, labeled, 0, 0, x(420), baseline.height) == 0.0 &&
            difference(baseline, labeled, x(500), 0, baseline.width, baseline.height) == 0.0,
        "Maker debug coordinate label leaked outside the scene viewport");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported an interaction outline rendering error");
}

void verifyWaterStreams(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const auto captureFrame = [&](const RenderFrameData& frame) {
        for (int slot = 0; slot < 3; ++slot) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(frame), ui.drawData(), false);
            verify(!renderer.hasFatalFailure(), "Water fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    const auto capture = [&](uint32_t flow, float time) {
        auto frame = scene({ 0.16f, 0.18f, 0.22f, 1.0f }, false);
        frame.boardWidth = 1;
        frame.boardHeight = 1;
        frame.cameraExtent = { 0, 0, 0, 1, 1, 2 };
        frame.cameraPitchDegrees = 0.0f;
        frame.skyCloudsEnabled = false;
        frame.tiles.front().size = { 1.0f, 1.0f };
        frame.waterGridBounds = { .width = 1, .height = 1 };
        frame.waterAnimationTimeSeconds = time;
        frame.waterRendering.rippleSpeed = 1.0f;
        frame.waterRendering.primaryRippleOpacity = 0.0f;
        frame.waterRendering.secondaryRippleOpacity = 0.0f;
        frame.waterRendering.reflectionStrength = 0.0f;
        frame.waterRendering.refractionStrength = 0.0f;
        frame.waterRendering.underwaterCausticStrength = 0.0f;
        frame.waterSurfaces.push_back({
            .color = frame.waterRendering.surfaceColor,
            .elevation = 1.02f,
            .streamDirection = flow,
            .streamBoundaryMask = 15,
        });
        return captureFrame(frame);
    };
    const auto quietEarly = capture(0, 0.17f);
    const auto quietLate = capture(0, 0.40f);
    std::array<ImageData, 4> straights;
    const auto evidence = std::filesystem::current_path() / "out" / "water-stream-evidence";
    std::filesystem::create_directories(evidence);
    for (uint32_t flow = 1; flow <= 12; ++flow) {
        const auto early = capture(flow, 0.17f);
        const auto late = capture(flow, 0.40f);
        const double visible = difference(quietEarly, early, 0, 0, early.width, early.height);
        double animation = 0.0;
        for (std::size_t pixel = 0; pixel < early.rgba.size(); pixel += 4) {
            for (std::size_t channel = 0; channel < 3; ++channel) {
                const auto sample = pixel + channel;
                const int first = std::to_integer<int>(early.rgba[sample]) -
                    std::to_integer<int>(quietEarly.rgba[sample]);
                const int second = std::to_integer<int>(late.rgba[sample]) -
                    std::to_integer<int>(quietLate.rgba[sample]);
                animation += std::abs(second - first);
            }
        }
        animation /= static_cast<double>(early.width) * early.height * 3.0;
        std::cout << "Water stream " << flow << ": contrast=" << visible
                  << ", animation=" << animation << '\n';
        verify(visible > 0.5, "Water stream foam was not clearly visible");
        verify(animation > 0.5, "Water stream foam did not visibly advance");
        if (flow <= 4) {
            straights[flow - 1] = early;
        } else {
            const uint32_t incoming = (flow - 5) % 4;
            const uint32_t exit = (incoming + (flow <= 8 ? 1U : 3U)) % 4;
            verify(difference(straights[exit], early, 0, 0, early.width, early.height) > 0.5,
                "Curved water stream rendered as a straight stream");
        }
        saveRippleEvidence(evidence / ("flow-" + std::to_string(flow) + ".png"), early);
    }

    // The raised pool should meet the floor along both visible sides. Compare
    // against the same top alone, sampling just above the floor and below the lip.
    const auto puzzle = Puzzle::loadFromLayers({
        { "....", "....", "....", "...." },
        { "    ", " WW ", " WW ", "C   " },
    }, "raised water");
    const auto state = rules::initialState(puzzle);
    GameplayPresentation presentation;
    presentation.resetEntities(state);
    auto pool = RenderFrameBuilder::buildGameplay({
        .manifest = manifest, .puzzle = puzzle, .state = state,
        .projectedState = state, .presentation = presentation, .settings = {},
    });
    pool.skyCloudsEnabled = false;
    pool.cameraOverride = RenderFrameData::CameraOverride {
        .position = { 5.7f, 7.0f, 4.5f }, .forward = { -3.7f, -5.0f, -3.2f },
        .verticalFovDegrees = 30.0f,
    };
    renderer.waitForAssets(renderAssetRequirementsForFrame(pool));
    const auto raised = captureFrame(pool);
    for (auto& surface : pool.waterSurfaces) surface.exposedSides = 0;
    const auto topOnly = captureFrame(pool);
    saveRippleEvidence(evidence / "raised-water.png", raised);
    saveRippleEvidence(evidence / "raised-water-top-only.png", topOnly);
    const auto prepared = renderer.prepareFrame(pool);
    for (const float z : { 1.15f, 1.65f }) {
        for (const Vec3 point : { Vec3 { 2.5f, 3.0f, z }, Vec3 { 3.0f, 1.5f, z } }) {
            const auto pixel = renderer.projectToPixels(prepared, point);
            verify(pixel && pixel->x >= 3 && pixel->y >= 3 &&
                    pixel->x + 3 <= static_cast<float>(raised.width) &&
                    pixel->y + 3 <= static_cast<float>(raised.height),
                "Raised water side sample fell outside the image");
            const auto x = static_cast<uint32_t>(pixel->x);
            const auto y = static_cast<uint32_t>(pixel->y);
            verify(difference(raised, topOnly, x - 3, y - 3, x + 3, y + 3) > 8.0,
                "Exposed water side left a gap between the surface and floor");
        }
    }
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a water stream rendering error");
}

void verifySunkenRocks(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache,
    bool shorelines = false)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    PresentationSettings settings;
    settings.applyTileScales(manifest);
    constexpr Vec4 blueWater { .025f, .30f, .75f, .72f };
    constexpr Vec4 redWater { .70f, .025f, .12f, .72f };
    const auto makeFrame = [&](TileType type, bool rock, bool water, Vec4 waterColor) {
        RenderFrameData frame;
        frame.viewMode = RenderViewMode::Isometric3D;
        frame.boardWidth = 3;
        frame.boardHeight = 3;
        frame.boardDepth = 2;
        frame.skyCloudsEnabled = false;
        frame.cameraOverride = RenderFrameData::CameraOverride {
            .position = { 4.0f, 6.0f, 4.5f },
            .forward = { -2.5f, -4.5f, -4.05f },
            .verticalFovDegrees = 30.0f,
        };
        frame.lighting.ambient = { .color = { 1, 1, 1 }, .intensity = 1.0f };
        frame.lighting.sun.intensity = 0.0f;
        frame.tiles.push_back({
            .position = { 0, 0 }, .size = { 3, 3 },
            .color = { .50f, .52f, .54f, 1 },
            .baseElevation = -.35f, .height = 0.0f, .showGrid = false,
        });
        if (rock) {
            // Use the production model, aspect-preserving normalization and
            // manifest scale. A settled water filler keeps its base one layer
            // below its logical cell; its small crown rises above the water.
            auto visual = tileVisual(type, { 1, 1, 0 }, manifest, settings);
            visual.showGrid = false;
            visual.interactionOutline = false;
            frame.tiles.push_back(visual);
        }
        if (water) {
            frame.waterSurfaces.push_back({
                .position = { 0, 0 }, .size = { 3, 3 }, .color = waterColor,
                .elevation = 1.0f - config::waterDepthBelowGround,
            });
            frame.waterGridBounds = { .width = 3, .height = 3 };
            // Fixed tint and opaque depth isolate submerged-body composition
            // from moving ripples, reflection, refraction and caustics.
            frame.waterRendering.reflectionStrength = 0.0f;
            frame.waterRendering.refractionStrength = 0.0f;
            frame.waterRendering.underwaterCausticStrength = 0.0f;
            frame.waterRendering.primaryRippleOpacity = 0.0f;
            frame.waterRendering.secondaryRippleOpacity = 0.0f;
            frame.waterRendering.primaryShorelineOpacity = 0.0f;
            frame.waterRendering.secondaryShorelineOpacity = 0.0f;
        }
        return frame;
    };
    const auto capture = [&](const RenderFrameData& frame) {
        for (int repeat = 0; repeat < 3; ++repeat) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(frame), ui.drawData());
            verify(!renderer.hasFatalFailure(), "Sunken rock fixture failed to render");
            verify(renderer.renderStats().unavailableModels == 0,
                "Sunken rock fixture dropped a production rock model");
        }
        return renderer.captureRenderedFrame();
    };
    const auto evidence = std::filesystem::current_path() / "out" /
        (shorelines ? "sunken-object-shoreline-evidence" : "sunken-rock-evidence");
    std::filesystem::create_directories(evidence);
    std::vector<TileType> objectTypes { TileType::Rock, TileType::RoundRock };
    if (shorelines) objectTypes.push_back(TileType::Ice);
    for (TileType type : objectTypes) {
        const auto production = makeFrame(type, true, true, blueWater);
        verify(!manifest.modelForTile(type).isCube(),
            "Sunken rock fixture requires the production authored rock model");
        renderer.waitForAssets(renderAssetRequirementsForFrame(production));
        const auto empty = capture(makeFrame(type, false, false, blueWater));
        const auto dry = capture(makeFrame(type, true, false, blueWater));
        const auto submerged = capture(production);
        const auto alternateWater = capture(makeFrame(type, true, true, redWater));
        const std::string label = type == TileType::Rock ? "rock"
            : type == TileType::RoundRock ? "round-rock" : "ice";
        saveRippleEvidence(evidence / (label + "-dry.png"), dry);
        saveRippleEvidence(evidence / (label + "-in-water.png"), submerged);
        saveRippleEvidence(evidence / (label + "-alternate-water.png"), alternateWater);
        const auto channel = [](const ImageData& image, std::size_t pixel, std::size_t component) {
            return std::to_integer<int>(image.rgba[pixel * 4 + component]);
        };
        const auto pixelDifference = [&](const ImageData& left, const ImageData& right,
                                         std::size_t pixel) {
            double sum = 0.0;
            for (std::size_t component = 0; component < 3; ++component) {
                sum += std::abs(channel(left, pixel, component) -
                    channel(right, pixel, component));
            }
            return sum / 3.0;
        };
        const auto rockPixel = [&](std::size_t pixel) {
            return pixelDifference(empty, dry, pixel) > 12.0;
        };
        uint64_t capPixels = 0;
        uint64_t underwaterPixels = 0;
        uint64_t surroundingWaterPixels = 0;
        double underwaterTint = 0.0;
        for (uint32_t y = 1; y + 1 < dry.height; ++y) {
            for (uint32_t x = 1; x + 1 < dry.width; ++x) {
                const std::size_t pixel = static_cast<std::size_t>(y) * dry.width + x;
                const double waterChange = pixelDifference(submerged, alternateWater, pixel);
                if (!rockPixel(pixel)) {
                    if (waterChange > 12.0) ++surroundingWaterPixels;
                    continue;
                }
                // Exclude silhouette coverage and its one-pixel antialiasing
                // seam, so a cap assertion tests opaque rock interiors.
                if (!rockPixel(pixel - 1) || !rockPixel(pixel + 1) ||
                    !rockPixel(pixel - dry.width) || !rockPixel(pixel + dry.width)) continue;
                if (waterChange < 1.0 && pixelDifference(dry, submerged, pixel) < 1.0) {
                    ++capPixels;
                } else if (waterChange > 12.0 && pixelDifference(dry, submerged, pixel) > 6.0) {
                    ++underwaterPixels;
                    underwaterTint += (channel(submerged, pixel, 2) - channel(submerged, pixel, 0)) -
                        (channel(dry, pixel, 2) - channel(dry, pixel, 0));
                }
            }
        }
        const double meanTint = underwaterTint / static_cast<double>(std::max<uint64_t>(underwaterPixels, 1));
        std::cout << "Sunken " << label << ": opaque cap=" << capPixels
                  << ", submerged body=" << underwaterPixels << ", body blue tint=" << meanTint
                  << ", surrounding water=" << surroundingWaterPixels << '\n';
        if (type != TileType::Ice) {
            verify(capPixels > 20, "Sunken rock lost its opaque walkable crown above the water");
            verify(underwaterPixels > 100 && meanTint > 10.0,
                "Water did not visibly tint the submerged body of the production rock");
            verify(capPixels < (capPixels + underwaterPixels) * .75,
                "Sunken rock showed a mostly dry body instead of a small exposed crown");
        }
        verify(surroundingWaterPixels > 1000,
            "The production rock was not surrounded by visible water");
        verify(renderer.assetLoadingStats().failedAssets == 0,
            "Sunken rock fixture had an asset upload failure");
        if (!shorelines) continue;

        const auto foamFrame = [&](bool enabled, float time, bool object = true) {
            auto frame = makeFrame(type, object, true, blueWater);
            frame.waterAnimationTimeSeconds = time;
            const auto defaults = RenderFrameData::defaultWaterRendering();
            frame.waterRendering.primaryShorelineOpacity = enabled
                ? defaults.primaryShorelineOpacity : 0.0f;
            frame.waterRendering.secondaryShorelineOpacity = enabled
                ? defaults.secondaryShorelineOpacity : 0.0f;
            // No terrain-bank masks: only the real object's depth contour can
            // generate shoreline foam in this pool.
            verify(frame.waterSurfaces.front().shorelineMask == 0,
                "Sunken object foam fixture accidentally enabled a terrain bank");
            return frame;
        };
        constexpr float earlyTime = .23f;
        constexpr float lateTime = .91f;
        const auto earlyOff = capture(foamFrame(false, earlyTime));
        const auto earlyOn = capture(foamFrame(true, earlyTime));
        const auto lateOff = capture(foamFrame(false, lateTime));
        const auto lateOn = capture(foamFrame(true, lateTime));
        saveRippleEvidence(evidence / (label + "-foam-off.png"), earlyOff);
        saveRippleEvidence(evidence / (label + "-foam-early.png"), earlyOn);
        saveRippleEvidence(evidence / (label + "-foam-late.png"), lateOn);
        const auto earlyFoam = rippleImageDifference(earlyOff, earlyOn);
        const auto lateFoam = rippleImageDifference(lateOff, lateOn);

        // Dilate the authored model's silhouette by a small world-scale band
        // (about .1 tile at this camera), retaining its actual rounded contour.
        std::vector<uint8_t> nearObject(static_cast<std::size_t>(dry.width) * dry.height, 0);
        constexpr int contourPixels = 12;
        for (int y = 0; y < static_cast<int>(dry.height); ++y) {
            for (int x = 0; x < static_cast<int>(dry.width); ++x) {
                const std::size_t pixel = static_cast<std::size_t>(y) * dry.width + x;
                if (!rockPixel(pixel)) continue;
                for (int dy = -contourPixels; dy <= contourPixels; ++dy) {
                    const int targetY = y + dy;
                    if (targetY < 0 || targetY >= static_cast<int>(dry.height)) continue;
                    for (int dx = -contourPixels; dx <= contourPixels; ++dx) {
                        const int targetX = x + dx;
                        if (targetX < 0 || targetX >= static_cast<int>(dry.width) ||
                            dx * dx + dy * dy > contourPixels * contourPixels) continue;
                        nearObject[static_cast<std::size_t>(targetY) * dry.width + targetX] = 1;
                    }
                }
            }
        }
        double nearContourWeight = 0.0;
        double animationWeight = 0.0;
        double positiveFoam = 0.0;
        double capChange = 0.0;
        uint64_t capInteriorPixels = 0;
        std::vector<uint8_t> dryCap(nearObject.size(), 0);
        if (type != TileType::Ice) {
            for (std::size_t pixel = 0; pixel < dryCap.size(); ++pixel) {
                // Exact baseline agreement rejects water-covered seam pixels
                // whose small coverage happened to differ by less than 1 RGB.
                dryCap[pixel] = rockPixel(pixel) &&
                    pixelDifference(dry, submerged, pixel) == 0.0 &&
                    pixelDifference(submerged, alternateWater, pixel) == 0.0;
            }
        }
        for (std::size_t pixel = 0; pixel < nearObject.size(); ++pixel) {
            const double earlyChange = pixelDifference(earlyOff, earlyOn, pixel);
            if (nearObject[pixel]) nearContourWeight += earlyChange;
            double signedEarlyChange = 0.0;
            for (std::size_t component = 0; component < 3; ++component) {
                const int earlyDelta = channel(earlyOn, pixel, component) -
                    channel(earlyOff, pixel, component);
                const int lateDelta = channel(lateOn, pixel, component) -
                    channel(lateOff, pixel, component);
                animationWeight += std::abs(earlyDelta - lateDelta) / 3.0;
                signedEarlyChange += earlyDelta / 3.0;
            }
            positiveFoam += std::max(signedEarlyChange, 0.0);
            // Erode two pixels in every direction, including the diagonals,
            // so the assertion measures opaque crown interiors, not the
            // silhouette/waterline seam or its filtered neighboring samples.
            const int x = static_cast<int>(pixel % dry.width);
            const int y = static_cast<int>(pixel / dry.width);
            bool capInterior = dryCap[pixel] && x >= 2 && y >= 2 &&
                x + 2 < static_cast<int>(dry.width) && y + 2 < static_cast<int>(dry.height);
            for (int dy = -2; capInterior && dy <= 2; ++dy) {
                for (int dx = -2; capInterior && dx <= 2; ++dx) {
                    const auto neighbor = static_cast<std::size_t>(y + dy) * dry.width + (x + dx);
                    capInterior = dryCap[neighbor] != 0;
                }
            }
            if (capInterior) {
                ++capInteriorPixels;
                capChange = std::max(capChange, std::max(earlyChange,
                    pixelDifference(lateOff, lateOn, pixel)));
            }
        }
        const double contourShare = nearContourWeight / std::max(earlyFoam.weight, 1.0);
        std::cout << "Sunken " << label << " shoreline: early=" << earlyFoam.weight
                  << ", late=" << lateFoam.weight << ", peak=" << earlyFoam.peak
                  << ", contour share=" << contourShare << ", animation=" << animationWeight
                  << ", exposed cap interior=" << capInteriorPixels
                  << ", exposed cap change=" << capChange << '\n';
        verify(earlyFoam.weight > 150.0 && earlyFoam.peak > 5.0 && positiveFoam > 100.0,
            "Shoreline foam was not visibly crashing around the sunken object's waterline");
        verify(contourShare > .90,
            "Sunken object shoreline foam spread beyond the object's actual contour");
        verify(animationWeight > 50.0 && animationWeight > earlyFoam.weight * .02,
            "Sunken object shoreline foam did not visibly animate");
        if (type != TileType::Ice) {
            verify(capInteriorPixels > 20,
                "Sunken object shoreline fixture did not retain a measurable opaque crown interior");
            verify(capChange < 1.0,
                "Sunken object shoreline foam repainted the opaque crown above the water");
            auto belowSurfaceOff = foamFrame(false, earlyTime);
            auto belowSurfaceOn = foamFrame(true, earlyTime);
            belowSurfaceOff.tiles.back().baseElevation -= .30f;
            belowSurfaceOn.tiles.back().baseElevation -= .30f;
            const auto fullySubmergedOff = capture(belowSurfaceOff);
            const auto fullySubmergedOn = capture(belowSurfaceOn);
            saveRippleEvidence(evidence / (label + "-fully-submerged-foam-off.png"), fullySubmergedOff);
            saveRippleEvidence(evidence / (label + "-fully-submerged-foam-enabled.png"), fullySubmergedOn);
            const auto falseContact = rippleImageDifference(fullySubmergedOff, fullySubmergedOn);
            std::cout << "Fully submerged " << label << ": false shoreline=" << falseContact.weight << '\n';
            verify(falseContact.weight == 0.0,
                "A wholly submerged rock incorrectly generated shoreline contact foam");
        }

        if (type == TileType::Rock) {
            const auto deepOff = capture(foamFrame(false, earlyTime, false));
            const auto deepOn = capture(foamFrame(true, earlyTime, false));
            saveRippleEvidence(evidence / "deep-flat-pool-foam-off.png", deepOff);
            saveRippleEvidence(evidence / "deep-flat-pool-foam-enabled.png", deepOn);
            verify(rippleImageDifference(deepOff, deepOn).weight == 0.0,
                "A deep flat pool floor incorrectly generated object shoreline foam");
            auto emptyOffFrame = foamFrame(false, earlyTime, false);
            auto emptyOnFrame = foamFrame(true, earlyTime, false);
            emptyOffFrame.tiles.clear();
            emptyOnFrame.tiles.clear();
            const auto emptyOff = capture(emptyOffFrame);
            const auto emptyOn = capture(emptyOnFrame);
            saveRippleEvidence(evidence / "empty-water-foam-enabled.png", emptyOn);
            verify(rippleImageDifference(emptyOff, emptyOn).weight == 0.0,
                "Empty water incorrectly generated object shoreline foam");
        }
    }
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a sunken rock rendering error");
}

void verifyWaterEntryRipples(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const auto makeFrame = [](std::optional<float> rippleAge, bool water = true,
                              float rippleElevation = 1.82f) {
        RenderFrameData frame = scene({ 0.16f, 0.18f, 0.22f, 1.0f }, water);
        frame.boardWidth = 8;
        frame.boardHeight = 8;
        // A vertical view makes the radial spread measurable without assuming
        // a particular perspective camera's world-to-screen projection.
        frame.cameraPitchDegrees = 0.0f;
        frame.tiles.front().size = { 8.0f, 8.0f };
        frame.waterAnimationTimeSeconds = 0.7f;
        if (water) {
            frame.waterSurfaces.front().size = { 8.0f, 8.0f };
            frame.waterGridBounds = { .width = 8, .height = 8 };
            frame.waterRendering.visualizeCausticsOnly = false;
            frame.waterRendering.primaryRippleOpacity = 0.0f;
            frame.waterRendering.secondaryRippleOpacity = 0.0f;
        }
        if (rippleAge) {
            frame.waterRipples[0] = {
                .position = { 4.0f, 4.0f, rippleElevation },
                .ageSeconds = *rippleAge,
            };
            frame.waterRippleCount = 1;
        }
        return frame;
    };
    const auto capture = [&](const RenderFrameData& main,
                             const std::optional<RenderFrameData>& preview = std::nullopt) {
        // Repeat across both frame slots: per-view ripple uniforms must not
        // depend on whichever descriptor slot was used in the prior capture.
        for (int frame = 0; frame < 3; ++frame) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            if (preview) {
                PuzzlePreviewOverlay::draw(ui, { 640, 360 });
            }
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(main, preview), ui.drawData(), bool(preview));
            verify(!renderer.hasFatalFailure(), "Water-entry ripple fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };

    const ImageData baseline = capture(makeFrame(std::nullopt));
    const ImageData early = capture(makeFrame(0.16f));
    const ImageData expanded = capture(makeFrame(0.55f));
    const ImageData fading = capture(makeFrame(1.35f));
    const ImageData expired = capture(makeFrame(1.5f));
    const auto earlyDifference = rippleImageDifference(baseline, early);
    const auto expandedDifference = rippleImageDifference(baseline, expanded);
    const auto fadingDifference = rippleImageDifference(baseline, fading);
    std::cout << "Water-entry ripple: early radius=" << earlyDifference.radiusPixels
              << ", expanded radius=" << expandedDifference.radiusPixels
              << ", expanded peak=" << expandedDifference.peak
              << ", fading peak=" << fadingDifference.peak << '\n';

    // Keep snapshots on failures as well as passes, under the ignored output
    // directory, so the actual shaded ring can be reviewed independently.
    const std::filesystem::path evidence = std::filesystem::current_path() /
        "out" / "water-ripple-evidence";
    std::filesystem::create_directories(evidence);
    saveRippleEvidence(evidence / "baseline.png", baseline);
    saveRippleEvidence(evidence / "early.png", early);
    saveRippleEvidence(evidence / "expanded.png", expanded);
    saveRippleEvidence(evidence / "fading.png", fading);
    saveRippleEvidence(evidence / "expired.png", expired);

    verify(earlyDifference.weight > 200.0 && earlyDifference.peak > 5.0,
        "Water-entry ripple did not visibly alter the shaded water");
    verify(expandedDifference.radiusPixels > earlyDifference.radiusPixels * 1.5,
        "Water-entry ripple did not expand away from its impact point");
    verify(expandedDifference.peak > 5.0 &&
            fadingDifference.peak < expandedDifference.peak * 0.6,
        "Water-entry ripple did not fade before its lifetime ended");
    verify(rippleImageDifference(baseline, expired).weight == 0.0,
        "Expired water-entry ripple still changed the water image");
    const auto skipFrame = [&](float age) {
        auto frame = makeFrame(age);
        frame.waterRipples[0].radiusScale = 0.35f;
        frame.waterRipples[0].intensity = 0.75f;
        return frame;
    };
    const auto skipEarly = capture(skipFrame(0.16f));
    const auto skipExpanded = capture(skipFrame(0.55f));
    const auto skipFading = capture(skipFrame(1.35f));
    const auto skipEarlyDifference = rippleImageDifference(baseline, skipEarly);
    const auto skipExpandedDifference = rippleImageDifference(baseline, skipExpanded);
    const auto skipFadingDifference = rippleImageDifference(baseline, skipFading);
    saveRippleEvidence(evidence / "skip-early.png", skipEarly);
    saveRippleEvidence(evidence / "skip-expanded.png", skipExpanded);
    saveRippleEvidence(evidence / "skip-fading.png", skipFading);
    verify(skipEarlyDifference.weight > 20.0 && skipEarlyDifference.peak > 3.0,
        "Round rock skip ring was not visible on the water");
    verify(skipExpandedDifference.radiusPixels > skipEarlyDifference.radiusPixels * 1.4 &&
        skipExpandedDifference.radiusPixels < expandedDifference.radiusPixels * 0.65,
        "Round rock skip ring did not stay small while expanding");
    verify(skipFadingDifference.peak < skipExpandedDifference.peak * 0.6,
        "Round rock skip ring did not lose intensity with age");
    // Capture the new asset through the same lighting and crop as the editor
    // palette. This also exercises its real GPU mesh/material upload.
    const auto rockFrame = tileThumbnails::buildBakeFrame(
        TileType::RoundRock, manifest, PresentationSettings {});
    renderer.waitForAssets(renderAssetRequirementsForFrame(rockFrame));
    const auto rockImage = capture(rockFrame);
    const auto crop = tileThumbnails::cropFor(rockFrame, rockImage.width, rockImage.height);
    std::vector<uint8_t> cropped(static_cast<std::size_t>(crop.width) * crop.height * 4);
    for (uint32_t y = 0; y < crop.height; ++y) {
        for (uint32_t x = 0; x < crop.width; ++x) {
            for (std::size_t channel = 0; channel < 4; ++channel) {
                const std::size_t source = ((static_cast<std::size_t>(crop.y) + y) *
                    rockImage.width + static_cast<std::size_t>(crop.x) + x) * 4 + channel;
                cropped[(static_cast<std::size_t>(y) * crop.width + x) * 4 + channel] =
                    std::to_integer<uint8_t>(rockImage.rgba[source]);
            }
        }
    }
    writeRgbaPng(evidence / "tile_round_rock.png", crop.width, crop.height, cropped);
    const ImageData elsewhere = capture(makeFrame(0.55f, true, 2.82f));
    const auto elsewhereDifference = rippleImageDifference(baseline, elsewhere);
    saveRippleEvidence(evidence / "other-elevation.png", elsewhere);
    std::cout << "Ripple at another elevation: weight=" << elsewhereDifference.weight
              << ", peak=" << elsewhereDifference.peak << '\n';
    verify(elsewhereDifference.weight == 0.0,
        "Water-entry ripple leaked onto water at another elevation");
    const ImageData land = capture(makeFrame(std::nullopt, false));
    verify(rippleImageDifference(land, capture(makeFrame(0.55f, false))).weight == 0.0,
        "Water-entry ripple changed an opaque land-only frame");

    const RenderFrameData quiet = makeFrame(std::nullopt);
    const RenderFrameData active = makeFrame(0.16f);
    const ImageData previewBaseline = capture(quiet, quiet);
    const ImageData mainRipple = capture(active, quiet);
    const ImageData previewRipple = capture(quiet, active);
    const uint32_t xBegin = previewBaseline.width * 2 / 5;
    const uint32_t xEnd = previewBaseline.width * 3 / 5;
    const uint32_t yBegin = previewBaseline.height * 2 / 5;
    const uint32_t yEnd = previewBaseline.height * 3 / 5;
    verify(difference(previewBaseline, mainRipple, xBegin, yBegin, xEnd, yEnd) == 0.0,
        "Main-view water-entry ripple leaked into the preview's water uniforms");
    verify(difference(previewBaseline, previewRipple, xBegin, yBegin, xEnd, yEnd) > 0.1,
        "Preview water did not render its own water-entry ripple");
    saveRippleEvidence(evidence / "preview.png", previewRipple);

    // Use a partially entering block so its leading-edge ripple remains visible
    // in a one-tile pool. The fixture samples .044 s after first water contact;
    // waiting for the completed step would hide the effect beneath the block.
    constexpr float moveDurationSeconds = 0.25f;
    constexpr float pathDistance = 1.18f;
    constexpr float sampleTimeSeconds = 0.15f;
    constexpr float blockPositionX = sampleTimeSeconds / moveDurationSeconds * pathDistance;
    constexpr float contactSeconds = moveDurationSeconds * 0.5f / pathDistance;
    RenderFrameData smallPool = makeFrame(std::nullopt);
    smallPool.boardWidth = 3;
    smallPool.boardHeight = 3;
    smallPool.tiles.front().size = { 3.0f, 3.0f };
    smallPool.tiles.front().height = 0.35f;
    smallPool.waterSurfaces.front().position = { 1.0f, 1.0f };
    smallPool.waterSurfaces.front().size = { 1.0f, 1.0f };
    smallPool.waterSurfaces.front().elevation = 0.82f;
    smallPool.waterGridBounds = { .width = 3, .height = 3 };
    smallPool.tiles.push_back({
        .position = { 0.0f, 1.0f },
        .color = { 0.30f, 0.32f, 0.35f, 1.0f },
        .height = 1.0f,
        .showGrid = false,
    });
    smallPool.tiles.push_back({
        .position = { blockPositionX, 1.0f },
        .color = { 0.62f, 0.30f, 0.08f, 1.0f },
        .baseElevation = 1.0f,
        .height = 1.0f,
        .showGrid = false,
    });
    const ImageData enteringBlockBaseline = capture(smallPool);
    smallPool.waterRipples[0] = {
        .position = { 1.5f, 1.5f, 0.82f },
        .ageSeconds = sampleTimeSeconds - contactSeconds,
    };
    smallPool.waterRippleCount = 1;
    const ImageData enteringBlockRipple = capture(smallPool);
    saveRippleEvidence(evidence / "entering-block-baseline.png", enteringBlockBaseline);
    saveRippleEvidence(evidence / "entering-block-ripple.png", enteringBlockRipple);
    const auto enteringBlockDifference = rippleImageDifference(
        enteringBlockBaseline, enteringBlockRipple);
    std::cout << "One-tile pool entering block: ripple weight="
              << enteringBlockDifference.weight << ", peak="
              << enteringBlockDifference.peak << '\n';
    verify(enteringBlockDifference.weight > 200.0 && enteringBlockDifference.peak > 5.0,
        "Water-entry ripple was hidden by the block before it finished entering a one-tile pool");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a water-entry ripple rendering error");
}

void verifyRockScratches(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const auto splat = groundSplatTexturesForPuzzle(
        [&](std::string_view name) { return manifest.findTextureIdByName(name); }, std::nullopt);
    verify(splat.valid(), "Rock scratch fixture is missing its ground textures");
    constexpr float pushDuration = 0.6f;
    const auto makeFrame = [&](std::optional<float> age, float duration = 0.6f) {
        RenderFrameData frame;
        frame.viewMode = RenderViewMode::Isometric3D;
        frame.boardWidth = 8;
        frame.boardHeight = 8;
        frame.boardDepth = 2;
        frame.skyCloudsEnabled = false;
        frame.lighting.sun.intensity = 0.0f;
        frame.lighting.ambient = { .color = { 1, 1, 1 }, .intensity = 1 };
        // Crop slightly inside the floor: the scratch reaches the uncovered
        // main-view perimeter as well as the preview's opaque center.
        frame.cameraOverride = RenderFrameData::CameraOverride {
            .position = { 4.0f, 4.0f, 4.0f }, .forward = { 0.0f, 0.0f, -1.0f },
        };
        frame.groundSplat = splat;
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                frame.tiles.push_back({
                    .cell = { x, y, 0 },
                    .position = { static_cast<float>(x), static_cast<float>(y) },
                    .color = { 1, 1, 1, 1 }, .height = 1.0f, .showGrid = false,
                    .effect = RenderSurfaceEffect::GroundSplat, .groundTop = true,
                });
            }
        }
        if (age) {
            frame.rockScratches[0] = {
                .start = { 1.0f, 4.0f, 1.0f }, .end = { 7.0f, 4.0f, 1.0f },
                .ageSeconds = *age, .durationSeconds = duration,
            };
            frame.rockScratchCount = 1;
        }
        return frame;
    };
    const RenderFrameData quiet = makeFrame(std::nullopt);
    renderer.waitForAssets(renderAssetRequirementsForFrame(quiet));
    const auto capture = [&](const RenderFrameData& main,
                             const std::optional<RenderFrameData>& preview = std::nullopt) {
        for (int frame = 0; frame < 3; ++frame) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            if (preview) PuzzlePreviewOverlay::draw(ui, { 640, 360 });
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(main, preview), ui.drawData(), bool(preview));
            verify(!renderer.hasFatalFailure(), "Rock scratch fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    const RenderFrameData active = makeFrame(pushDuration + 0.1f);
    RenderFrameData retraced = active;
    retraced.rockScratches[1] = active.rockScratches[0];
    std::swap(retraced.rockScratches[1].start, retraced.rockScratches[1].end);
    retraced.rockScratches[1].pattern = 1;
    retraced.rockScratchCount = 2;
    const ImageData baseline = capture(quiet);
    const ImageData full = capture(active);
    const ImageData stacked = capture(retraced);
    // Identical patterns isolate the extra wear from repeated contact.
    RenderFrameData heavyWear = active;
    std::fill_n(heavyWear.rockScratches.begin(), 4, active.rockScratches[0]);
    heavyWear.rockScratchCount = 2;
    const ImageData twoPasses = capture(heavyWear);
    heavyWear.rockScratchCount = 3;
    const ImageData threePasses = capture(heavyWear);
    heavyWear.rockScratchCount = 4;
    const ImageData fourPasses = capture(heavyWear);
    for (std::size_t index = 0; index < heavyWear.rockScratchCount; ++index) {
        heavyWear.rockScratches[index].end.x = 4.0f;
    }
    const ImageData featheredEnd = capture(heavyWear);
    const ImageData partial = capture(makeFrame(pushDuration * 0.5f));
    const ImageData fading = capture(makeFrame(config::rockScratchLifetimeSeconds * 0.75f));
    const ImageData expired = capture(makeFrame(config::rockScratchLifetimeSeconds + pushDuration + 0.1f));
    const auto fullChange = rippleImageDifference(baseline, full);
    const auto partialChange = rippleImageDifference(baseline, partial);
    const auto fadingChange = rippleImageDifference(baseline, fading);
    const std::filesystem::path evidence = std::filesystem::current_path() /
        "out" / "rock-scratch-evidence";
    std::filesystem::create_directories(evidence);
    saveRippleEvidence(evidence / "baseline.png", baseline);
    saveRippleEvidence(evidence / "full.png", full);
    saveRippleEvidence(evidence / "stacked.png", stacked);
    saveRippleEvidence(evidence / "three-passes.png", threePasses);
    saveRippleEvidence(evidence / "four-passes.png", fourPasses);
    saveRippleEvidence(evidence / "feathered-end.png", featheredEnd);
    saveRippleEvidence(evidence / "partial.png", partial);
    saveRippleEvidence(evidence / "fading.png", fading);
    std::cout << "Rock scratch: full weight=" << fullChange.weight << ", peak=" << fullChange.peak
              << ", partial weight=" << partialChange.weight << ", fading weight=" << fadingChange.weight << '\n';
    verify(fullChange.weight > 200.0 && fullChange.peak > 3.0,
        "Rock scratch did not visibly alter the ground material");
    const auto stackedChange = rippleImageDifference(baseline, stacked);
    verify(stackedChange.weight > fullChange.weight * 1.25 &&
            stackedChange.peak > fullChange.peak * 1.15,
        "Retracing a rock scratch did not deepen the existing groove");
    const auto newScratchPixels = [&](const ImageData& before, const ImageData& after,
                                     int maxBeforeChange) {
        std::size_t count = 0;
        for (std::size_t pixel = 0; pixel < baseline.rgba.size(); pixel += 4) {
            int beforeChange = 0;
            int afterChange = 0;
            for (std::size_t channel = pixel; channel < pixel + 3; ++channel) {
                const int ground = std::to_integer<int>(baseline.rgba[channel]);
                beforeChange += std::abs(ground - std::to_integer<int>(before.rgba[channel]));
                afterChange += std::abs(ground - std::to_integer<int>(after.rgba[channel]));
            }
            if (beforeChange <= maxBeforeChange && afterChange >= beforeChange + 9) ++count;
        }
        return count;
    };
    verify(newScratchPixels(full, stacked, 0) > 100,
        "Retracing a rock scratch did not mark enough previously clear ground");
    const auto heavyWearPixels = newScratchPixels(full, fourPasses, 9);
    std::cout << "Heavy rock wear: " << heavyWearPixels << " newly visible pixels\n";
    verify(heavyWearPixels > 100,
        "Repeated passes did not fill enough ground between the original grooves");
    const double thirdPassChange = rippleImageDifference(twoPasses, threePasses).weight;
    const double fourthPassChange = rippleImageDifference(threePasses, fourPasses).weight;
    verify(fourthPassChange > thirdPassChange * 0.5 &&
            fourthPassChange < thirdPassChange * 1.25,
        "Scratch buildup changed too abruptly between the third and fourth passes");
    // World X increases leftward, so the feather reaches just left of center.
    const uint32_t center = baseline.width / 2;
    const auto endContrast = [&](uint32_t xBegin, uint32_t xEnd) {
        return difference(baseline, featheredEnd, xBegin, baseline.height * 9 / 20,
            xEnd, baseline.height * 11 / 20);
    };
    const double nearEnd = endContrast(center - 8, center - 2);
    const double inside = endContrast(center + 40, center + 46);
    verify(nearEnd > 0.15 && nearEnd < inside * 0.5 &&
            endContrast(center - 55, center - 49) == 0.0,
        "Heavy scratch wear did not taper from the track into clear ground");
    verify(partialChange.weight > fullChange.weight * 0.2 &&
            partialChange.weight < fullChange.weight * 0.8,
        "Rock scratch was not progressively revealed along the push");
    verify(fadingChange.weight > 0.0 && fadingChange.weight < fullChange.weight * 0.5,
        "Rock scratch did not gradually fade before expiring");
    verify(rippleImageDifference(baseline, expired).weight == 0.0,
        "Expired rock scratch still changed the ground");

    // Stretch deposition time so the oldest end is gone while the newest
    // end remains visible. In this vertical camera, +world-X points left.
    const ImageData orderedFade = capture(makeFrame(
        config::rockScratchLifetimeSeconds * 1.08f,
        config::rockScratchLifetimeSeconds * 0.65f));
    verify(difference(baseline, orderedFade, baseline.width * 9 / 10, baseline.height * 2 / 5,
            baseline.width, baseline.height * 3 / 5) == 0.0,
        "Rock scratch's oldest end outlived its deposited lifetime");
    verify(difference(baseline, orderedFade, baseline.width / 10, baseline.height * 2 / 5,
            baseline.width / 5, baseline.height * 3 / 5) > 0.05,
        "Rock scratch's newer end disappeared with its older end");

    RenderFrameData wrongHeight = active;
    wrongHeight.rockScratches[0].start.z += 1.0f;
    wrongHeight.rockScratches[0].end.z += 1.0f;
    verify(rippleImageDifference(baseline, capture(wrongHeight)).weight == 0.0,
        "Rock scratch leaked onto a ground layer at another elevation");
    for (const bool cliff : { false, true }) {
        RenderFrameData excluded = quiet;
        for (auto& tile : excluded.tiles) {
            tile.groundTop = cliff;
            tile.cliffWall = cliff;
        }
        const ImageData excludedBaseline = capture(excluded);
        excluded.rockScratches = active.rockScratches;
        excluded.rockScratchCount = active.rockScratchCount;
        verify(rippleImageDifference(excludedBaseline, capture(excluded)).weight == 0.0,
            cliff ? "Rock scratch changed a cliff top" : "Rock scratch changed a non-ground surface");
    }
    RenderFrameData water = quiet;
    water.tiles.clear();
    water.waterSurfaces.push_back({ .size = { 8, 8 }, .color = { .1f, .4f, .6f, .5f }, .elevation = 1 });
    water.waterGridBounds = { .width = 8, .height = 8 };
    water.waterAnimationTimeSeconds = 0.7f;
    const ImageData waterBaseline = capture(water);
    water.rockScratches = active.rockScratches;
    water.rockScratchCount = active.rockScratchCount;
    verify(rippleImageDifference(waterBaseline, capture(water)).weight == 0.0,
        "Rock scratch changed a water-only frame");

    const ImageData previewBaseline = capture(quiet, quiet);
    const ImageData mainScratch = capture(active, quiet);
    const ImageData previewScratch = capture(quiet, active);
    const uint32_t xBegin = baseline.width * 2 / 5;
    const uint32_t xEnd = baseline.width * 3 / 5;
    const uint32_t yBegin = baseline.height * 2 / 5;
    const uint32_t yEnd = baseline.height * 3 / 5;
    verify(difference(previewBaseline, mainScratch, xBegin, yBegin, xEnd, yEnd) == 0.0,
        "Main-view rock scratch leaked into a quiet preview");
    verify(difference(previewBaseline, previewScratch, xBegin, yBegin, xEnd, yEnd) > 0.05,
        "Preview ground did not render its own rock scratch");
    verify(difference(previewBaseline, mainScratch, 0, yBegin, baseline.width / 16, yEnd) > 0.05,
        "Rock scratch fixture did not cover the visible main-view perimeter");
    verify(difference(previewBaseline, previewScratch, 0, yBegin, baseline.width / 16, yEnd) == 0.0,
        "Preview rock scratch leaked into the quiet main view");
    saveRippleEvidence(evidence / "preview.png", previewScratch);

    // Exercise real push contacts through the gameplay frame builder and the
    // shipped native cap meshes, retaining the rock, water, and scene lighting.
    RockScratchEvidenceFixture gameplayFixture;
    PresentationSettings settings;
    settings.applyTileScales(manifest);
    GroundGeometryCache groundCache;
    FrameArena arena("rock scratch gameplay regression", renderFrameArenaBytes());
    const RenderFrameData gameplay = gameplayFixture.build(manifest, settings, groundCache, arena);
    verify(gameplay.rockScratchCount > 0 && !gameplay.waterSurfaces.empty() &&
            std::ranges::any_of(gameplay.tiles, [](const auto& tile) { return tile.groundModule; }),
        "Rock scratch gameplay fixture did not emit its native ground, water, and push contacts");
    renderer.waitForAssets(renderAssetRequirementsForFrame(gameplay));
    RenderFrameData gameplayQuiet = gameplay;
    gameplayQuiet.rockScratchCount = 0;
    const ImageData gameplayBaseline = capture(gameplayQuiet);
    const ImageData gameplayImage = capture(gameplay);
    saveRippleEvidence(evidence / "gameplay-baseline.png", gameplayBaseline);
    saveRippleEvidence(evidence / "gameplay.png", gameplayImage);
    const auto gameplayChange = rippleImageDifference(gameplayBaseline, gameplayImage);
    std::cout << "Gameplay rock scratch: weight=" << gameplayChange.weight
              << ", peak=" << gameplayChange.peak << '\n';
    verify(gameplayChange.weight > 100.0 && gameplayChange.peak > 2.0,
        "Real gameplay pushes did not visibly scratch the shipped native ground caps");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a rock scratch rendering error");
}

void verifyRimHeavyGroundChunkPublication(SDL_Window* window,
    const std::filesystem::path& root, FontAtlas& font,
    const AssetManifest& manifest, const std::filesystem::path& cache)
{
    const LegacyGroundGpuFixture fixture(root, manifest);
    const auto& legacyManifest = fixture.manifest();
    VulkanRenderer renderer(window, fixture.root(), cache, legacyManifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    renderer.setFrustumCullingEnabled(false);
    constexpr uint32_t rowWidth = 30;
    constexpr uint32_t tileCount = rowWidth * rowWidth;
    constexpr uint64_t uploadLimit = 8ULL * 1024 * 1024;
    const RenderModel ground = legacyManifest.modelIdByName("GroundRock01");
    const auto splat = groundSplatTexturesForPuzzle(
        [&](std::string_view name) { return legacyManifest.findTextureIdByName(name); },
        std::nullopt);
    verify(splat.valid() && !splat.rimWall.isNone() && !splat.rimWallNormal.isNone() &&
            !splat.rimWallOrm.isNone(),
        "Ground chunk fixture is missing its splat or rim-wall textures");

    const auto makeFrame = [&](bool chunks, bool optimize) {
        RenderFrameData frame;
        frame.viewMode = RenderViewMode::Isometric3D;
        frame.boardWidth = rowWidth * 2;
        frame.boardHeight = rowWidth * 2;
        frame.boardDepth = 1;
        // Pitch is measured from vertical. The long top-view lens keeps all
        // 38 facets of every isolated rim facing the camera. Their individual
        // cap draws exceed the ordinary reserve, but their chunks fit 8 MiB.
        frame.cameraPitchDegrees = 0.0f;
        frame.cameraDistanceMultiplier = 4.0f;
        frame.lighting.ambient = { .color = { 1, 1, 1 }, .intensity = 1 };
        frame.groundSplat = splat;
        frame.groundChunksRequested = chunks;
        frame.groundChunkMeshoptimizer = optimize;
        frame.requestedGroundRimWidth = 0.12f;
        frame.requestedGroundRimDepth = 0.10f;
        for (uint32_t index = 0; index < tileCount; ++index) {
            const int x = static_cast<int>((index % rowWidth) * 2);
            const int y = static_cast<int>((index / rowWidth) * 2);
            RenderFrameData::Tile tile {
                .cell = { x, y, 0 },
                .position = { static_cast<float>(x), static_cast<float>(y) },
                .color = { 1, 1, 1, 1 },
                .height = 1.0f,
                .showGrid = false,
                .model = ground,
                .effect = RenderSurfaceEffect::GroundSplat,
                .groundTop = true,
            };
            tile.groundGeometryEligible = true;
            tile.groundSideMask = groundAllSides;
            tile.groundRimSides = groundAllSides;
            tile.groundRimWidth = frame.requestedGroundRimWidth;
            tile.groundRimDepth = frame.requestedGroundRimDepth;
            frame.tiles.push_back(tile);
        }
        return frame;
    };
    renderer.waitForAssets(renderAssetRequirementsForFrame(makeFrame(true, true)));
    UiDrawData ui;
    ui.viewportSize = { 640, 360 };
    const auto draw = [&](bool chunks, bool optimize) {
        renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
        ImGui::Render();
#endif
        renderer.drawFrame(renderer.prepareFrame(makeFrame(chunks, optimize)), ui);
        verify(!renderer.hasFatalFailure(), "Ground chunk fixture failed to render");
        verify(renderer.assetLoadingStats().droppedDrawInstances == 0,
            "Rim-heavy chunk publication dropped draw instances");
        const RenderStats stats = renderer.renderStats();
        verify(stats.unavailableModels == 0 && stats.groundTrianglesBeforeProcessing > 0,
            "Ground chunk fixture did not draw its preloaded rock bodies");
        // Polling the real upload fence on the next frame stays deterministic
        // even when the test machine submits the small render very quickly.
        renderer.waitIdle();
        return stats;
    };
    const auto verifyAdopted = [&](const RenderStats& stats, uint64_t uploads,
                                  uint64_t rebuilds, bool optimize) {
        verify(stats.groundChunkTiles == tileCount && stats.groundChunkDraws > 0,
            "Rim-heavy view did not adopt every uploaded ground tile");
        verify(!stats.groundRimBudgetFallback && stats.resolvedGroundRimTiles == tileCount,
            "Uploaded ground chunks did not restore the requested body/cap rims");
        verify(stats.groundChunkUploads == uploads && stats.groundChunkCacheRebuilds == rebuilds,
            "Stable ground chunks repeatedly rebuilt or uploaded their geometry");
        verify(stats.groundChunkGeometryBytes > 0 && stats.groundChunkGeometryBytes <= uploadLimit &&
                stats.groundChunkOriginalBytes <= uploadLimit,
            "Rim-heavy ground fixture exceeded the chunk upload limit");
        verify(stats.groundChunksRequested && stats.groundChunkMeshoptimizer == optimize,
            "Ground chunk request or optimizer mode was lost during publication");
    };
    const auto awaitAdoption = [&](RenderStats stats, uint64_t uploads,
                                  uint64_t rebuilds, bool optimize) {
        uint32_t frames = 1;
        while (stats.groundChunkTiles != tileCount && frames < 8) {
            stats = draw(true, optimize);
            ++frames;
        }
        verifyAdopted(stats, uploads, rebuilds, optimize);
        return stats;
    };

    const RenderStats first = draw(true, true);
    verify(first.groundRimBudgetFallback && first.resolvedGroundRimTiles == 0 &&
            first.groundChunkDraws == 0,
        "Rim-heavy first frame did not exercise the unready flat fallback");
    verify(first.groundChunkUploads == 1 && first.groundChunkCacheRebuilds == 1,
        "Flat fallback replaced or failed to upload the requested rim generation");
    const RenderStats adopted = awaitAdoption(first, 1, 1, true);
    for (int repeat = 0; repeat < 3; ++repeat) {
        const RenderStats stable = draw(true, true);
        verifyAdopted(stable, 1, 1, true);
        verify(stable.groundChunkCacheHits > adopted.groundChunkCacheHits,
            "Warm rim-heavy frames did not reuse their compiled geometry");
    }

    const RenderStats disabled = draw(false, true);
    verify(disabled.groundChunkDraws == 0 && disabled.groundRimBudgetFallback &&
            disabled.resolvedGroundRimTiles == 0,
        "Disabling chunks did not retain the coherent flat draw-budget fallback");
    verify(disabled.groundChunkUploads == 1 && disabled.groundChunkCacheRebuilds == 1,
        "Disabling chunks rebuilt or replaced the retained geometry");
    verifyAdopted(draw(true, true), 1, 1, true);

    const RenderStats changed = draw(true, false);
    verify(changed.groundRimBudgetFallback && changed.resolvedGroundRimTiles == 0 &&
            changed.groundChunkDraws == 0 && changed.groundChunkUploads == 2 &&
            changed.groundChunkCacheRebuilds == 2,
        "Optimizer replacement did not upload one retained generation through flat fallback");
    (void)awaitAdoption(changed, 2, 2, false);
    verifyAdopted(draw(true, false), 2, 2, false);
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a rim-heavy ground chunk publication error");
    std::cout << "Rim-heavy legacy ground chunks: " << tileCount
              << " tiles adopted without publication starvation\n";
}

void verifyFourLayerSplat(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    GroundSplatTextures textures {
        .base = manifest.textureIdByName("GroundGrass"),
        .detail = manifest.textureIdByName("GroundRock"),
        .splatMap = manifest.textureIdByName(groundSplatMapTextureName),
        .texture2 = manifest.textureIdByName("GroundAutumnGrass"),
        .texture3 = manifest.textureIdByName("GroundAutumnRock"),
    };
    const std::array<RenderTexture, 4> albedos {
        textures.base, textures.detail, textures.texture2, textures.texture3,
    };
    RenderFrameData floor;
    floor.viewMode = RenderViewMode::Isometric3D;
    floor.boardWidth = 8;
    floor.boardHeight = 8;
    floor.boardDepth = 2;
    floor.skyCloudsEnabled = false;
    floor.lighting.sun.intensity = 0;
    floor.lighting.ambient = { .color = { 1, 1, 1 }, .intensity = 1 };
    floor.cameraOverride = RenderFrameData::CameraOverride {
        .position = { 4, 4, 4 }, .forward = { 0, 0, -1 },
    };
    floor.groundSplat = textures;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            floor.tiles.push_back({
                .cell = { x, y, 0 },
                .position = { static_cast<float>(x), static_cast<float>(y) },
                .color = { 1, 1, 1, 1 }, .height = 1, .showGrid = false,
                .effect = RenderSurfaceEffect::GroundSplat, .groundTop = true,
            });
        }
    }
    renderer.waitForAssets(renderAssetRequirementsForFrame(floor));
    // waitForAssets permits submitted texture uploads. Repainting requires
    // published Ready slots, so complete uploads and let subsequent frames
    // retire their fences before replacing the fixture's texture images.
    UiDrawData ui;
    ui.viewportSize = { 640, 360 };
    for (int frame = 0; frame < 3; ++frame) {
        renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
        ImGui::Render();
#endif
        renderer.drawFrame(renderer.prepareFrame(floor), ui);
        renderer.waitIdle();
    }
    const auto solidImage = [](uint32_t size, std::array<uint8_t, 4> value) {
        ImageData image;
        image.width = image.height = size;
        image.rgba.resize(static_cast<std::size_t>(size) * size * 4);
        for (std::size_t pixel = 0; pixel < image.rgba.size(); pixel += 4) {
            for (std::size_t channel = 0; channel < 4; ++channel) {
                image.rgba[pixel + channel] = static_cast<std::byte>(value[channel]);
            }
        }
        return image;
    };
    // These updates affect only this fixture's GPU resources. Distinct solid
    // colors make the channel mapping independent of shipped artwork changes.
    constexpr std::array<std::array<uint8_t, 4>, 4> colors {{
        { 230, 20, 20, 255 }, { 20, 230, 20, 255 },
        { 20, 20, 230, 255 }, { 230, 230, 20, 255 },
    }};
    for (std::size_t layer = 0; layer < albedos.size(); ++layer) {
        if (!renderer.updateTexture(albedos[layer], solidImage(4, colors[layer]))) {
            throw std::runtime_error("Four-layer fixture could not upload material " +
                std::to_string(layer));
        }
    }
    const auto updateMask = [&](std::array<uint8_t, 4> weights) {
        verify(renderer.updateTexture(textures.splatMap, solidImage(8 * 32, weights)),
            "Four-layer fixture could not upload RGBA weights");
    };
    const auto capture = [&](const GroundSplatTextures& assignment) {
        for (int frame = 0; frame < 3; ++frame) {
            floor.groundSplat = assignment;
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(floor), ui);
            verify(!renderer.hasFatalFailure(), "Four-layer fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    const auto centerDifference = [&](const ImageData& left, const ImageData& right) {
        return difference(left, right, left.width * 2 / 5, left.height * 2 / 5,
            left.width * 3 / 5, left.height * 3 / 5);
    };
    const std::filesystem::path evidence = std::filesystem::path(SOKOBAN_TEST_SOURCE_DIR) /
        "out" / "four-layer-splat";
    std::filesystem::create_directories(evidence);
    std::array<ImageData, 4> pure;
    constexpr std::array<const char*, 4> layerNames { "red", "green", "blue", "alpha" };
    for (std::size_t layer = 0; layer < albedos.size(); ++layer) {
        std::array<uint8_t, 4> weights {};
        weights[layer] = 255;
        updateMask(weights);
        pure[layer] = capture(textures);
        saveRippleEvidence(evidence / (std::string(layerNames[layer]) + ".png"), pure[layer]);
        // A pure layer must match opaque material 0 using that same albedo.
        // The alpha case fails if mask alpha controls surface transparency.
        GroundSplatTextures reference = textures;
        reference.base = albedos[layer];
        updateMask({ 255, 0, 0, 0 });
        const double error = centerDifference(pure[layer], capture(reference));
        std::cout << "Splat " << layerNames[layer] << " reference error=" << error << '\n';
        verify(error < 0.1, "Pure RGBA channel did not select its assigned opaque material");
    }
    for (std::size_t layer = 1; layer < pure.size(); ++layer) {
        verify(centerDifference(pure[0], pure[layer]) > 20,
            "RGBA layer selection did not visibly change the material");
    }

    constexpr std::array<uint8_t, 4> mixture { 51, 51, 51, 102 };
    updateMask(mixture);
    const ImageData mixed = capture(textures);
    saveRippleEvidence(evidence / "mixed.png", mixed);
    updateMask({ 102, 102, 102, 204 });
    verify(centerDifference(mixed, capture(textures)) < 0.1,
        "RGBA splat weights were not normalized before blending");
    updateMask({ 0, 0, 0, 0 });
    verify(centerDifference(pure[0], capture(textures)) < 0.1,
        "An empty RGBA weight texel did not fall back to material 0");
    std::array<uint8_t, 4> expected { 0, 0, 0, 255 };
    for (std::size_t channel = 0; channel < 3; ++channel) {
        double linear = 0;
        for (std::size_t layer = 0; layer < colors.size(); ++layer) {
            const double srgb = colors[layer][channel] / 255.0;
            const double decoded = srgb <= 0.04045 ? srgb / 12.92 :
                std::pow((srgb + 0.055) / 1.055, 2.4);
            linear += decoded * mixture[layer] / 255.0;
        }
        const double encoded = linear <= 0.0031308 ? linear * 12.92 :
            1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
        expected[channel] = static_cast<uint8_t>(std::lround(encoded * 255));
    }
    verify(renderer.updateTexture(textures.base, solidImage(4, expected)),
        "Four-layer fixture could not upload its expected blend");
    updateMask({ 255, 0, 0, 0 });
    const ImageData expectedBlend = capture(textures);
    saveRippleEvidence(evidence / "mixed-reference.png", expectedBlend);
    const double mixedError = centerDifference(mixed, expectedBlend);
    std::cout << "Splat mixed reference error=" << mixedError << '\n';
    // One 8-bit step is the resolution of this comparison, not a disagreement.
    // The reference texel is the ideal blend rounded to 8 bits (183.70 and
    // 112.59 become 184 and 113) before it goes through the same tone curve as
    // the shader's unrounded blend, so the two can land on either side of a
    // rounding boundary. Hardware GPUs happen to agree on two channels of
    // three; lavapipe, which CI renders with, lands one step low on all three
    // and reports exactly 1. Blending the encoded values instead of the
    // linear ones is off by dozens of steps, so the bound still catches what
    // this test is for.
    verify(mixedError <= 1.0, "RGBA material mixture disagreed with its linear-color blend");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a four-layer splat rendering error");
}

void verifyGroundSeams(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    const GroundSplatTextures textures {
        .base = manifest.textureIdByName("GroundGrass"),
        .detail = manifest.textureIdByName("GroundRock"),
        .splatMap = manifest.textureIdByName(groundSplatMapTextureName),
    };
    // Straight down on a floor of one painted material, under ambient light
    // alone: whatever differs between two captures is the grid.
    RenderFrameData floor;
    floor.viewMode = RenderViewMode::Isometric3D;
    floor.boardWidth = 8;
    floor.boardHeight = 8;
    floor.boardDepth = 2;
    floor.skyCloudsEnabled = false;
    floor.lighting.sun.intensity = 0;
    floor.lighting.sun.direction = { 0.8f, 0.0f, 0.6f };
    floor.lighting.ambient = { .color = { 1, 1, 1 }, .intensity = 1 };
    floor.cameraOverride = RenderFrameData::CameraOverride {
        .position = { 4, 4, 4 }, .forward = { 0, 0, -1 },
    };
    floor.groundSplat = textures;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            floor.tiles.push_back({
                .cell = { x, y, 0 },
                .position = { static_cast<float>(x), static_cast<float>(y) },
                .color = { 1, 1, 1, 1 }, .height = 1, .showGrid = true,
                .effect = RenderSurfaceEffect::GroundSplat, .groundTop = true,
            });
        }
    }
    renderer.waitForAssets(renderAssetRequirementsForFrame(floor));
    UiDrawData ui;
    ui.viewportSize = { 640, 360 };
    const auto capture = [&](RenderFrameData::GridOverlay grid, bool shown) {
        floor.gridOverlay = grid;
        for (RenderFrameData::Tile& tile : floor.tiles) {
            tile.showGrid = shown;
        }
        for (int frame = 0; frame < 3; ++frame) {
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(floor), ui);
            verify(!renderer.hasFatalFailure(), "Ground seam fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    // Repainting needs published texture slots; see the four-layer fixture.
    for (int frame = 0; frame < 3; ++frame) {
        renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
        ImGui::Render();
#endif
        renderer.drawFrame(renderer.prepareFrame(floor), ui);
        renderer.waitIdle();
    }
    ImageData solid;
    solid.width = solid.height = 4;
    solid.rgba.resize(4 * 4 * 4);
    for (std::size_t pixel = 0; pixel < solid.rgba.size(); pixel += 4) {
        constexpr std::array<uint8_t, 4> stone { 190, 160, 120, 255 };
        for (std::size_t channel = 0; channel < 4; ++channel) {
            solid.rgba[pixel + channel] = static_cast<std::byte>(stone[channel]);
        }
    }
    verify(renderer.updateTexture(textures.base, solid),
        "Ground seam fixture could not upload its material");
    ImageData weights;
    weights.width = weights.height = 8 * 32;
    weights.rgba.resize(std::size_t(weights.width) * weights.height * 4);
    for (std::size_t pixel = 0; pixel < weights.rgba.size(); pixel += 4) {
        weights.rgba[pixel] = std::byte { 255 };
    }
    verify(renderer.updateTexture(textures.splatMap, weights),
        "Ground seam fixture could not upload its paint");

    const RenderFrameData::GridOverlay lines {
        .color = { 0.1f, 0.1f, 0.1f, 1.0f },
        .width = 2.0f,
    };
    // The tint takes only green away, so that a joint shows which channels it
    // multiplied.
    RenderFrameData::GridOverlay joints = lines;
    joints.seams = {
        .enabled = true,
        .width = 0.03f,
        .wobble = 0.1f,
        .softness = 0.1f,
        .tint = { 1.0f, 0.6f, 1.0f },
        .wornEdge = 0.0f,
    };
    RenderFrameData::GridOverlay worn = joints;
    worn.seams.tint = { 1.0f, 1.0f, 1.0f };
    worn.seams.wornEdge = 0.4f;

    const ImageData bare = capture(lines, false);
    const ImageData lined = capture(lines, true);
    const ImageData seamed = capture(joints, true);
    const ImageData hidden = capture(joints, false);
    const ImageData rimmed = capture(worn, true);
    const auto evidence = std::filesystem::current_path() / "out" / "ground-seams-evidence";
    std::filesystem::create_directories(evidence);
    saveRippleEvidence(evidence / "bare.png", bare);
    saveRippleEvidence(evidence / "lines.png", lined);
    saveRippleEvidence(evidence / "seams.png", seamed);
    saveRippleEvidence(evidence / "worn-edges.png", rimmed);

    const int width = static_cast<int>(bare.width);
    const int height = static_cast<int>(bare.height);
    const auto channel = [&](const ImageData& image, int x, int y, std::size_t c) {
        return std::to_integer<int>(
            image.rgba[(std::size_t(y) * bare.width + std::size_t(x)) * 4 + c]);
    };
    const auto change = [&](const ImageData& image, int x, int y) {
        int most = 0;
        for (std::size_t c = 0; c < 3; ++c) {
            most = std::max(most, std::abs(channel(image, x, y, c) - channel(bare, x, y, c)));
        }
        return most;
    };

    // The plain lines say where the borders are. How far each pixel is from
    // one, by city blocks, is then two sweeps over the image.
    const int unreached = width + height;
    std::vector<int> toLine(std::size_t(width) * std::size_t(height), unreached);
    const auto at = [&](int x, int y) -> int& {
        return toLine[std::size_t(y) * std::size_t(width) + std::size_t(x)];
    };
    uint64_t linePixels = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (change(lined, x, y) > 24) {
                at(x, y) = 0;
                ++linePixels;
            }
        }
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (x > 0) at(x, y) = std::min(at(x, y), at(x - 1, y) + 1);
            if (y > 0) at(x, y) = std::min(at(x, y), at(x, y - 1) + 1);
        }
    }
    for (int y = height - 1; y >= 0; --y) {
        for (int x = width - 1; x >= 0; --x) {
            if (x + 1 < width) at(x, y) = std::min(at(x, y), at(x + 1, y) + 1);
            if (y + 1 < height) at(x, y) = std::min(at(x, y), at(x, y + 1) + 1);
        }
    }
    // A tile's width in pixels, from the lines that cross a row which is not
    // itself a line.
    int row = height / 3;
    const auto lineShare = [&](int y) {
        int onLine = 0;
        for (int x = 0; x < width; ++x) {
            onLine += at(x, y) == 0;
        }
        return onLine;
    };
    while (row + 1 < height && lineShare(row) > width / 4) {
        ++row;
    }
    std::vector<int> crossings;
    for (int x = 1; x < width; ++x) {
        if (at(x, row) == 0 && at(x - 1, row) != 0) {
            crossings.push_back(x);
        }
    }
    verify(crossings.size() >= 3, "Ground seam fixture did not frame a grid of lines");
    const double tilePixels = double(crossings.back() - crossings.front()) /
        double(crossings.size() - 1);
    // As far as a crevice can lie from its line: the wander, the widest
    // margin and the largest chip. City blocks overstate a diagonal, and the
    // lines are a pixel or two wide themselves.
    const double reach = tilePixels * (0.1 + 0.03 * 1.5 + 0.03 * 2.0) * 1.42 + 3.0;
    verify(reach < tilePixels * 0.4,
        "Ground seam fixture is too small to tell a stone's middle from its edge");

    uint64_t jointPixels = 0;
    uint64_t strayed = 0;
    uint64_t farFromBorders = 0;
    uint64_t brighter = 0;
    uint64_t wrongChannel = 0;
    uint64_t rimPixels = 0;
    uint64_t hiddenPixels = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            hiddenPixels += change(hidden, x, y) != 0;
            rimPixels += channel(rimmed, x, y, 0) >= channel(bare, x, y, 0) + 4;
            const int red = channel(seamed, x, y, 0) - channel(bare, x, y, 0);
            const int green = channel(seamed, x, y, 1) - channel(bare, x, y, 1);
            const int blue = channel(seamed, x, y, 2) - channel(bare, x, y, 2);
            brighter += red > 1 || green > 1 || blue > 1;
            if (green > -12) {
                continue;
            }
            ++jointPixels;
            wrongChannel += std::abs(red) > 2 || std::abs(blue) > 2;
            strayed += at(x, y) >= 2;
            farFromBorders += double(at(x, y)) > reach;
        }
    }
    std::cout << "tile=" << tilePixels << " px, reach=" << reach
              << " px, line pixels=" << linePixels << ", joint pixels=" << jointPixels
              << " strayed=" << strayed << " far=" << farFromBorders
              << " brighter=" << brighter << " wrong channel=" << wrongChannel
              << ", rim pixels=" << rimPixels << ", hidden=" << hiddenPixels << '\n';
    verify(linePixels > 1000, "The plain grid drew no lines on painted ground");
    verify(jointPixels > linePixels / 8, "The seams drew no joints on painted ground");
    verify(farFromBorders == 0, "A joint crossed the middle of a stone");
    verify(strayed > jointPixels / 4, "The joints run straight along the grid's lines");
    verify(brighter == 0, "A joint without a worn rim made the ground brighter");
    verify(wrongChannel == 0, "A joint changed a channel its tint leaves alone");
    verify(rimPixels > 100, "No edge that looks toward the sun has a pale rim");
    verify(hiddenPixels == 0, "A face that shows no grid showed seams");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a ground seam rendering error");
}

void verifyEnemyGates(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::Msaa4x, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const auto capture = [&](bool enemyGate, float time, float opacity) {
        auto frame = scene({ 0.48f, 0.44f, 0.38f, 1.0f }, false);
        frame.effectAnimationTimeSeconds = time;
        appendGateEffect(frame, Puzzle::Gate { .cell = { 1, 1, 1 },
            .color = enemyGateColor, .enemyGate = enemyGate }, manifest, opacity, time);
        renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
        for (int repeat = 0; repeat < 3; ++repeat) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(frame), ui.drawData());
            verify(!renderer.hasFatalFailure(), "Enemy gate fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    const auto closed = capture(true, 0.0f, 1.0f);
    const auto animated = capture(true, 2.0f, 1.0f);
    const auto regular = capture(false, 0.0f, 1.0f);
    const auto open = capture(true, 0.0f, 0.0f);
    const auto evidence = std::filesystem::current_path() / "out" / "enemy-gate-review";
    std::filesystem::create_directories(evidence);
    saveRippleEvidence(evidence / "closed.png", closed);
    saveRippleEvidence(evidence / "animated.png", animated);
    saveRippleEvidence(evidence / "regular-same-color.png", regular);
    saveRippleEvidence(evidence / "open.png", open);
    // Bake the palette picture through the production thumbnail camera too.
    const auto thumbnail = tileThumbnails::buildBakeFrame(
        TileType::EnemyGate, manifest, PresentationSettings {});
    renderer.waitForAssets(renderAssetRequirementsForFrame(thumbnail));
    for (int repeat = 0; repeat < 3; ++repeat) {
        ui.beginFrame({ 640, 360 }, {}, false, false);
        ui.endFrame();
        renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
        ImGui::Render();
#endif
        renderer.drawFrame(renderer.prepareFrame(thumbnail), ui.drawData());
    }
    const auto crop = tileThumbnails::cropFor(thumbnail, closed.width, closed.height);
    saveRippleEvidence(evidence / "tile_enemy_gate.png", renderer.captureRenderedFrame(VkRect2D {
        .offset = { crop.x, crop.y }, .extent = { crop.width, crop.height },
    }));
    verify(difference(closed, regular, 0, 0, closed.width, closed.height) > 0.5,
        "Enemy gate did not differ visually from a regular gate of the same color");
    verify(difference(closed, animated, 0, 0, closed.width, closed.height) > 0.05,
        "Enemy gate energy did not animate");
    verify(difference(closed, open, 0, 0, closed.width, closed.height) > 0.5,
        "Open enemy gate retained its visible barrier");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported an enemy gate rendering error");
}

// The island mist fixture: two slabs of ground with a slot between them,
// zoomed out so there is open air on every side and the medium below is
// what is seen. The camera still frames the board itself, which is the
// rectangle the mist gathers under.
RenderFrameData islandMistScene(bool mist, bool shadows, bool sky)
{
    RenderFrameData frame;
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.boardWidth = 8;
    frame.boardHeight = 6;
    frame.boardDepth = 2;
    frame.viewportCamera = RenderFrameData::ViewportCameraTransform { .zoom = 0.42f };
    frame.skyCloudsEnabled = sky;
    frame.backgroundColor = { 0.02f, 0.02f, 0.03f };
    frame.lighting.sun = {
        .direction = normalize(Vec3 { -0.42f, -0.67f, 0.62f }),
        .color = { 1.0f, 0.64f, 0.5f },
        .intensity = 1.5f,
    };
    frame.lighting.ambient = { .color = { 0.28f, 0.34f, 0.86f }, .intensity = 0.55f };
    frame.lighting.shadows = { .enabled = shadows, .opacity = 0.85f, .bias = 0.01f };
    // Its own values rather than the shipped tunables, so that retuning the
    // game's mist cannot move this regression. Denser than the game's: the
    // integration dither has to be plainly visible if it ever comes back.
    frame.lighting.islandMist = {
        .enabled = mist,
        .color = { 1.0f, 0.88f, 0.74f },
        .density = 0.045f,
        .scatteringStrength = 1.8f,
        .anisotropy = 0.2f,
        .ambientStrength = 0.6f,
        .topHeight = 0.0f,
        .depth = 9.0f,
        .depthFalloff = 0.4f,
        .reach = 10.0f,
        .noiseScale = 0.14f,
        .noiseStrength = 0.5f,
        .noiseSpeed = 0.05f,
        .colorNoiseScale = 0.08f,
        .colorNoiseStrength = 0.2f,
        .colorNoiseSpeed = 0.03f,
        .sampleCount = 24,
    };
    // The bloom of a sunlit slab would spill onto the air beside it and blur
    // which pixels belong to the island.
    frame.outputTransform.bloomEnabled = false;
    const Vec4 sandstone { 0.72f, 0.58f, 0.44f, 1.0f };
    frame.tiles.push_back({
        .position = { 0.0f, 0.0f },
        .size = { 3.5f, 6.0f },
        .color = sandstone,
        .height = 1.0f,
        .showGrid = false,
    });
    frame.tiles.push_back({
        .position = { 4.5f, 0.0f },
        .size = { 3.5f, 6.0f },
        .color = sandstone,
        .height = 1.0f,
        .showGrid = false,
    });
    return frame;
}

void verifyIslandMist(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    const auto captureFrame = [&](const RenderFrameData& frame) {
        for (int repeat = 0; repeat < 3; ++repeat) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            renderer.drawFrame(renderer.prepareFrame(frame), ui.drawData());
            verify(!renderer.hasFatalFailure(), "Island mist fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    const ImageData clear = captureFrame(islandMistScene(false, true, false));
    const ImageData misty = captureFrame(islandMistScene(true, true, false));
    const ImageData unshadowed = captureFrame(islandMistScene(true, false, false));
    const auto evidence = std::filesystem::current_path() / "out" / "island-mist-evidence";
    std::filesystem::create_directories(evidence);
    saveRippleEvidence(evidence / "clear.png", clear);
    saveRippleEvidence(evidence / "mist.png", misty);
    saveRippleEvidence(evidence / "mist-without-shadows.png", unshadowed);
    // For the eye only: the same island over the real sky.
    saveRippleEvidence(evidence / "sky-clear.png", captureFrame(islandMistScene(false, true, true)));
    saveRippleEvidence(evidence / "sky-mist.png", captureFrame(islandMistScene(true, true, true)));

    const uint32_t width = clear.width;
    const uint32_t height = clear.height;
    verify(misty.width == width && misty.height == height &&
            unshadowed.width == width && unshadowed.height == height,
        "Island mist captures disagree about their size");
    const auto channel = [&](const ImageData& image, uint32_t x, uint32_t y, std::size_t c) {
        return std::to_integer<int>(image.rgba[(std::size_t(y) * width + x) * 4 + c]);
    };
    const auto luminance = [&](const ImageData& image, uint32_t x, uint32_t y) {
        return (channel(image, x, y, 0) * 2 + channel(image, x, y, 1) * 5 +
            channel(image, x, y, 2)) / 8;
    };
    // The backdrop is one flat colour without mist, so the island is every
    // pixel that differs from the corner.
    const auto island = [&](const ImageData& image, uint32_t x, uint32_t y) {
        for (std::size_t c = 0; c < 3; ++c) {
            if (std::abs(channel(image, x, y, c) - channel(image, 0, 0, c)) > 4) {
                return true;
            }
        }
        return false;
    };

    uint64_t islandPixels = 0;
    uint64_t changedIslandPixels = 0;
    uint64_t airPixels = 0;
    int64_t airGain = 0;
    uint64_t shadedAir = 0;
    uint64_t smoothSamples = 0;
    uint64_t kinks = 0;
    int sharpestKink = 0;
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            if (island(clear, x, y)) {
                ++islandPixels;
                for (std::size_t c = 0; c < 3; ++c) {
                    if (channel(misty, x, y, c) != channel(clear, x, y, c)) {
                        ++changedIslandPixels;
                        break;
                    }
                }
                continue;
            }
            ++airPixels;
            airGain += luminance(misty, x, y) - luminance(clear, x, y);
            // The island's shadow, carried on below it: lit when nothing
            // casts one, clearly darker when the slabs do.
            shadedAir += luminance(unshadowed, x, y) - luminance(misty, x, y) >= 6;

            // Smoothness, measured on the shadowed capture so the shafts'
            // edges are included, but away from the island's outline, where
            // the medium really does stop.
            constexpr int margin = 8;
            bool nearIsland = int(x) < margin || int(y) < margin ||
                int(x) >= int(width) - margin || int(y) >= int(height) - margin;
            for (int dy = -margin; dy <= margin && !nearIsland; dy += margin) {
                for (int dx = -margin; dx <= margin && !nearIsland; dx += margin) {
                    nearIsland = island(clear, uint32_t(int(x) + dx), uint32_t(int(y) + dy));
                }
            }
            if (nearIsland) {
                continue;
            }
            // A second difference measures departure from a straight ramp, so
            // it ignores how steep the mist's own gradients are. A smooth
            // 8-bit ramp only reaches one, through rounding. Here about one
            // sample in three hundred reaches two, along the shafts' edges;
            // under the plain bilinear upsample the integration dither put
            // one in eleven there.
            const int here = luminance(misty, x, y);
            const int kink = std::max(
                std::abs(luminance(misty, x - 1, y) - 2 * here + luminance(misty, x + 1, y)),
                std::abs(luminance(misty, x, y - 1) - 2 * here + luminance(misty, x, y + 1)));
            ++smoothSamples;
            sharpestKink = std::max(sharpestKink, kink);
            kinks += kink >= 2;
        }
    }
    const double meanGain = airPixels > 0 ? double(airGain) / double(airPixels) : 0.0;
    std::cout << "island pixels=" << islandPixels << " changed=" << changedIslandPixels
              << ", air pixels=" << airPixels << " mean gain=" << meanGain
              << " shaded=" << shadedAir
              << ", smooth samples=" << smoothSamples << " kinks=" << kinks
              << " sharpest=" << sharpestKink << '\n';
    verify(islandPixels > 4000 && airPixels > 100000,
        "Island mist fixture did not frame an island in open air");
    verify(changedIslandPixels == 0,
        "Island mist changed pixels of the board above it");
    verify(meanGain > 4.0, "Island mist did not light the air around the island");
    verify(shadedAir > airPixels / 50,
        "The island did not cast its shadow through the mist below it");
    verify(smoothSamples > 50000, "Island mist smoothness sample is too small");
    verify(kinks < smoothSamples / 50,
        "Island mist shows its integration dither instead of a smooth medium");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported an island mist rendering error");
}

// The island mist fixture again, under the sky's clouds. The surfaces' share
// is larger than the game's so that a cloud is plain in an 8-bit capture.
// The light is cut by the clouds the sky draws, so the sky is on. A gap
// glows evenly unless a capture asks for the shafts beside the clouds.
RenderFrameData cloudLightScene(bool clouds, float timeSeconds, float mediumGain,
    bool sky = true, float mediumOpenSky = 1.0f)
{
    RenderFrameData frame = islandMistScene(true, true, sky);
    frame.effectAnimationTimeSeconds = timeSeconds;
    frame.lighting.cloudLight = {
        .enabled = clouds,
        .surfaceStrength = 0.5f,
        .mediumStrength = 0.9f,
        .mediumGain = mediumGain,
        .mediumOpenSky = mediumOpenSky,
    };
    return frame;
}

// One sheet that fills the view, lying on height zero, where a surface
// reads the cloud light map at the very place it stands on: the place the
// camera sees the sky through, were the sheet not there. It has no height,
// so that the camera frames the board alike with it and without. No mist,
// so that nothing but the sheet's own light changes.
RenderFrameData cloudLightSheet(bool sheet, bool clouds, float timeSeconds)
{
    RenderFrameData frame = islandMistScene(false, false, true);
    frame.viewportCamera.reset();
    frame.effectAnimationTimeSeconds = timeSeconds;
    frame.lighting.cloudLight = {
        .enabled = clouds,
        .surfaceStrength = 0.5f,
        .mediumStrength = 0.9f,
        .mediumGain = 1.0f,
    };
    frame.tiles.clear();
    if (sheet) {
        frame.tiles.push_back({
            .position = { 0.0f, 0.0f },
            .size = { 8.0f, 6.0f },
            .color = { 0.72f, 0.58f, 0.44f, 1.0f },
            .height = 0.0f,
            .showGrid = false,
        });
    }
    return frame;
}

void verifyCloudLight(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    Vec3 eye {};
    const auto captureFrame = [&](const RenderFrameData& frame) {
        for (int repeat = 0; repeat < 3; ++repeat) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            auto prepared = renderer.prepareFrame(frame);
            eye = prepared.cameraPosition;
            renderer.drawFrame(std::move(prepared), ui.drawData());
            verify(!renderer.hasFatalFailure(), "Cloud light fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    // Without mist or sky, to tell the island from the air around it, and
    // without mist under the sky, to tell what the mist adds.
    const ImageData bare = captureFrame(islandMistScene(false, true, false));
    const ImageData skyOnly = captureFrame(islandMistScene(false, true, true));
    const ImageData clear = captureFrame(cloudLightScene(false, 0.0f, 1.0f));
    const ImageData cloudy = captureFrame(cloudLightScene(true, 0.0f, 1.0f));
    const ImageData later = captureFrame(cloudLightScene(true, 90.0f, 1.0f));
    const ImageData lifted = captureFrame(cloudLightScene(true, 0.0f, 1.5f));
    // The air keeping its full light only beside a cloud.
    const ImageData shafted = captureFrame(cloudLightScene(true, 0.0f, 1.0f, true, 0.4f));
    // A frame that draws no sky has no clouds to cut its light with.
    const ImageData skylessClear = captureFrame(cloudLightScene(false, 0.0f, 1.0f, false));
    const ImageData skylessCloudy = captureFrame(cloudLightScene(true, 0.0f, 1.0f, false));
    const auto evidence = std::filesystem::current_path() / "out" / "cloud-light-evidence";
    std::filesystem::create_directories(evidence);
    saveRippleEvidence(evidence / "clear.png", clear);
    saveRippleEvidence(evidence / "cloudy.png", cloudy);
    saveRippleEvidence(evidence / "cloudy-90s-later.png", later);
    saveRippleEvidence(evidence / "cloudy-with-gain.png", lifted);
    saveRippleEvidence(evidence / "cloudy-with-shafts.png", shafted);

    const uint32_t width = clear.width;
    const uint32_t height = clear.height;
    const auto channel = [&](const ImageData& image, uint32_t x, uint32_t y, std::size_t c) {
        return std::to_integer<int>(image.rgba[(std::size_t(y) * width + x) * 4 + c]);
    };
    const auto luminance = [&](const ImageData& image, uint32_t x, uint32_t y) {
        return (channel(image, x, y, 0) * 2 + channel(image, x, y, 1) * 5 +
            channel(image, x, y, 2)) / 8;
    };
    const auto island = [&](uint32_t x, uint32_t y) {
        for (std::size_t c = 0; c < 3; ++c) {
            if (std::abs(channel(bare, x, y, c) - channel(bare, 0, 0, c)) > 4) {
                return true;
            }
        }
        return false;
    };

    uint64_t islandPixels = 0;
    uint64_t islandBrighter = 0;
    uint64_t islandDimmed = 0;
    uint64_t islandOpen = 0;
    uint64_t islandMoved = 0;
    uint64_t skylessChanged = 0;
    uint64_t mistPixels = 0;
    uint64_t mistBrighter = 0;
    uint64_t mistDimmed = 0;
    uint64_t mistOpen = 0;
    uint64_t mistLifted = 0;
    uint64_t islandShafted = 0;
    uint64_t shaftBrighter = 0;
    uint64_t shaftDimmed = 0;
    uint64_t shaftKept = 0;
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            skylessChanged += std::abs(
                luminance(skylessCloudy, x, y) - luminance(skylessClear, x, y)) > 1;
            const int before = luminance(clear, x, y);
            const int after = luminance(cloudy, x, y);
            if (island(x, y)) {
                ++islandPixels;
                // A cloud only ever takes sun away from a surface.
                islandBrighter += after > before + 1;
                islandDimmed += before - after >= 5;
                islandOpen += std::abs(before - after) <= 1;
                islandMoved += std::abs(luminance(later, x, y) - after) >= 4;
                // A surface takes a gap whole, wherever its clouds are.
                islandShafted += std::abs(luminance(shafted, x, y) - after) > 1;
                continue;
            }
            // Air the mist visibly lights when nothing breaks the sun up.
            if (before - luminance(skyOnly, x, y) < 8) {
                continue;
            }
            ++mistPixels;
            mistBrighter += after > before + 1;
            mistDimmed += before - after >= 4;
            mistOpen += std::abs(before - after) <= 2;
            mistLifted += luminance(lifted, x, y) >= before + 3;
            const int shafts = luminance(shafted, x, y);
            shaftBrighter += shafts > after + 1;
            shaftDimmed += after - shafts >= 4;
            shaftKept += std::abs(after - shafts) <= 1;
        }
    }
    std::cout << "island pixels=" << islandPixels << " brighter=" << islandBrighter
              << " dimmed=" << islandDimmed << " open=" << islandOpen
              << " moved=" << islandMoved
              << ", mist pixels=" << mistPixels << " brighter=" << mistBrighter
              << " dimmed=" << mistDimmed << " open=" << mistOpen
              << " lifted=" << mistLifted
              << ", shafts: island=" << islandShafted << " brighter=" << shaftBrighter
              << " dimmed=" << shaftDimmed << " kept=" << shaftKept
              << ", skyless changed=" << skylessChanged << '\n';
    verify(islandPixels > 4000 && mistPixels > 20000,
        "Cloud light fixture did not frame an island in lit mist");
    verify(islandBrighter == 0, "A cloud made a surface brighter than its open sun");
    verify(islandDimmed > islandPixels / 10,
        "No cloud dimmed the sun on the island");
    verify(islandOpen > islandPixels / 10,
        "No gap left the island its full sun");
    verify(islandMoved > islandPixels / 20, "The clouds did not drift over the island");
    verify(mistBrighter == 0,
        "Cloud light without gain made the mist brighter than its open sun");
    verify(mistDimmed > mistPixels / 7, "No cloud dimmed the sun in the mist");
    verify(mistOpen > mistPixels / 50, "No gap left the mist its full sun");
    verify(mistLifted > mistPixels / 50, "The medium gain did not brighten the gaps");
    verify(islandShafted == 0,
        "The share of open sky the air keeps changed the light on a surface");
    verify(shaftBrighter == 0,
        "Holding the open sky back made the mist brighter somewhere");
    verify(shaftDimmed > mistPixels / 4,
        "The mist far from any cloud kept the whole of its gap's light");
    verify(shaftKept > mistPixels / 20,
        "No mist beside a cloud kept its light as a shaft");
    verify(skylessChanged == 0,
        "A frame without a sky had its sun cut by clouds it does not draw");

    // The light is the clouds: on a surface at height zero, the sun is
    // dimmed exactly where the sky shows a cloud behind that pixel and is
    // whole where the sky is open there, and it stays so as the clouds
    // drift. The sky is drawn without the sheet to see what is behind it.
    //
    // The sky is classed by its brightness. Its open depths are its darkest
    // part by a wide margin, and every bank is brighter; the pixels between
    // the two classes are thin cloud and edges, which the map holds a little
    // softer than the sky draws them, and are left out. A cloud counts as
    // one from well above the depths, where even the far bank's haze is
    // thick enough to take a visible share of the sun.
    const auto verifySheet = [&](float timeSeconds, const char* name) {
        const ImageData sky = captureFrame(cloudLightSheet(false, false, timeSeconds));
        const ImageData open = captureFrame(cloudLightSheet(true, false, timeSeconds));
        const ImageData shaded = captureFrame(cloudLightSheet(true, true, timeSeconds));
        const Vec3 sheetEye = eye;
        saveRippleEvidence(evidence / (std::string("sheet-sky-") + name + ".png"), sky);
        saveRippleEvidence(evidence / (std::string("sheet-") + name + ".png"), shaded);
        std::array<uint32_t, 256> histogram {};
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                ++histogram[static_cast<std::size_t>(luminance(sky, x, y))];
            }
        }
        // The darkest twentieth of the sky is open depths.
        int depths = 0;
        for (uint64_t seen = 0; depths < 255; ++depths) {
            seen += histogram[static_cast<std::size_t>(depths)];
            if (seen >= uint64_t(width) * height / 20) {
                break;
            }
        }
        uint64_t openSky = 0;
        uint64_t openAndLit = 0;
        uint64_t cloudSky = 0;
        uint64_t cloudAndDimmed = 0;
        uint64_t sheetPixels = 0;
        uint64_t sheetLit = 0;
        // Away from the frame's edge, where the sheet's own edge is.
        for (uint32_t y = 40; y + 40 < height; ++y) {
            for (uint32_t x = 60; x + 60 < width; ++x) {
                // The sheet, not the sky past it: a pixel the sheet
                // changed the colour of.
                int changed = 0;
                for (std::size_t c = 0; c < 3; ++c) {
                    changed = std::max(changed,
                        std::abs(channel(open, x, y, c) - channel(sky, x, y, c)));
                }
                if (changed < 12) {
                    continue;
                }
                const int lit = luminance(open, x, y);
                const int now = luminance(shaded, x, y);
                const bool whole = lit - now <= 2;
                ++sheetPixels;
                sheetLit += whole;
                const int behind = luminance(sky, x, y);
                if (behind <= depths + 3) {
                    ++openSky;
                    openAndLit += whole;
                } else if (behind >= depths + 60) {
                    ++cloudSky;
                    cloudAndDimmed += lit - now >= 3;
                }
            }
        }
        // The CPU twin, asked about the sheet's own rectangle from the camera the
        // frame was drawn from.
        RenderFrameData::Lighting lighting = cloudLightSheet(true, true, timeSeconds).lighting;
        const CloudLightLanes lanes = cloudLightLanes(lighting, timeSeconds, {
            .minimum = { -40.0f, -40.0f },
            .maximum = { 48.0f, 46.0f },
        });
        uint64_t twinOpen = 0;
        constexpr uint64_t twinSamples = 80 * 60;
        for (uint64_t index = 0; index < twinSamples; ++index) {
            const Vec2 place {
                (static_cast<float>(index % 80) + 0.5f) * 0.1f,
                (static_cast<float>(index / 80) + 0.5f) * 0.1f,
            };
            // What two steps of an 8-bit capture can still tell from whole.
            twinOpen += cloudLightGap(lanes, sheetEye, place) > 0.96f;
        }
        const double sheetOpenShare =
            sheetPixels > 0 ? double(sheetLit) / double(sheetPixels) : 0.0;
        const double twinOpenShare = double(twinOpen) / double(twinSamples);
        std::cout << "sheet at " << name << ": pixels=" << sheetPixels
                  << " open sky=" << openSky << " lit there=" << openAndLit
                  << ", cloud=" << cloudSky << " dimmed there=" << cloudAndDimmed
                  << ", whole sun share=" << sheetOpenShare
                  << " twin=" << twinOpenShare << '\n';
        verify(sheetPixels > 60000, "Cloud light sheet does not fill the view");
        verify(openSky > 3000 && cloudSky > 3000,
            "Cloud light sheet has no open sky or no cloud behind it");
        verify(openAndLit * 100 >= openSky * 98,
            "The sun was dimmed where the sky behind is open");
        verify(cloudAndDimmed * 100 >= cloudSky * 97,
            "The sun was whole where a cloud stands behind");
        // The twin is asked about the sheet's own rectangle, the capture
        // about its pixels, which the perspective weighs a little toward
        // the camera: the shares agree closely, not exactly.
        verify(std::abs(sheetOpenShare - twinOpenShare) < 0.06,
            "The CPU twin of the cloud light disagrees with the map");
    };
    verifySheet(0.0f, "start");
    verifySheet(240.0f, "240s-later");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported a cloud light rendering error");
}

// The island mist fixture without its mist: a small island with sky all
// round it, so the whole of its shadow is in the picture. The shadow is as
// dark as it goes, on every bank and on the air, so that an 8-bit capture
// shows it under open sky as plainly as on a cloud.
RenderFrameData islandShadowScene(bool shadow)
{
    RenderFrameData frame = islandMistScene(false, true, true);
    frame.lighting.islandShadow = {
        .enabled = shadow,
        .strength = 1.0f,
        .below = 1.0f,
        .drop = 5.0f,
        .softness = 1.5f,
    };
    return frame;
}

void verifyIslandShadow(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache)
{
    VulkanRenderer renderer(window, root, cache, manifest, font,
        AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
    UiContext ui(font);
    Vec3 eye {};
    const auto captureFrame = [&](const RenderFrameData& frame) {
        for (int repeat = 0; repeat < 3; ++repeat) {
            ui.beginFrame({ 640, 360 }, {}, false, false);
            ui.endFrame();
            renderer.beginDebugUiFrame();
#if SOKOBAN_ENABLE_DEBUG_UI
            ImGui::Render();
#endif
            auto prepared = renderer.prepareFrame(frame);
            eye = prepared.cameraPosition;
            renderer.drawFrame(std::move(prepared), ui.drawData());
            verify(!renderer.hasFatalFailure(), "Island shadow fixture failed to render");
        }
        return renderer.captureRenderedFrame();
    };
    // Without a sky, to tell the island from the sky around it.
    const ImageData bare = captureFrame(islandMistScene(false, true, false));
    const ImageData plain = captureFrame(islandShadowScene(false));
    const ImageData shaded = captureFrame(islandShadowScene(true));
    const auto evidence = std::filesystem::current_path() / "out" / "island-shadow-evidence";
    std::filesystem::create_directories(evidence);
    saveRippleEvidence(evidence / "plain.png", plain);
    saveRippleEvidence(evidence / "shaded.png", shaded);

    const uint32_t width = plain.width;
    const uint32_t height = plain.height;
    verify(shaded.width == width && shaded.height == height &&
            bare.width == width && bare.height == height,
        "Island shadow captures disagree about their size");
    const auto channel = [&](const ImageData& image, uint32_t x, uint32_t y, std::size_t c) {
        return std::to_integer<int>(image.rgba[(std::size_t(y) * width + x) * 4 + c]);
    };
    const auto luminance = [&](const ImageData& image, uint32_t x, uint32_t y) {
        return (channel(image, x, y, 0) * 2 + channel(image, x, y, 1) * 5 +
            channel(image, x, y, 2)) / 8;
    };
    // The backdrop without a sky is one flat colour, so the island is every
    // pixel that differs from the corner.
    const auto island = [&](uint32_t x, uint32_t y) {
        for (std::size_t c = 0; c < 3; ++c) {
            if (std::abs(channel(bare, x, y, c) - channel(bare, 0, 0, c)) > 4) {
                return true;
            }
        }
        return false;
    };

    // What the CPU twin says of each pixel: the grid the frame brought, read
    // along the ray the sky shader looks down for that pixel.
    const RenderFrameData scene = islandShadowScene(true);
    const Vec2 extent { static_cast<float>(width), static_cast<float>(height) };
    const IsoRenderLayout layout = isoRenderLayout(scene, extent);
    const std::optional<FramedBoardArea> seen = visiblePlaneArea(
        layout, extent, islandShadowPlaneHeight(scene.lighting));
    verify(seen.has_value(), "Island shadow fixture does not look down on the plane");
    const IslandShadowLanes lanes = islandShadowLanes(
        scene, { .minimum = seen->minimum, .maximum = seen->maximum });
    const Mat4 worldFromClip = inverse(isoClipFromWorld(layout, extent));

    uint64_t islandPixels = 0;
    uint64_t changedIslandPixels = 0;
    uint64_t openPixels = 0;
    uint64_t changedOpenPixels = 0;
    uint64_t shadowPixels = 0;
    uint64_t darkenedShadowPixels = 0;
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            int changed = 0;
            for (std::size_t c = 0; c < 3; ++c) {
                changed = std::max(changed,
                    std::abs(channel(shaded, x, y, c) - channel(plain, x, y, c)));
            }
            if (island(x, y)) {
                ++islandPixels;
                changedIslandPixels += changed > 1;
                continue;
            }
            const Vec4 farPoint = transform(worldFromClip, Vec4 {
                (static_cast<float>(x) + 0.5f) / extent.x * 2.0f - 1.0f,
                1.0f - (static_cast<float>(y) + 0.5f) / extent.y * 2.0f,
                0.999f,
                1.0f,
            });
            const Vec3 ray = normalize(Vec3 {
                farPoint.x / farPoint.w - eye.x,
                farPoint.y / farPoint.w - eye.y,
                farPoint.z / farPoint.w - eye.z,
            });
            const float cover = islandShadowAlongRay(lanes, eye, ray);
            if (cover <= 0.0f) {
                ++openPixels;
                changedOpenPixels += changed > 1;
            } else if (cover > 0.9f && luminance(plain, x, y) >= 24) {
                // Whole shadow takes 45% of the sky's light, banks and air
                // alike. A third is what the capture has to show.
                ++shadowPixels;
                darkenedShadowPixels +=
                    luminance(shaded, x, y) * 3 <= luminance(plain, x, y) * 2;
            }
        }
    }
    std::cout << "island pixels=" << islandPixels << " changed=" << changedIslandPixels
              << ", open sky=" << openPixels << " changed=" << changedOpenPixels
              << ", whole shadow=" << shadowPixels
              << " darkened=" << darkenedShadowPixels << '\n';
    verify(islandPixels > 4000, "Island shadow fixture did not frame an island");
    verify(changedIslandPixels == 0,
        "The island's shadow on the clouds changed pixels of the island");
    verify(openPixels > 50000, "Island shadow fixture has too little open sky");
    verify(changedOpenPixels * 1000 <= openPixels,
        "The sky changed where the CPU twin says the island casts no shadow");
    verify(shadowPixels > 3000,
        "The island's whole shadow is not in the picture");
    verify(darkenedShadowPixels * 100 >= shadowPixels * 98,
        "The sky is not darkened where the CPU twin says the shadow is whole");
    verify(vulkanDebug::validationErrorCount() == 0,
        "Vulkan validation reported an island shadow rendering error");
}

// Every weather over a small board: it has to be seen, move, fade out to
// exactly the clear picture, and leave the view from above alone. With an
// output directory the pictures are kept, and so is the Maker's panel.
void verifyWeather(SDL_Window* window, const std::filesystem::path& root,
    FontAtlas& font, const AssetManifest& manifest, const std::filesystem::path& cache,
    const std::optional<std::filesystem::path>& evidence)
{
    if (evidence) std::filesystem::create_directories(*evidence);
    {
        VulkanRenderer renderer(window, root, cache, manifest, font,
            AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
        UiContext ui(font);
        const auto capture = [&](std::optional<BoardWeather> weather, float time, float strength = 1.0f,
                                 RenderViewMode mode = RenderViewMode::Isometric3D) {
            auto frame = scene({ 0.24f, 0.30f, 0.18f, 1.0f }, false);
            frame.viewMode = mode;
            frame.skyCloudsEnabled = false;
            frame.lighting.weather = { .board = weather, .strength = strength };
            for (int slot = 0; slot < 3; ++slot) {
                frame.effectAnimationTimeSeconds = time;
                ui.beginFrame({ 640, 360 }, {}, false, false);
                ui.endFrame();
                renderer.beginDebugUiFrame();
                renderer.drawFrame(renderer.prepareFrame(frame), ui.drawData(), false);
                verify(!renderer.hasFatalFailure(), "Weather failed to render");
            }
            return renderer.captureRenderedFrame();
        };
        const auto change = [](const ImageData& a, const ImageData& b) {
            return difference(a, b, 0, 0, a.width, a.height);
        };
        const auto clear = capture({}, 5.0f);
        const auto clearAbove = capture({}, 5.0f, 1.0f, RenderViewMode::TopDown2D);
        for (const auto& kind : weatherKinds) {
            auto weather = BoardWeather::standard(kind.kind);
            weather.intensity = 1.0f;
            const auto full = capture(weather, 5.0f);
            const auto later = capture(weather, 7.3f);
            weather.intensity = 0.2f;
            const auto faint = capture(weather, 5.0f);
            std::cout << "Weather " << kind.name << ": full=" << change(clear, full)
                      << ", faint=" << change(clear, faint) << ", moves=" << change(full, later) << '\n';
            if (evidence) saveRippleEvidence(*evidence / (std::string(kind.name) + ".png"), full);
            verify(change(clear, full) > 0.4, "A weather is not visible");
            verify(change(clear, faint) < change(clear, full), "A weather does not grow with its intensity");
            verify(change(full, later) > 0.02, "A weather does not move");
            verify(change(clear, capture(weather, 5.0f, 0.0f)) == 0.0, "A faded weather left a trace");
            verify(change(clearAbove, capture(weather, 5.0f, 1.0f, RenderViewMode::TopDown2D)) == 0.0,
                "A weather was drawn in the view from above");
        }
    }
    if (evidence) {
        verify(SDL_SetWindowSize(window, 1280, 900), SDL_GetError());
        SDL_PumpEvents();
        VulkanRenderer renderer(window, root, cache, manifest, font,
            AntiAliasingMode::None, 100, { .vsync = false }, {}, false, true, true, false);
        const auto extent = renderer.renderExtent();
        const Vec2 viewport { static_cast<float>(extent.width), static_cast<float>(extent.height) };
        MakerSession maker;
        const auto rain = BoardWeather::standard(WeatherKind::Rain);
        verify(maker.setWeather(rain), "The Maker refused a weather");
        const PresentationSettings settings;
        auto frame = RenderFrameBuilder::buildEditor({
            .manifest = manifest, .editor = maker.editor(), .settings = settings,
            .allowBoardExpansion = false,
        });
        frame.skyCloudsEnabled = false;
        frame.effectAnimationTimeSeconds = 5.0f;
        renderer.waitForAssets(renderAssetRequirementsForFrame(frame));
        MakerViewState state { .draftName = "Weather" };
        state.panel = MakerPanel::LevelProperties;
        state.levelPanel.hasBoardLighting = true;
        state.levelPanel.weather = rain;
        UiContext ui(font);
        MakerView view;
        const auto layout = MakerView::layout(viewport);
        for (int draw = 0; draw < 24; ++draw) {
            ui.beginFrame(viewport, { .position = layout.palette.position + layout.palette.size * 0.5f });
            ui.setSceneViewport(layout.board);
            (void)view.draw(ui, layout, state, { .wheelY = draw < 8 ? -1.0f : 0.0f });
            ui.endFrame();
            renderer.beginDebugUiFrame();
            renderer.drawFrame(renderer.prepareFrame(frame), ui.drawData(), true);
            verify(!renderer.hasFatalFailure(), "The Maker's weather failed to render");
        }
        saveRippleEvidence(*evidence / "maker.png", renderer.captureRenderedFrame());
    }
    verify(vulkanDebug::validationErrorCount() == 0, "Vulkan validation reported a weather rendering error");
}

} // namespace

int main(int argc, char** argv)
{
    try {
        verify(SDL_Init(SDL_INIT_VIDEO), SDL_GetError());
        struct Quit { ~Quit() { SDL_Quit(); } } quit;
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
            SDL_CreateWindow("Preview rendering regression", 640, 360,
                SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN), SDL_DestroyWindow);
        verify(bool(window), SDL_GetError());
        const std::filesystem::path root(SOKOBAN_PREVIEW_TEST_ASSETS);
        auto font = FontAtlas::loadDefault(root);
        const auto manifest = AssetManifest::loadFromFile(root / "manifest.json");
        ScopedTestDirectory temp("preview-rendering");
        const bool motion = argc > 1 && std::string_view(argv[1]) == "--ui-motion";
        if (motion || (argc > 1 && std::string_view(argv[1]) == "--menu-overlays")) {
            verifyMenuOverlays(window.get(), root, font, manifest, temp.path() / "cache.bin",
                argc > 2 ? std::optional<std::filesystem::path>(argv[2]) : std::nullopt, motion);
            verify(vulkanDebug::validationErrorCount() == 0, "Menu overlay validation error");
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--maker-thumbnail") {
            verifyMakerThumbnail(window.get(), root, font, manifest, temp.path() / "cache.bin");
            verifyMakerVariationMenus(window.get(), root, font, manifest, temp.path() / "variation-cache.bin");
            std::cout << "Maker thumbnail GPU regression passed\n";
            return 0;
        }
        const std::string_view makerMode = argc > 1 ? argv[1] : "";
        if (makerMode == "--maker-group-motion" || makerMode == "--maker-guide-motion" ||
            makerMode == "--maker-variations") {
            const auto capture = makerMode == "--maker-group-motion" ? MakerCapture::GroupMotion :
                makerMode == "--maker-guide-motion" ? MakerCapture::GuideMotion : MakerCapture::Variations;
            verifyMakerVariationMenus(window.get(), root, font, manifest, temp.path() / "variation-cache.bin",
                argc > 2 ? std::optional<std::filesystem::path>(argv[2]) : std::nullopt, capture);
            std::cout << (capture == MakerCapture::GuideMotion ? "Maker guide motion GPU regression passed\n" :
                capture == MakerCapture::GroupMotion ? "Maker group motion GPU regression passed\n" :
                                                       "Maker variation popup GPU regression passed\n");
            return 0;
        }
        if (makerMode == "--maker-ground-brushes") {
            verify(argc > 2, "--maker-ground-brushes requires an output directory");
            captureGroundBrushes(window.get(), root, font, manifest, temp.path(), argv[2]);
            return 0;
        }
        if (makerMode == "--maker-load") {
            verify(argc > 2, "--maker-load requires an output directory");
            captureLoadDialog(window.get(), root, font, manifest, temp.path(), argv[2]);
            return 0;
        }
        if (makerMode == "--maker-tile-usage") {
            verify(argc > 2, "--maker-tile-usage requires an output directory");
            captureTileUsage(window.get(), root, font, manifest, temp.path(), argv[2]);
            return 0;
        }
        if (argc > 1 && (std::string_view(argv[1]) == "--piston-stroke" ||
                std::string_view(argv[1]) == "--button-piston")) {
            verify(argc > 2, "--piston-stroke requires an output directory");
            capturePistonStroke(window.get(), root, font, manifest, temp.path() / "cache.bin", argv[2],
                std::string_view(argv[1]) == "--button-piston");
            std::cout << "Captured piston stroke and undo through production gameplay\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--piston-thumbnails") {
            verify(argc > 2, "--piston-thumbnails requires an output directory");
            constexpr std::array pistons { TileType::PistonNorth, TileType::PistonEast,
                TileType::PistonSouth, TileType::PistonWest };
            verifyThumbnailStudio(window.get(), root, font, manifest, temp.path() / "cache.bin",
                std::filesystem::path(argv[2]), pistons);
            std::cout << "Baked four piston thumbnails with the production studio path\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--thumbnail-studio") {
            // After the output directory, optional --large and tile names
            // preserve the sizes and contents of the rest of the palette.
            const bool large = argc > 3 && std::string_view(argv[3]) == "--large";
            std::vector<TileType> selected;
            for (int i = large ? 4 : 3; i < argc; ++i) {
                const auto tile = tileTypeFromName(argv[i]);
                verify(tile.has_value(), "Unknown tile name for thumbnail studio");
                selected.push_back(*tile);
            }
            verifyThumbnailStudio(window.get(), root, font, manifest, temp.path() / "cache.bin",
                argc > 2 ? std::optional<std::filesystem::path>(argv[2]) : std::nullopt, selected, large);
            std::cout << "Studio thumbnail GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--maker-wiring") {
            verifyMakerWiringProjection(window.get(), root, font, manifest, temp.path() / "cache.bin",
                argc > 2 ? std::optional<std::filesystem::path>(argv[2]) : std::nullopt);
            std::cout << "Maker wiring projection regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--ui-color-gradient") {
            verifyUiColorGradient(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "UI color gradient GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--resize-preview") {
            const auto image = verifyResizePreview(window.get(), root, font, manifest, temp.path() / "cache.bin");
            if (argc > 2) saveRippleEvidence(argv[2], image);
            std::cout << "Resize preview GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--enemy-gates") {
            verifyEnemyGates(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "Enemy gate GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--island-mist") {
            verifyIslandMist(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "Island mist GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--weather") {
            verifyWeather(window.get(), root, font, manifest, temp.path() / "cache.bin",
                argc > 2 ? std::optional<std::filesystem::path>(argv[2]) : std::nullopt);
            std::cout << "Weather GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--cloud-light") {
            verifyCloudLight(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "Cloud light GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--island-shadow") {
            verifyIslandShadow(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "Island shadow GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--ice-translucency") {
            verifyIceTranslucency(window.get(), root, font, manifest, temp.path() / "cache.bin",
                argc > 2 ? std::optional<std::filesystem::path>(argv[2]) : std::nullopt);
            std::cout << "Ice translucency GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--robot-animation") {
            verifyRobotAnimation(window.get(), root, font, manifest,
                temp.path() / "cache.bin", argc > 2
                    ? std::optional<std::filesystem::path>(argv[2]) : std::nullopt);
            std::cout << "Robot animation GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--interaction-outlines") {
            verifyInteractionOutlines(window.get(), root, font, manifest,
                temp.path() / "cache.bin");
            std::cout << "Interaction outline GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--water-entry-ripples") {
            verifyWaterEntryRipples(window.get(), root, font, manifest,
                temp.path() / "cache.bin");
            verify(vulkanDebug::validationErrorCount() == 0,
                "Vulkan validation reported a water-entry ripple rendering error");
            std::cout << "Water-entry ripple GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--sunken-rocks") {
            verifySunkenRocks(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "Sunken rock GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--sunken-object-shorelines") {
            verifySunkenRocks(window.get(), root, font, manifest, temp.path() / "cache.bin", true);
            std::cout << "Sunken object shoreline GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--water-streams") {
            verifyWaterStreams(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "Water stream GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--rock-scratches") {
            verifyRockScratches(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "Rock scratch GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--four-layer-splat") {
            verifyFourLayerSplat(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "Four-layer splat GPU regression passed\n";
            return 0;
        }
        if (argc > 1 && std::string_view(argv[1]) == "--ground-seams") {
            verifyGroundSeams(window.get(), root, font, manifest, temp.path() / "cache.bin");
            std::cout << "Ground seam GPU regression passed\n";
            return 0;
        }
        const auto image = verifyPreview(window.get(), root, font, manifest,
            temp.path() / "cache.bin", AntiAliasingMode::None, 100);
        (void)verifyPreview(window.get(), root, font, manifest,
            temp.path() / "cache.bin", AntiAliasingMode::Msaa4x, 50);
        verifyRimHeavyGroundChunkPublication(window.get(), root, font, manifest,
            temp.path() / "cache.bin");
        if (argc > 1) {
            std::vector<uint8_t> pixels(image.rgba.size());
            std::transform(image.rgba.begin(), image.rgba.end(), pixels.begin(),
                [](std::byte b) { return std::to_integer<uint8_t>(b); });
            writeRgbaPng(argv[1], image.width, image.height, pixels);
        }
        verify(vulkanDebug::validationErrorCount() == 0,
            "Vulkan validation reported a preview-rendering error");
        std::cout << "Preview rendering GPU regression passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Preview rendering GPU regression failed: " << error.what() << '\n';
        return 1;
    }
}
