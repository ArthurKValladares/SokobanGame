// Headless tests for the title screen and the pause menu's title-exit entry.

#include "TestHarness.hpp"

#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/OptionsMenu.hpp"
#include "engine/ui/TitleScreen.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <cmath>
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
    std::filesystem::path(SOKOBAN_TEST_ASSET_DIR) / sokoban::config::uiFontPath;

void testTitleNavigationAndResults()
{
    const sokoban::FontAtlas font = sokoban::FontAtlas::load(fontPath);
    sokoban::UiContext ui(font);
    sokoban::TitleScreen title;
    title.setSaveSlots({
        { .state = sokoban::SaveSlotState::Ready },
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
    CHECK(commands.front().kind == sokoban::UiDrawKind::Solid);
    CHECK(commands.front().rect.size == viewport && commands.front().color.w < 0.5f);
    const auto paper = std::ranges::find(commands, sokoban::UiDrawKind::PanelPaper,
        &sokoban::UiDrawCommand::kind);
    CHECK(paper != commands.end());
    if (paper != commands.end()) {
        CHECK(paper->rect.size.x < viewport.x && paper->rect.size.y < viewport.y);
        const auto centered = (viewport - paper->rect.size) * 0.5f;
        CHECK(std::abs(paper->rect.position.x - centered.x) < 0.01f);
        CHECK(std::abs(paper->rect.position.y - centered.y) < 0.01f);
    }

    // Active slot has a save: Continue, Save Slot, Make, Options, Campaign Browser, Quit.
    CHECK(std::ranges::count_if(commands, [](const sokoban::UiDrawCommand& command) {
        return command.kind == sokoban::UiDrawKind::LatticeSurface &&
            command.lattice.shape == sokoban::UiSurfaceShape::Plain;
    }) == 6);
    CHECK(isAction<sokoban::title::Continue>(draw({ .confirm = true })));
    draw({ .down = true });
    draw({ .down = true });
    CHECK(isAction<sokoban::title::OpenMaker>(draw({ .confirm = true })));
    draw({ .down = true });
    CHECK(isAction<sokoban::title::OpenOptions>(draw({ .confirm = true })));
    draw({ .down = true });
    draw({ .down = true });
    CHECK(isAction<sokoban::title::Quit>(draw({ .confirm = true })));

    // Wrap-around navigation: up from the first row reaches the last.
    title.open();
    draw({ .up = true });
    CHECK(isAction<sokoban::title::Quit>(draw({ .confirm = true })));

    viewport = { 640.0f, 360.0f };
    title.open();
    CHECK(isAction<sokoban::title::Quit>(draw({ .up = true, .confirm = true })));
    draw({ .up = true });
    CHECK(isAction<sokoban::title::OpenOptions>(draw({ .up = true, .confirm = true })));
    CHECK(isAction<sokoban::title::OpenMaker>(draw({ .up = true, .confirm = true })));
    viewport = { 1280.0f, 720.0f };

    // Active slot empty but another save exists: New Game starts here.
    title.setSaveSlots({
        {},
        { .state = sokoban::SaveSlotState::Ready },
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

    // With no saves, the rows are New Game, Make, Options, Campaign Browser, Quit.
    title.open();
    draw({ .down = true });
    CHECK(isAction<sokoban::title::OpenMaker>(draw({ .confirm = true })));
    draw({ .down = true });
    CHECK(isAction<sokoban::title::OpenOptions>(draw({ .confirm = true })));
    draw({ .down = true });
    draw({ .down = true });
    CHECK(isAction<sokoban::title::Quit>(draw({ .confirm = true })));

    // Backing out of the slot pick cancels the new-game intent.
    title.open();
    draw({ .confirm = true });
    CHECK(title.page() == sokoban::TitleScreen::Page::SaveSlots);
    title.back();
    CHECK(title.page() == sokoban::TitleScreen::Page::Main);
}

void testInstalledCampaignBrowser()
{
    using namespace sokoban;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    TitleScreen title;
    title.setCampaigns({ { "default", "Original" }, { "a", "Garden" }, { "b", "Garden" },
        { "c", "Mountain" }, { "d", "Ice" }, { "e", "Glass" } }, "a");
    constexpr Vec2 viewport { 640, 360 };
    const auto draw = [&](TitleScreenInput input = {}) {
        ui.beginFrame(viewport, {}, false, false);
        const auto result = title.draw(ui, viewport, input);
        ui.endFrame();
        return result;
    };
    title.open();
    draw({ .up = true });
    draw({ .up = true, .confirm = true });
    CHECK(title.page() == TitleScreen::Page::Campaigns);
    const auto active = draw({ .confirm = true });
    CHECK(actionAs<title::SelectCampaign>(active) && actionAs<title::SelectCampaign>(active)->id == "a");
    const auto sameName = draw({ .down = true, .confirm = true });
    CHECK(actionAs<title::SelectCampaign>(sameName) && actionAs<title::SelectCampaign>(sameName)->id == "b");
    title.setCampaignError("Campaign files could not be opened.");
    CHECK(title.page() == TitleScreen::Page::Campaigns);
    draw({ .down = true });
    draw({ .down = true });
    CHECK(!draw({ .down = true, .confirm = true })); // Next page
    const auto last = draw({ .confirm = true });
    CHECK(actionAs<title::SelectCampaign>(last) && actionAs<title::SelectCampaign>(last)->id == "e");
    CHECK(!draw({ .down = true, .confirm = true })); // Previous page
    const auto first = draw({ .confirm = true });
    CHECK(actionAs<title::SelectCampaign>(first) && actionAs<title::SelectCampaign>(first)->id == "default");
    title.back();
    CHECK(title.page() == TitleScreen::Page::Main);
}

void testCampaignRemovalConfirmation()
{
    using namespace sokoban;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    TitleScreen title;
    std::vector<TitleCampaignInfo> campaigns {
        { "default", "Official Campaign", false }, { "a", "Garden" }, { "b", "Garden" },
        { "c", "Mountain" }, { "d", "Ice" }, { "e", "Glass" }
    };
    title.setCampaigns(campaigns, "a");
    constexpr Vec2 viewport { 640, 360 };
    const auto draw = [&](TitleScreenInput input = {}, UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto result = title.draw(ui, viewport, input);
        ui.endFrame();
        return result;
    };
    title.open();
    draw({ .up = true });
    draw({ .up = true, .confirm = true });
    CHECK(title.page() == TitleScreen::Page::Campaigns);

    // Mouse opens the duplicate-named third row without selecting it for play.
    constexpr Vec2 deleteThird { 515, 171 };
    CHECK(!draw({}, { .position = deleteThird, .pressedAt = deleteThird, .releasedAt = deleteThird }));
    CHECK(title.page() == TitleScreen::Page::CampaignRemovalConfirmation);
    CHECK(!draw({ .confirm = true })); // Cancel has initial focus.
    CHECK(title.page() == TitleScreen::Page::Campaigns);
    const auto sameRow = draw({ .confirm = true });
    CHECK(actionAs<title::SelectCampaign>(sameRow) && actionAs<title::SelectCampaign>(sameRow)->id == "b");

    CHECK(!draw({ .right = true, .confirm = true }));
    title.back();
    CHECK(title.page() == TitleScreen::Page::Campaigns);
    CHECK(!draw({ .right = true, .confirm = true }));
    CHECK(title.page() == TitleScreen::Page::CampaignRemovalConfirmation);
    const auto remove = draw({ .down = true, .confirm = true });
    CHECK(actionAs<title::RemoveCampaign>(remove) && actionAs<title::RemoveCampaign>(remove)->id == "b");
    CHECK(title.page() == TitleScreen::Page::Campaigns);

    // A disappearing target cannot turn into its former neighbor.
    CHECK(!draw({ .right = true, .confirm = true }));
    campaigns.erase(campaigns.begin() + 2);
    title.setCampaigns(campaigns, "a");
    CHECK(title.page() == TitleScreen::Page::Campaigns);
    const auto clean = draw({ .up = true, .confirm = true });
    CHECK(actionAs<title::SelectCampaign>(clean) && actionAs<title::SelectCampaign>(clean)->id == "default");
    CHECK(isAction<title::SelectCampaign>(draw({ .right = true, .confirm = true })));
    campaigns.front().canRemove = true;
    title.setCampaigns(campaigns, "a");
    CHECK(!draw({ .right = true, .confirm = true }));
    CHECK(title.page() == TitleScreen::Page::CampaignRemovalConfirmation);
    const auto restore = draw({ .down = true, .confirm = true });
    CHECK(actionAs<title::RemoveCampaign>(restore) && actionAs<title::RemoveCampaign>(restore)->id == "default");
}

void testCampaignRename()
{
    using namespace sokoban;
    const FontAtlas font = FontAtlas::load(fontPath);
    UiContext ui(font);
    TitleScreen title;
    std::vector<TitleCampaignInfo> campaigns {
        { "default", "Official Campaign", false }, { "a", "Garden" }, { "b", "Garden" }
    };
    title.setCampaigns(campaigns, "a");
    constexpr Vec2 viewport { 640, 360 };
    const auto draw = [&](TitleScreenInput input = {}, UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto result = title.draw(ui, viewport, input);
        ui.endFrame();
        return result;
    };
    const auto click = [&](Vec2 point) {
        return draw({}, { .position = point, .pressedAt = point, .releasedAt = point });
    };
    const auto key = [&](SDL_Keycode keycode, SdlTextInputResult result) {
        SDL_Event event {};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.key = keycode;
        title.handleTextResult(event, result);
    };
    title.open();
    draw({ .up = true });
    draw({ .up = true, .confirm = true });

    // Select Rename on the second Garden without changing the active campaign.
    CHECK(!click({ 125, 171 }));
    CHECK(title.page() == TitleScreen::Page::CampaignRename);
    CHECK(title.textFocused());
    auto* edit = title.activeTextEdit();
    CHECK(edit && edit->selectedText() == "Garden");
    if (!edit) return;
    draw();
    CHECK(title.textInputArea().size.y > 0);
    constexpr Vec2 nameStart { 104, 163 }, nameEnd { 250, 163 };
    draw({}, { .position = nameStart, .down = true, .pressedAt = nameStart });
    draw({}, { .position = nameEnd, .releasedAt = nameEnd });
    CHECK(edit->selectedText() == "Garden");
    edit->setText("  ");
    key(SDLK_RETURN, SdlTextInputResult::Submit);
    const auto invalid = draw();
    const auto* attempt = actionAs<title::RenameCampaign>(invalid);
    CHECK(attempt && attempt->id == "b" && attempt->name == "  ");
    title.setCampaignError("Enter a campaign name.");
    draw();
    CHECK(title.activeTextEdit() == edit && edit->text() == "  ");
    edit->setText("Jardim de Inverno");
    key(SDLK_TAB, SdlTextInputResult::Blur);
    CHECK(!title.textFocused());
    const auto save = draw({ .confirm = true });
    const auto* rename = actionAs<title::RenameCampaign>(save);
    CHECK(rename && rename->id == "b" && rename->name == "Jardim de Inverno");
    campaigns[2].name = "Jardim de Inverno";
    std::swap(campaigns[1], campaigns[2]);
    title.setCampaigns(campaigns, "a");
    title.campaignRenamed();
    const auto selected = draw({ .confirm = true });
    CHECK(actionAs<title::SelectCampaign>(selected) && actionAs<title::SelectCampaign>(selected)->id == "b");

    // The shipped campaign can be renamed even before it has local edits.
    draw({ .up = true });
    draw({ .left = true, .confirm = true });
    CHECK(title.textFocused() && edit->text() == "Official Campaign");
    edit->setText("New name");
    key(SDLK_ESCAPE, SdlTextInputResult::Blur);
    CHECK(title.page() == TitleScreen::Page::Campaigns);
    draw({ .left = true, .confirm = true });
    CHECK(title.textFocused() && edit->text() == "Official Campaign");
    edit->setText("Meu mundo");
    const auto shipped = draw({ .down = true, .confirm = true });
    const auto* renamedShipped = actionAs<title::RenameCampaign>(shipped);
    CHECK(renamedShipped && renamedShipped->id == "default" && renamedShipped->name == "Meu mundo");
    CHECK(!click({ 450, 270 })); // Cancel
    CHECK(title.page() == TitleScreen::Page::Campaigns);

    // A refresh may remove the campaign while its name is being edited.
    draw({ .down = true });
    draw({ .left = true, .confirm = true });
    CHECK(title.textFocused() && edit->text() == "Jardim de Inverno");
    campaigns.erase(campaigns.begin() + 1);
    title.setCampaigns(campaigns, "a");
    CHECK(title.page() == TitleScreen::Page::Campaigns && !title.activeTextEdit());
    CHECK(!draw());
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
            .completedPuzzles = 2,
        },
        {},
        {
            .state = sokoban::SaveSlotState::Ready,
            .completed = true,
            .completedPuzzles = 4,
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
        { .state = sokoban::SaveSlotState::Recoverable },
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
    constexpr Vec2 makeButton { 600.0f, 372.0f };
    constexpr Vec2 optionsButton { 600.0f, 423.0f };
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

void testMenuScaleAndPhysicalInput()
{
    using namespace sokoban;
    const auto font = FontAtlas::load(fontPath);
    UiContext ui(font);
    TitleScreen title;
    title.setCampaigns({ { "default", "Garden" } }, "default");
    title.open();
    Vec2 viewport { 1600.0f, 1080.0f };
    const auto frame = [&](float scale, TitleScreenInput input = {}, UiPointerInput pointer = {}) {
        ui.beginFrame(viewport, pointer);
        const auto result = title.draw(ui, viewport, input, scale);
        ui.endFrame();
        return result;
    };
    const auto bounds = [&](UiDrawKind kind) {
        const auto& commands = ui.drawData().commands;
        const auto found = std::ranges::find(commands, kind, &UiDrawCommand::kind);
        CHECK(found != commands.end());
        return found == commands.end() ? UiRect {} : found->rect;
    };
    const auto focusedButton = [&] {
        const auto& commands = ui.drawData().commands;
        const auto found = std::ranges::find_if(commands, [](const UiDrawCommand& command) {
            return command.kind == UiDrawKind::LatticeSurface && command.lattice.shape == UiSurfaceShape::Plain &&
                command.effectOptions == uiTheme::brass;
        });
        CHECK(found != commands.end());
        return found == commands.end() ? UiRect {} : found->rect;
    };
    frame(1.0f, { .down = true }); // Maker
    const auto baseRow = focusedButton();
    const auto basePanel = bounds(UiDrawKind::PanelPaper);
    frame(1.5f);
    const auto largeRow = focusedButton();
    CHECK(largeRow.size == baseRow.size * 1.5f);
    CHECK(bounds(UiDrawKind::PanelPaper).size.x > basePanel.size.x * 1.48f);
    CHECK(std::ranges::any_of(ui.drawData().commands, [](const UiDrawCommand& command) {
        return command.kind == UiDrawKind::FontGlyph && command.fontSize == 66.0f;
    }));
    const Vec2 press { largeRow.position.x + 6.0f, largeRow.position.y + largeRow.size.y * 0.5f };
    CHECK(!ui.contains(baseRow, press));
    CHECK(isAction<title::OpenMaker>(frame(1.5f, {},
        { .position = press, .pressedAt = press, .releasedAt = press })));

    title.open();
    frame(1.5f, { .up = true });
    frame(1.5f, { .up = true, .confirm = true });
    frame(1.5f, { .left = true, .confirm = true });
    CHECK(title.page() == TitleScreen::Page::CampaignRename);
    frame(1.0f);
    const auto baseCaret = title.textInputArea();
    frame(1.5f);
    const auto largeCaret = title.textInputArea();
    CHECK(baseCaret.size.y > 0.0f && largeCaret.size.y > baseCaret.size.y * 1.4f);
    const auto field = bounds(UiDrawKind::LatticeSurface);
    CHECK(ui.contains(field, largeCaret.position));
    const Vec2 fieldPress { field.position.x + 2.0f, field.position.y + field.size.y * 0.5f };
    CHECK(title.handleTextPress(ui, fieldPress, false));
    const auto* edit = title.activeTextEdit();
    CHECK(edit && edit->caret() == 0);

    viewport = { 320.0f, 240.0f };
    frame(1.75f);
    const auto compact = bounds(UiDrawKind::PanelPaper);
    CHECK(compact.position.x > 0.0f && compact.position.y > 0.0f);
    CHECK(compact.position.x + compact.size.x < viewport.x);
    CHECK(compact.position.y + compact.size.y < viewport.y);
    CHECK(ui.contains(compact, title.textInputArea().position));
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

    // In title context Back returns to the underlying overlay.
    menu.open(false);
    CHECK(!menu.dispatch(settings, sokoban::options::intent::ActivateRow { sokoban::OptionsMenuRowId::Back }));
    CHECK(!menu.isOpen());
    menu.open(false);
    draw({ .up = true });
    CHECK(!draw({ .confirm = true }));
    CHECK(menu.page() == sokoban::OptionsMenu::Page::QuitConfirmation);
}

void testDeveloperWipeConfirmation()
{
    using namespace sokoban;
    OptionsMenu menu;
    UserSettings settings;
    menu.open();
    const auto mainRows = optionsMenuRows(menu.state(), settings);
    const auto entry = std::ranges::find(mainRows, "Developer Menu", &OptionsMenuRow::label);
#if SOKOBAN_ENABLE_DEBUG_UI
    CHECK(entry != mainRows.end());
    const auto activate = [&](OptionsMenuRowId row) {
        return menu.dispatch(settings, options::intent::ActivateRow {row});
    };
    CHECK(!activate(OptionsMenuRowId::ConfirmWipe));
    CHECK(!activate(OptionsMenuRowId::Developer));
    CHECK(menu.page() == OptionsMenu::Page::Developer);
    CHECK(!activate(OptionsMenuRowId::WipeSaves));
    CHECK(menu.page() == OptionsMenu::Page::WipeConfirmation);
    CHECK(!menu.handleInput(settings, { .confirm = true }));
    CHECK(menu.page() == OptionsMenu::Page::Developer);
    CHECK(!activate(OptionsMenuRowId::WipeSaves));
    menu.back();
    CHECK(menu.page() == OptionsMenu::Page::Developer);
    CHECK(!activate(OptionsMenuRowId::WipeSaves));
    CHECK(isAction<options::WipeSaves>(menu.handleInput(settings, { .down = true, .confirm = true })));
    CHECK(!activate(OptionsMenuRowId::ConfirmWipe));
#else
    CHECK(entry == mainRows.end());
#endif
}

} // namespace

int main()
{
    testTitleNavigationAndResults();
    testInstalledCampaignBrowser();
    testCampaignRemovalConfirmation();
    testCampaignRename();
    testMainTitlePointerActivation();
    testMenuScaleAndPhysicalInput();
    testTitleSoundsFollowAcceptedSemanticActions();
    testSaveSlotsPage();
    testDamagedSaveSlotBehavior();
    testOptionsTitleExitRow();
    testDeveloperWipeConfirmation();

    if (failures == 0) {
        std::cout << "TitleScreenTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "TitleScreenTests: " << failures << " of " << checks
              << " checks failed\n";
    return 1;
}
