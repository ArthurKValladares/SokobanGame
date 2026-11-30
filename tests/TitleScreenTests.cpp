// Headless tests for the title screen and the pause menu's title-exit entry.

#include "TestHarness.hpp"

#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/OptionsMenu.hpp"
#include "engine/ui/TitleScreen.hpp"
#include "engine/ui/Ui.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <variant>
#include <vector>

namespace {

template <typename Alternative, typename Action>
[[nodiscard]] bool isAction(const std::optional<Action>& action)
{
    return action.has_value() && std::holds_alternative<Alternative>(*action);
}

template <typename Alternative, typename Action>
[[nodiscard]] const Alternative* actionAs(const std::optional<Action>& action)
{
    return action.has_value() ? std::get_if<Alternative>(&*action) : nullptr;
}

const std::filesystem::path fontPath =
    std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / "ui/Karla-Regular.ttf";

void testTitleNavigationAndResults()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::TitleScreen title;
    title.setSaveSlots({
        { .state = sokoban::SaveSlotState::Ready, .currentLevel = 1 },
        {},
        {},
    }, 0);
    title.open();
    CHECK(title.isOpen());
    CHECK(title.page() == sokoban::TitleScreen::Page::Main);

    sokoban::Vec2 viewport { 1280.0f, 720.0f };
    auto draw = [&](sokoban::TitleScreenInput input = {}) {
        ui.beginFrame(viewport, {}, false, false);
        const std::optional<sokoban::TitleAction> result =
            title.draw(ui, viewport, input);
        ui.endFrame();
        return result;
    };

    draw();
    const auto& commands = ui.drawData().commands;
    CHECK(!commands.empty());
    CHECK(commands.front().kind == sokoban::UiDrawKind::Image);
    CHECK(commands.front().rect.size.x == 1280.0f);
    CHECK(commands.front().rect.size.y == 720.0f);
    CHECK(commands.front().uvRect.position.x == 0.0f);
    CHECK(commands.front().uvRect.position.y == 0.0f);
    CHECK(commands.front().uvRect.size.x == 1.0f);
    CHECK(commands.front().uvRect.size.y == 1.0f);
    float rightmostGlyph = 0.0f;
    for (const auto& command : commands) {
        if (command.kind == sokoban::UiDrawKind::FontGlyph) {
            rightmostGlyph = std::max(
                rightmostGlyph,
                command.rect.position.x + command.rect.size.x);
        }
    }
    CHECK(rightmostGlyph > 0.0f);
    CHECK(rightmostGlyph < 640.0f);

    // Active slot has a save: Continue, Save Slot, Make, Options, Quit.
    CHECK(isAction<sokoban::title::Continue>(draw({ .confirm = true })));
    draw({ .down = true });
    draw({ .down = true });
    CHECK(isAction<sokoban::title::OpenMaker>(draw({ .confirm = true })));
    draw({ .down = true });
    CHECK(isAction<sokoban::title::OpenOptions>(draw({ .confirm = true })));
    draw({ .down = true });
    CHECK(isAction<sokoban::title::Quit>(draw({ .confirm = true })));

    // Wrap-around navigation: up from the first row reaches the last.
    title.open();
    draw({ .up = true });
    CHECK(isAction<sokoban::title::Quit>(draw({ .confirm = true })));

    viewport = { 640.0f, 360.0f };
    title.open();
    CHECK(isAction<sokoban::title::Quit>(draw({ .up = true, .confirm = true })));
    CHECK(isAction<sokoban::title::OpenOptions>(draw({ .up = true, .confirm = true })));
    CHECK(isAction<sokoban::title::OpenMaker>(draw({ .up = true, .confirm = true })));
    viewport = { 1280.0f, 720.0f };

    // Active slot empty but another save exists: New Game starts here.
    title.setSaveSlots({
        {},
        { .state = sokoban::SaveSlotState::Ready, .currentLevel = 0 },
        {},
    }, 0);
    title.open();
    CHECK(isAction<sokoban::title::NewGame>(draw({ .confirm = true })));
    CHECK(title.page() == sokoban::TitleScreen::Page::Main);

    // No saves anywhere: New Game asks for a slot first.
    title.setSaveSlots({ {}, {}, {} }, 0);
    title.open();
    CHECK(!isAction<sokoban::title::NewGame>(draw({ .confirm = true })));
    CHECK(title.page() == sokoban::TitleScreen::Page::SaveSlots);
    draw({ .down = true });
    const auto pick = draw({ .confirm = true });
    const auto* pickSlot = actionAs<sokoban::title::NewGameOnSlot>(pick);
    CHECK(pickSlot != nullptr && pickSlot->slot == 1);

    // With no saves, the rows are New Game, Make, Options, Quit.
    title.open();
    draw({ .down = true });
    CHECK(isAction<sokoban::title::OpenMaker>(draw({ .confirm = true })));
    draw({ .down = true });
    CHECK(isAction<sokoban::title::OpenOptions>(draw({ .confirm = true })));
    draw({ .down = true });
    CHECK(isAction<sokoban::title::Quit>(draw({ .confirm = true })));

    // Backing out of the slot pick cancels the new-game intent.
    title.open();
    draw({ .confirm = true });
    CHECK(title.page() == sokoban::TitleScreen::Page::SaveSlots);
    title.back();
    CHECK(title.page() == sokoban::TitleScreen::Page::Main);
}

void testSaveSlotsPage()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::TitleScreen title;
    title.setSaveSlots({
        {
            .state = sokoban::SaveSlotState::Ready,
            .completed = false,
            .currentLevel = 2,
            .completedLevels = 2,
        },
        {},
        {
            .state = sokoban::SaveSlotState::Ready,
            .completed = true,
            .currentLevel = 0,
            .completedLevels = 4,
        },
    }, 0);
    title.open();

    auto draw = [&](sokoban::TitleScreenInput input = {}) {
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        const std::optional<sokoban::TitleAction> result =
            title.draw(ui, { 1280.0f, 720.0f }, input);
        ui.endFrame();
        return result;
    };

    // Second main row opens the Save Slots page.
    draw({ .down = true });
    draw({ .confirm = true });
    CHECK(title.page() == sokoban::TitleScreen::Page::SaveSlots);

    // Confirming the active slot just returns to Main.
    CHECK(!draw({ .confirm = true }).has_value());
    CHECK(title.page() == sokoban::TitleScreen::Page::Main);

    // Selecting another (non-empty) slot reports its index.
    draw({ .down = true });
    draw({ .confirm = true });
    draw({ .down = true });
    draw({ .down = true });
    const auto third = draw({ .confirm = true });
    const auto* thirdSwitch = actionAs<sokoban::title::SwitchSlot>(third);
    CHECK(thirdSwitch != nullptr && thirdSwitch->slot == 2);

    // Deleting: Right focuses the inline Delete button, then a confirmation
    // page guards the actual request.
    draw({ .up = true });
    draw({ .up = true });
    draw({ .right = true });
    draw({ .confirm = true });
    CHECK(title.page() == sokoban::TitleScreen::Page::SlotDeleteConfirmation);
    draw({ .confirm = true }); // Cancel row
    CHECK(title.page() == sokoban::TitleScreen::Page::SaveSlots);
    draw({ .right = true });
    draw({ .confirm = true });
    CHECK(title.page() == sokoban::TitleScreen::Page::SlotDeleteConfirmation);
    title.back();
    CHECK(title.page() == sokoban::TitleScreen::Page::SaveSlots);
    draw({ .right = true });
    draw({ .confirm = true });
    draw({ .down = true });
    const auto deleted = draw({ .confirm = true });
    const auto* deletedSlot = actionAs<sokoban::title::DeleteSlot>(deleted);
    CHECK(deletedSlot != nullptr && deletedSlot->slot == 0);
    CHECK(title.page() == sokoban::TitleScreen::Page::SaveSlots);

    title.setSaveSlotError("Could not delete save slot 1: access denied");
    CHECK(title.saveSlotError().find("access denied") != std::string::npos);

    // Empty slots have no delete column: Right stays on the slot button.
    draw({ .down = true });
    draw({ .right = true });
    const auto empty = draw({ .confirm = true });
    const auto* emptySwitch = actionAs<sokoban::title::SwitchSlot>(empty);
    CHECK(emptySwitch != nullptr && emptySwitch->slot == 1);

    // Back row (after the slots) returns to Main.
    title.setSaveSlots({ {}, {}, {} }, 0);
    draw({ .up = true });
    draw({ .confirm = true });
    CHECK(title.page() == sokoban::TitleScreen::Page::Main);
    CHECK(title.saveSlotError().empty());
}

void testDamagedSaveSlotBehavior()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::TitleScreen title;
    title.setSaveSlots({
        {},
        { .state = sokoban::SaveSlotState::Corrupt },
        { .state = sokoban::SaveSlotState::Recoverable, .currentLevel = 2 },
    }, 0);
    title.open();

    auto draw = [&](sokoban::TitleScreenInput input = {}) {
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        const std::optional<sokoban::TitleAction> result =
            title.draw(ui, { 1280.0f, 720.0f }, input);
        ui.endFrame();
        return result;
    };

    // Damaged data counts as stored data: New Game uses the healthy active
    // slot directly and the Save Slots row remains available for cleanup.
    CHECK(isAction<sokoban::title::NewGame>(draw({ .confirm = true })));
    draw({ .down = true });
    draw({ .confirm = true });
    CHECK(title.page() == sokoban::TitleScreen::Page::SaveSlots);

    // Corrupt slots cannot be selected, but can still be deleted.
    draw({ .down = true });
    CHECK(!draw({ .confirm = true }).has_value());
    CHECK(title.page() == sokoban::TitleScreen::Page::SaveSlots);
    draw({ .right = true });
    draw({ .confirm = true });
    CHECK(title.page() == sokoban::TitleScreen::Page::SlotDeleteConfirmation);
    title.back();

    // A valid backup is safe to select; the manager performs recovery only
    // after this explicit switch action.
    draw({ .down = true });
    draw({ .down = true });
    const auto recoverable = draw({ .confirm = true });
    const auto* switchSlot =
        actionAs<sokoban::title::SwitchSlot>(recoverable);
    CHECK(switchSlot != nullptr && switchSlot->slot == 2);
}

void testMainTitlePointerActivation()
{
    TEST("mainTitlePointerActivation");
    using namespace sokoban;
    const auto font = FontAtlas::load(fontPath);
    UiContext ui(font);
    TitleScreen title;
    title.open();
    constexpr Vec2 viewport { 1280.0f, 720.0f };
    constexpr Vec2 makeButton { 250.0f, 282.0f };
    constexpr Vec2 optionsButton { 250.0f, 354.0f };
    constexpr Vec2 outside { 900.0f, 300.0f };
    const auto frame = [&](UiPointerInput pointer, TitleScreenInput input = {}) {
        ui.beginFrame(viewport, pointer);
        const auto result = title.draw(ui, viewport, input);
        ui.endFrame();
        return result;
    };
    CHECK(!frame({ .position = makeButton, .down = true, .pressedAt = makeButton }));
    CHECK(title.takeSounds().empty());
    CHECK(title.selectedRow() == 1);
    CHECK(!frame({ .position = outside, .releasedAt = outside }));
    CHECK(title.takeSounds().empty());
    CHECK(isAction<title::OpenMaker>(frame({}, { .confirm = true })));
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Confirm });
    CHECK(isAction<title::OpenMaker>(frame({
        .position = makeButton, .pressedAt = makeButton, .releasedAt = makeButton,
    })));
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Confirm });
    CHECK(isAction<title::OpenOptions>(frame({
        .position = outside, .pressedAt = optionsButton, .releasedAt = optionsButton,
    })));
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Confirm });
}

void testTitleSoundsFollowAcceptedSemanticActions()
{
    TEST("titleSoundsFollowAcceptedSemanticActions");
    using namespace sokoban;
    const auto font = FontAtlas::load(fontPath);
    UiContext ui(font);
    TitleScreen title;
    title.setSaveSlots({ { .state = SaveSlotState::Ready },
        { .state = SaveSlotState::Corrupt }, {} }, 0);
    title.open();
    const auto draw = [&](TitleScreenInput input = {}) {
        ui.beginFrame({ 1280, 720 }, {}, false, false);
        const auto action = title.draw(ui, { 1280, 720 }, input);
        ui.endFrame();
        return action;
    };
    CHECK(!draw());
    CHECK(title.takeSounds().empty());
    CHECK(!draw({ .down = true }));
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Navigate });
    CHECK(!draw({ .confirm = true }));
    CHECK(title.page() == TitleScreen::Page::SaveSlots);
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Confirm });
    CHECK(!draw({ .down = true }));
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Navigate });
    CHECK(!draw({ .confirm = true })); // Corrupt slot cannot load.
    CHECK(title.takeSounds().empty());
    CHECK(!draw({ .right = true }));
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Navigate });
    CHECK(!draw({ .confirm = true }));
    CHECK(title.page() == TitleScreen::Page::SlotDeleteConfirmation);
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Confirm });
    title.back();
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Back });
    title.setSaveSlotError("Could not delete this slot");
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Error });
    title.setSaveSlotError("Could not delete this slot");
    CHECK(!draw());
    CHECK(title.takeSounds().empty());
    title.back();
    CHECK(title.takeSounds() == std::vector<UiSound> { UiSound::Back });
    title.back();
    CHECK(title.takeSounds().empty());
}

void testOptionsTitleExitRow()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::OptionsMenu menu;
    sokoban::UserSettings settings;

    auto draw = [&](sokoban::OptionsMenuInput input = {}) {
        ui.beginFrame({ 1280.0f, 720.0f }, {}, false, false);
        const std::optional<sokoban::OptionsAction> result =
            menu.handleInput(settings, input);
        if (result) {
            if (const auto* changed =
                    std::get_if<sokoban::options::SettingsChanged>(
                        &*result)) {
                settings = changed->settings;
            }
        }
        ui.endFrame();
        return result;
    };

    // Pause context: Graphics, Audio, Controls, Exit To Title, Quit.
    menu.open(true);
    draw({ .down = true });
    draw({ .down = true });
    draw({ .down = true });
    CHECK(isAction<sokoban::options::ExitToTitle>(draw({ .confirm = true })));

    // Title context: the row is absent and the fourth row is Quit.
    menu.open(false);
    draw({ .down = true });
    draw({ .down = true });
    draw({ .down = true });
    CHECK(!isAction<sokoban::options::ExitToTitle>(draw({ .confirm = true })));
    CHECK(menu.page() == sokoban::OptionsMenu::Page::QuitConfirmation);

}

} // namespace

int main()
{
    testTitleNavigationAndResults();
    testMainTitlePointerActivation();
    testTitleSoundsFollowAcceptedSemanticActions();
    testSaveSlotsPage();
    testDamagedSaveSlotBehavior();
    testOptionsTitleExitRow();

    if (failures == 0) {
        std::cout << "TitleScreenTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "TitleScreenTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
