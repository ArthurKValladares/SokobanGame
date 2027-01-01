#include "engine/Application.hpp"

#include "engine/DemoMode.hpp"
#include "engine/Log.hpp"
#include "engine/Stopwatch.hpp"
#include "engine/ui/SelectorPrompt.hpp"
#include "engine/ui/UiScale.hpp"
#include "engine/ui/UiTheme.hpp"
#include "engine/text/ShellText.hpp"
#if SOKOBAN_ENABLE_DEBUG_UI
#include "engine/ApplicationTools.hpp"
#include "engine/DebugUi.hpp"
#endif

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The interface around the board: the frame every menu and overlay is drawn
// in, text input, the shell's commands, and the player's settings.

namespace sokoban {

bool Application::titleCampaignRenameOpen() const
{
    return titleScreen_.isOpen() && titleScreen_.page() == TitleScreen::Page::CampaignRename &&
        !maker_.isOpen() && !optionsMenu_.isOpen();
}

bool Application::textInputFocused() const
{
    if (maker_.editing() && !optionsMenu_.isOpen()) return maker_.textFocused();
    if (titleCampaignRenameOpen()) return titleScreen_.textFocused();
    if (demoTextAvailable()) return demo_->screen.textFocused();
    return optionsMenuView_.controlsSearchFocused(optionsMenu_.state());
}

void Application::blurTextInput()
{
    maker_.blurTextFields();
    titleScreen_.blurTextField();
    if (demo_) demo_->screen.blurTextField();
    optionsMenuView_.blurControlsSearch();
    nativeTextInput_.setTarget(nullptr, nullptr);
}

void Application::refreshTextInput()
{
    const bool makerInteractive =
        maker_.editing() && maker_.textFieldsAvailable() && !optionsMenu_.isOpen();
    UiTextEdit* target = nullptr;
    UiRect caret {};
    if (makerInteractive) {
        target = maker_.activeTextEdit();
        caret = maker_.textCaret();
    } else if (titleCampaignRenameOpen()) {
        target = titleScreen_.activeTextEdit();
        caret = titleScreen_.textInputArea();
    } else if (demoTextAvailable()) {
        target = demo_->screen.activeTextEdit();
        caret = demo_->screen.textCaret();
    } else {
        target = optionsMenuView_.activeTextEdit(optionsMenu_.state());
        caret = optionsMenuView_.textCaret();
    }
    SDL_Rect area {};
    if (target) {
        const Vec2 size = window_.size();
        const Vec2 pixels = window_.sizeInPixels();
        if (pixels.x > 0.0f && pixels.y > 0.0f) {
            const Vec2 position = scaleUiPosition(caret.position, pixels, size);
            const Vec2 extent = scaleUiPosition(caret.size, pixels, size);
            area = {
                static_cast<int>(std::floor(position.x)),
                static_cast<int>(std::floor(position.y)),
                std::max(1, static_cast<int>(std::ceil(extent.x))),
                std::max(1, static_cast<int>(std::ceil(extent.y))),
            };
        }
    }
    nativeTextInput_.setTarget(window_.nativeHandle(), target, area);
}

bool Application::handleNativeTextInputEvent(const SDL_Event& event)
{
    const auto& options = optionsMenu_.state();
    const bool makerInteractive = maker_.editing() && !options.open;
    const bool titleRename = titleCampaignRenameOpen();
    const bool demoText = demoTextAvailable();
    if (makerInteractive && (!maker_.textFieldsAvailable() || maker_.toolbarOverflowOpen())) return false;
    if ((options.open || makerInteractive || titleRename || demoText) && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
        event.button.button == SDL_BUTTON_LEFT &&
        event.button.windowID == SDL_GetWindowID(window_.nativeHandle())) {
        const Vec2 position = scaleUiPosition({ event.button.x, event.button.y },
            window_.size(), window_.sizeInPixels());
        const bool extend = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
        bool focusChanged;
        if (makerInteractive) focusChanged = maker_.handleTextPress(position, extend);
        else if (titleRename) focusChanged = titleScreen_.handleTextPress(ui_, position, extend);
        else if (demoText) focusChanged = demo_->screen.handleTextPress(ui_, position, extend);
        else focusChanged = optionsMenuView_.handleControlsSearchPress(ui_, options, position, extend);
        if (focusChanged) {
            refreshTextInput();
        }
    }
    if ((options.open || (makerInteractive && maker_.searchShortcutAvailable())) &&
        event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
        event.key.scancode == SDL_SCANCODE_F &&
        (event.key.mod & SDL_KMOD_CTRL) != 0 &&
        (event.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) == 0) {
        const auto* target = makerInteractive ? maker_.searchTextEdit()
            : optionsMenuView_.activeTextEdit(options);
        if (!target || target->composition().text.empty()) {
            const bool focused = makerInteractive ? maker_.focusSearch()
                : optionsMenuView_.focusControlsSearch(options);
            if (focused) {
                refreshTextInput();
                return true;
            }
        }
    }
    if (makerInteractive && maker_.handlePickerKey(event)) return true;
    const auto result = nativeTextInput_.handleEvent(event);
    if (makerInteractive) {
        if (const auto consumed = maker_.handleTextResult(event, result)) return *consumed;
    }
    if (titleRename && (result == SdlTextInputResult::Submit || result == SdlTextInputResult::Blur)) {
        titleScreen_.handleTextResult(event, result);
        return true;
    }
    if (demoText && result == SdlTextInputResult::Blur) {
        demo_->screen.handleTextResult(event);
        return true;
    }
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
        result == SdlTextInputResult::Submit || result == SdlTextInputResult::Blur) {
        blurTextInput();
    }
    return result != SdlTextInputResult::Ignored;
}

void Application::drawLectern(LecternDialog& dialog, const Puzzle& puzzleBoard, GridPosition3 cell, Vec2 viewport)
{
    const auto* lectern = puzzleBoard.lecternAt(cell);
    if (!lectern) return;
    dialog.draw(ui_, viewport, localization::campaignText(lectern->text), {
        .bindings = &input_.bindings(),
        .prompts = &inputPrompts_,
        .deviceClass = activeBindingDevice(),
        .gamepad = input_.activeGamepadPresentation(),
    }, settingsCoordinator_.userSettings().video.uiScale());
    const UiSoundQueue::Sounds sounds = dialog.takeSounds();
    playUiSounds({ &sounds, 1 });
}

BindingDeviceClass Application::activeBindingDevice() const
{
    return input_.activeDevice() == ActiveInputDevice::Gamepad
        ? BindingDeviceClass::Gamepad : BindingDeviceClass::Keyboard;
}

// The frame on screen, or null before the first one.
const VulkanRenderer::PreparedFrame* Application::shownFrame() const
{
    return preparedRenderFrame_ ? &*preparedRenderFrame_ : nullptr;
}

// One UI frame: the pointer mapping, every panel and overlay that can draw,
// and the ImGui/UI frame that brackets them. Returns whether the developer
// workspace is visible, because the renderer needs the same answer.
bool Application::drawUiFrame(const InputRouter::Frame& input, float dt)
{
    PhaseStopwatch watch;
    const Vec2 windowSize = window_.size();
    const Vec2 pixelSize = window_.sizeInPixels();
    bool developerWorkspaceVisible = false;
#if SOKOBAN_ENABLE_DEBUG_UI
    developerWorkspaceVisible =
        (options_.evidenceOutputDirectory.empty() || options_.evidenceDebugUi) &&
        !shellMenuOpen() && !gameplayRouteMode();
    if (!developerWorkspaceVisible) {
        tools_->detachedCamera.releaseMouse(window_.nativeHandle());
        renderer_.setGameViewportDisplay(std::nullopt);
    }
#endif
    const auto mapPointer = [&](std::optional<Vec2> position) {
        return position ? std::optional { renderer_.mapPointerToGameViewport(
                              scaleUiPosition(*position, windowSize, pixelSize), pixelSize) }
                        : std::nullopt;
    };
    const std::optional<Vec2> wheelPosition = mapPointer(input.pointer.wheelPosition);
    ui_.beginFrame(pixelSize, {
        .position = *mapPointer(input.pointer.position),
        .down = input.pointer.primaryDown,
        .pressedAt = mapPointer(input.pointer.primaryPressedAt),
        .releasedAt = mapPointer(input.pointer.primaryReleasedAt),
    }, dt);
    const auto beginTime = watch.lap();
    renderer_.beginDebugUiFrame();
    const auto debugFrameTime = watch.lap();
#if SOKOBAN_ENABLE_DEBUG_UI
    if (developerWorkspaceVisible) {
        developerWorkspaceVisible = drawDeveloperWorkspace();
    }
#endif
    const auto workspaceTime = watch.lap();

    if (maker_.isOpen()) {
        const auto& video = settingsCoordinator_.userSettings().video;
        maker_.drawWorkspace(pixelSize, input, wheelPosition, video.makerUiScale(), video.uiScale());
    } else {
        drawGameplayOverlays(pixelSize);
        if (demo_) {
            if (!optionsMenu_.isOpen()) drawDemoScreen(input, pixelSize, wheelPosition);
            demo_->keepOpinion();
        } else if (!optionsMenu_.isOpen()) {
            if (const auto action = titleScreen_.draw(ui_, pixelSize, input.title,
                    settingsCoordinator_.userSettings().video.uiScale())) {
                handleShellEvent(ShellTitleAction { *action });
            }
        }
    }
    drawOptionsMenu(input, pixelSize, wheelPosition);
    refreshTextInput();
    if (!ui_.drawData().sceneViewport) {
        drawAssetLoadingOverlay(pixelSize);
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    tools_->animationPreviewDebugUi.update(dt, renderer_);
#endif
    ui_.endFrame();
    playUiSounds(std::array { titleScreen_.takeSounds(), optionsMenu_.takeSounds(), maker_.takeSounds(),
        demo_ ? demo_->screen.takeSounds() : UiSoundQueue::Sounds {} });
    if (!startupReported_) {
        log::info(log::Category::Application)
            << "UI first-frame work (us): begin=" << beginTime
            << " debug-frame=" << debugFrameTime
            << " workspace=" << workspaceTime
            << " overlays=" << watch.lap();
    }
    return developerWorkspaceVisible;
}

#if SOKOBAN_ENABLE_DEBUG_UI
// Draws the docked tools and tells the renderer where the game sits among
// them. False when the game takes the whole window instead.
bool Application::drawDeveloperWorkspace()
{
    const VkExtent2D gameExtent = renderer_.renderExtent();
    const DebugUi::DrawResult workspace = DebugUi::draw({
        .texture = renderer_.gameViewportTexture(),
        .width = gameExtent.width,
        .height = gameExtent.height,
    });
    std::optional<VulkanRenderer::GameViewportDisplay> display;
    if (!workspace.gameplayFullWindow &&
        workspace.viewportWidth > 0.0f && workspace.viewportHeight > 0.0f) {
        display = {
            .position = { workspace.viewportX, workspace.viewportY },
            .size = { workspace.viewportWidth, workspace.viewportHeight },
            .hovered = workspace.viewportHovered,
            .focused = workspace.viewportFocused,
        };
    }
    renderer_.setGameViewportDisplay(display);
    return !workspace.gameplayFullWindow;
}
#endif

void Application::drawGameplayOverlays(Vec2 viewport)
{
    if (const auto cell = played_.session.readingLectern(); cell && !shellMenuOpen()) {
        drawLectern(played_.lecternDialog, played_.puzzle, *cell, viewport);
    } else if (previewActive_) {
        PuzzlePreviewOverlay::draw(ui_, viewport);
    } else if (!shellMenuOpen()) {
        if (enterableSelector()) drawSelectorPrompt();
        else drawHeroPrompts(played_.puzzle, played_.session, { {}, viewport }, viewport);
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    if (gameplayRouteMode()) return;
    tools_->shaderReload.drawOverlay(renderer_);
    tools_->drawDraftExitConfirmation();
    tools_->drawBrushPreview(shownFrame());
    tools_->drawDecorationGizmo(shownFrame(), input_.mousePosition(),
        window_.size(), window_.sizeInPixels(), renderer_.wantsMouseCapture());
    tools_->drawSelectorLabels(shownFrame());
#endif
}

void Application::drawOptionsMenu(
    const InputRouter::Frame& input, Vec2 viewport, std::optional<Vec2> wheelPosition)
{
    const UserSettings& settings = settingsCoordinator_.userSettings();
    const auto handle = [this](const std::optional<OptionsAction>& action) {
        if (action) handleShellEvent(ShellOptionsAction { *action });
    };
    if (const auto query = optionsMenuView_.controlsSearchQuery(optionsMenu_.state());
        query && *query != optionsMenu_.state().controlsFilter) {
        (void)optionsMenu_.dispatch(settings, options::intent::SetControlsFilter { std::string(*query) });
    }
    handle(optionsMenu_.handleInput(settings, input.options));
    const GamepadPresentation gamepad = input_.activeGamepadPresentation();
    const auto intent = optionsMenuView_.draw(
        ui_, viewport, optionsMenu_.state(), settings, &inputPrompts_, &gamepad, {
            .wheelY = input.pointer.wheel.y,
            .wheelPosition = wheelPosition,
            .revealSelection = input.options.up || input.options.down || input.options.left ||
                input.options.right || input.options.confirm,
            .extendTextSelection = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0,
        });
    if (intent) handle(optionsMenu_.dispatch(settings, *intent));
}

// The controls that enter and preview a puzzle, above the player standing at
// its selector.
void Application::drawSelectorPrompt()
{
    if (!preparedRenderFrame_ || played_.presentation.players().empty()) {
        return;
    }
    const std::optional<UiRect> player =
        renderer_.primaryPlayerBoundsToPixels(*preparedRenderFrame_);
    const BindingDeviceClass device = activeBindingDevice();
    const InputBinding* enter =
        SelectorPrompt::bindingView(input_.bindings(), InputAction::MenuConfirm, device);
    const InputBinding* preview =
        SelectorPrompt::bindingView(input_.bindings(), InputAction::PreviewPuzzle, device);
    if (!player || !enter || !preview) {
        return;
    }
    constexpr float gapAbovePlayer = 10.0f;
    constexpr float minimumArrowTipY = 56.0f;
    const Vec2 arrowTip {
        player->position.x + player->size.x * 0.5f,
        std::max(player->position.y - gapAbovePlayer, minimumArrowTipY),
    };
    const float scale = settingsCoordinator_.userSettings().video.uiScale();
    const GamepadPresentation gamepad = input_.activeGamepadPresentation();
    const SvgIcon* enterGlyph = inputPrompts_.glyphForBinding(*enter, gamepad);
    const SvgIcon* previewGlyph = inputPrompts_.glyphForBinding(*preview, gamepad);
    if (enterGlyph && previewGlyph) {
        SelectorPrompt::draw(ui_, arrowTip, *enterGlyph, previewGlyph, scale);
        return;
    }
    const std::string_view enterLabel = SelectorPrompt::bindingLabel(
        input_.bindings(), InputAction::MenuConfirm, device, ui_.frameArena());
    const std::string_view previewLabel = SelectorPrompt::bindingLabel(
        input_.bindings(), InputAction::PreviewPuzzle, device, ui_.frameArena());
    if (!enterLabel.empty() && !previewLabel.empty()) {
        SelectorPrompt::draw(ui_, arrowTip, enterLabel, previewLabel, scale);
    }
}

// Activate above the hero that is played, and the key that swaps heroes above
// the one whose turn is next.
void Application::drawHeroPrompts(
    const Puzzle& puzzle, const GameplaySession& session, UiRect scene, Vec2 viewport)
{
    if (!preparedRenderFrame_ || worldTransition_.active()) return;
    const BindingDeviceClass device = activeBindingDevice();
    const GamepadPresentation gamepad = input_.activeGamepadPresentation();
    const float scale = settingsCoordinator_.userSettings().video.uiScale();
    const auto above = [&](UiRect hero, float down, float gap) {
        const Vec2 head = scene.position +
            scaleUiPosition(hero.position + Vec2 { hero.size.x * 0.5f, hero.size.y * down }, viewport, scene.size);
        return head - Vec2 { 0.0f, gap * scale };
    };
    if (const EntityId next = session.nextHero(); next != invalidEntityId) {
        if (const auto hero = renderer_.heroBoundsToPixels(*preparedRenderFrame_, next)) {
            // The bounds leave room over the head, and this small key stays close.
            SelectorPrompt::drawSwap(ui_, above(*hero, 0.25f, 4.0f), input_.bindings(), device, gamepad, scale);
        }
    }
    if (session.offersActivate(puzzle)) {
        if (const auto hero = renderer_.primaryPlayerBoundsToPixels(*preparedRenderFrame_)) {
            SelectorPrompt::drawActivate(ui_, above(*hero, 0.0f, 10.0f), input_.bindings(), device, gamepad, scale);
        }
    }
}

void Application::drawAssetLoadingOverlay(Vec2 viewport)
{
    const VulkanModelResources::LoadingStats stats =
        renderer_.assetLoadingStats();
    // Only what the frame on screen is missing. Upcoming and prefetched
    // content loads behind it without the player waiting on anything.
    const uint32_t pending = stats.visiblePendingAssets;
    if (pending == 0 && stats.failedAssets == 0) {
        return;
    }

    const float scale = std::min({ settingsCoordinator_.userSettings().video.uiScale(),
        viewport.x / 484.0f, viewport.y / 148.0f });
    if (scale <= 0.0f) return;
    const float width = 460.0f * scale;
    const UiRect panel {
        .position = { (viewport.x - width) * 0.5f, 22.0f * scale },
        .size = { width, (stats.failedAssets > 0 ? 104.0f : 78.0f) * scale },
    };
    ui_.panel(panel);
    ui_.centeredHeading({
        .position = panel.position + Vec2 { 0, 8 } * scale,
        .size = { width, 24.0f * scale },
    }, tr(ShellText::LoadingWorldAssets), uiTheme::ink, 19.0f * scale);

    const uint32_t requested = stats.visibleRequestedAssets;
    const uint32_t ready = requested - std::min(pending, requested);
    const float progress = requested == 0
        ? 0.0f
        : std::clamp(
            static_cast<float>(ready) / static_cast<float>(requested),
            0.0f,
            1.0f);
    const UiRect track {
        .position = panel.position + Vec2 { 18, 39 } * scale,
        .size = Vec2 { 424, 6 } * scale,
    };
    ui_.paperRect(track, uiTheme::paperShade, UiPaper::Inset, scale);
    ui_.paperRect({
        .position = track.position,
        .size = { track.size.x * progress, track.size.y },
    }, uiTheme::accent, UiPaper::Inset, scale);

    TextBuffer<160> detailText;
    const std::string_view detail = detailText.format(ShellText::LoadingProgress,
        { { "ready", ready }, { "requested", requested }, { "pending", pending } });
    ui_.centeredText({
        .position = panel.position + Vec2 { 0, 53 } * scale,
        .size = { width, 20.0f * scale },
    }, detail, uiTheme::mutedInk, 15.0f * scale);
    if (stats.failedAssets > 0) {
        ui_.centeredText({
            .position = panel.position + Vec2 { 0, 76 } * scale,
            .size = { width, 20.0f * scale },
        }, tr(ShellText::LoadingFallbackArtwork), uiTheme::danger, 14.0f * scale);
    }
}

ShellFacts Application::shellFacts() const
{
    return {
        .gameLoaded = campaign_.gameLoaded(),
        .optionsOpen = optionsMenu_.isOpen(),
        .titleOpen = titleScreen_.isOpen() || demoScreenOpen(),
        .titleAtMainPage = demo_ ? demo_->screen.page() == DemoScreen::Page::Levels
                                 : titleScreen_.page() == TitleScreen::Page::Main,
#if SOKOBAN_ENABLE_DEBUG_UI
        .editorActive = editingDocument() || draftWorldLoaded_,
#endif
        .makerOpen = maker_.isOpen(),
    };
}

void Application::handleShellEvent(const ShellEvent& event)
{
    for (const ShellCommand& command : shellFlow_.handle(event, shellFacts())) {
        executeShellCommand(command);
    }
}

void Application::executeShellCommand(const ShellCommand& command)
{
    std::visit(flow::Overloaded {
        [&](const shell::LoadCurrentWorld&) {
            restoreProfileLocation();
            loadCurrentWorld();
        },
        [&](const shell::ResumeCampaign&) {
#if SOKOBAN_ENABLE_DEBUG_UI
            resumeCampaign();
#endif
        },
        [&](const shell::CloseTitle&) {
            titleScreen_.close();
            if (demo_) demo_->screen.close();
        },
        [&](const shell::OpenTitle&) { openTitleScreen(); },
        [&](const shell::TitleBack&) {
            if (demo_) demo_->screen.back();
            else titleScreen_.back();
        },
        [&](const shell::OpenMaker&) { maker_.open(); },
        [&](const shell::CloseMaker&) {
            maker_.close();
            selectCampaign(activeCampaign_.id);
        },
        [&](const shell::SelectCampaign& action) { selectCampaign(action.id); },
        [&](const shell::RenameCampaign& action) {
            try {
                renameCampaign(action.id, action.name);
                titleScreen_.campaignRenamed();
            } catch (const std::exception& error) {
                titleScreen_.setCampaignError(error.what());
            }
        },
        [&](const shell::RemoveCampaign& action) {
            try {
                removeCampaign(action.id);
            } catch (const std::exception& error) {
                titleScreen_.setCampaignError(error.what());
            }
        },
        [&](const shell::StartNewGame&) { startNewGame(); },
        [&](const shell::StartNewGameOnSlot& start) {
            (void)executeNewGameOnSlot(
                start,
                [&](int slot) { return switchSaveSlot(slot); },
                [&] { startNewGame(); });
        },
        [&](const shell::SwitchSlot& switchSlot) {
            (void)switchSaveSlot(switchSlot.slot);
        },
        [&](const shell::DeleteSlot& deleteSlot) {
            deleteSaveSlot(deleteSlot.slot);
        },
        [&](const shell::OpenOptions& open) {
            maker_.releaseCameraMouse();
            optionsMenu_.open(open.pauseContext);
        },
        [&](const shell::CloseOptions&) { optionsMenu_.close(); },
#if SOKOBAN_ENABLE_DEBUG_UI
        [&](const shell::WipeSaves&) { wipeSaves(); },
#endif
        [&](const shell::OptionsBack&) { optionsMenu_.back(); },
        [&](const shell::ApplySettings& apply) {
            applySettingsEffects(
                settingsCoordinator_.applyUserSettings(
                    apply.settings));
        },
        [&](const shell::RequestQuitConfirmation&) {
            maker_.prepareForQuitConfirmation();
            blurTextInput();
            optionsMenu_.requestQuitConfirmation();
        },
        [&](const shell::Quit&) { running_ = false; },
    }, command);
}

bool Application::shellMenuOpen() const
{
    return optionsMenu_.isOpen() || titleScreen_.isOpen() || demoScreenOpen() || maker_.isOpen();
}

void Application::persistSettings(bool immediate)
{
    saveSlots_.saveSettings(playerProfile_, immediate);
}

void Application::installLanguages(std::vector<LanguageCatalog> languages)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    // Developer builds also offer the pseudo-language, which shows up text
    // that bypasses tr() and layouts with no room for longer languages.
    languages.push_back(pseudoLanguageCatalog());
#endif
    localization::installLanguages(std::move(languages));
}

void Application::applyLanguage(std::string_view saved)
{
    // An empty choice follows the system's languages, most preferred first.
    std::vector<std::string> preferred;
    int count = 0;
    if (SDL_Locale** locales = SDL_GetPreferredLocales(&count)) {
        for (int i = 0; i < count; ++i) {
            if (locales[i] == nullptr || locales[i]->language == nullptr) continue;
            std::string tag = locales[i]->language;
            if (locales[i]->country != nullptr) {
                tag += '-';
                tag += locales[i]->country;
            }
            preferred.push_back(std::move(tag));
        }
        SDL_free(static_cast<void*>(locales));
    }
    const std::string language = localization::resolveLanguage(saved, preferred);
    localization::setActiveLanguage(language);
    log::info(log::Category::Application)
        << "Language: " << localization::activeLanguage()
        << (saved.empty() ? " (system default)" : "");
}

void Application::applySettingsEffects(const SettingsEffects& effects)
{
    if (effects.window) {
        if (effects.window->fullscreen) {
            window_.setFullscreen(true);
        } else if (effects.window->maximized) {
            window_.setWindowedMaximized();
        } else {
            window_.setWindowedSize(
                effects.window->width, effects.window->height);
        }
    }
    if (effects.antiAliasingSamples) {
        renderer_.setAntiAliasingMode(
            antiAliasingModeForSamples(*effects.antiAliasingSamples));
    }
    if (effects.renderScalePercent) {
        renderer_.setRenderScalePercent(*effects.renderScalePercent);
    }
    if (effects.shadowQuality) {
        renderer_.setShadowQuality(*effects.shadowQuality);
    }
    if (effects.presentation) {
        renderer_.setPresentationPolicy(*effects.presentation);
    }
    if (effects.frameRateLimit) {
        framePacer_.setFrameRateLimit(*effects.frameRateLimit);
    }
    if (effects.audio) {
        audioSystem_->setMasterVolume(effects.audio->masterVolume);
        audioSystem_->setMusicVolume(effects.audio->musicVolume);
        audioSystem_->setSoundVolume(effects.audio->soundVolume);
    }
    if (effects.input) {
        input_.setBindings(*effects.input);
    }
    if (effects.language) {
        applyLanguage(*effects.language);
    }
    if (effects.saveProgress) {
        persistProfile(effects.immediatePersistence);
    }
    if (effects.saveSettings) {
        persistSettings(effects.immediatePersistence);
    }
}

InputRouter::RoutingContext Application::inputRoutingContext() const
{
    InputRouter::RoutingContext context {
        .optionsOpen = optionsMenu_.isOpen(),
        .titleOpen = titleScreen_.isOpen() || demoScreenOpen(),
        .makerOpen = maker_.isOpen(),
        .makerPlaying = maker_.playing(),
        .lecternOpen = maker_.playing()
            ? maker_.playtest()->activeBoard().session.readingLectern().has_value()
            : played_.session.readingLectern().has_value() && !shellMenuOpen(),
        .keyboardCaptured = renderer_.wantsKeyboardCapture(),
        .mouseCaptured = renderer_.wantsMouseCapture(),
        .nativeTextEditing = textInputFocused(),
        .makerDialogOpen = maker_.dialogOpen(),
        .makerVariationMenuOpen = maker_.variationMenuOpen(),
        .makerBoardFocused = maker_.boardCursorFocused(),
    };
#if SOKOBAN_ENABLE_DEBUG_UI
    context.editorEditing = editingDocument();
    context.tilePlacementReady = context.editorEditing &&
        tools_->puzzleEditor.tool() == PuzzleEditor::Tool::Tiles;
    context.decorationPlacementReady =
        context.editorEditing &&
        tools_->puzzleEditor.placingDecoration();
    context.tileDecorationPlacementReady = context.decorationPlacementReady &&
        tools_->puzzleEditor.tool() == PuzzleEditor::Tool::TileDecorations;
    context.editorViewportShortcutsAllowed =
        renderer_.allowsViewportShortcuts();
    context.draftPlaying = playingEditorDraft();
    context.draftExitConfirmationOpen = tools_->draftExitConfirmationOpen;
#endif
    return context;
}

// Back closes one thing at a time: a developer confirmation, a pending
// decoration, a level of Maker state, and only then the shell.
void Application::handleBackAction()
{
    const InputRouter::BackAction backAction = !maker_.isOpen() && worldTransition_.active()
        ? InputRouter::BackAction::None
        : inputRouter_.backAction(input_, inputRoutingContext());
    switch (backAction) {
#if SOKOBAN_ENABLE_DEBUG_UI
    case InputRouter::BackAction::CloseDraftConfirmation:
        tools_->draftExitConfirmationOpen = false;
        break;
    case InputRouter::BackAction::OpenDraftConfirmation:
        tools_->draftExitConfirmationOpen = true;
        break;
    case InputRouter::BackAction::CancelDecorationPlacement:
        tools_->puzzleEditor.cancelDecorationPlacement();
        break;
#endif
    case InputRouter::BackAction::ShellBack:
        // The Maker unwinds its own state one level at a time; the shell
        // gets the press only when nothing there is left to close.
        if (titleCampaignRenameOpen() || !maker_.handleBack()) handleShellEvent(ShellBackPressed {});
        break;
    default:
        break;
    }
}

} // namespace sokoban
