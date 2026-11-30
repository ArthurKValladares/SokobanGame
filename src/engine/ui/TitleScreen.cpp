#include "engine/ui/TitleScreen.hpp"

#include "engine/ui/MenuKit.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiLayout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace sokoban {
namespace {

using uiControls::ButtonTone;

enum MainControl : uint8_t {
    Play = 1,
    SaveSlots,
    Make,
    Options,
    Quit,
};

constexpr float titleBackgroundAspect = 16.0f / 9.0f;

UiRect aspectFillUv(Vec2 viewport, float imageAspect)
{
    if (viewport.x <= 0.0f || viewport.y <= 0.0f || imageAspect <= 0.0f) {
        return { {}, { 1.0f, 1.0f } };
    }
    const float viewportAspect = viewport.x / viewport.y;
    if (viewportAspect > imageAspect) {
        const float height = imageAspect / viewportAspect;
        return { { 0.0f, (1.0f - height) * 0.5f }, { 1.0f, height } };
    }
    const float width = viewportAspect / imageAspect;
    return { { (1.0f - width) * 0.5f, 0.0f }, { width, 1.0f } };
}

UiRect leftColumn(Vec2 viewport, float desiredWidth)
{
    const float width =
        std::min(desiredWidth, std::max(viewport.x - 32.0f, 0.0f));
    const float preferredMargin = std::clamp(viewport.x * 0.055f, 16.0f, 96.0f);
    return {
        { std::min(preferredMargin, std::max(viewport.x - width, 0.0f)), 0.0f },
        { width, viewport.y },
    };
}

} // namespace

void TitleScreen::open()
{
    open_ = true;
    setPage(Page::Main);
}

void TitleScreen::setSaveSlots(std::vector<SaveSlotInfo> slots, int activeSlot)
{
    saveSlots_ = std::move(slots);
    activeSlot_ = std::clamp(
        activeSlot, 0, std::max(static_cast<int>(saveSlots_.size()) - 1, 0));
}

void TitleScreen::setSaveSlotError(std::string message)
{
    if (!message.empty() && message != saveSlotError_)
        sounds_.push(UiSound::Error);
    saveSlotError_ = std::move(message);
}

void TitleScreen::close()
{
    open_ = false;
    slotPickForNewGame_ = false;
    setPage(Page::Main);
}

void TitleScreen::back()
{
    if (!open_ || page_ == Page::Main) {
        return;
    }
    sounds_.push(UiSound::Back);
    if (page_ == Page::SlotDeleteConfirmation) {
        setPage(Page::SaveSlots);
        return;
    }
    slotPickForNewGame_ = false;
    setPage(Page::Main);
}

void TitleScreen::setPage(Page page)
{
    page_ = page;
    selectedRow_ = 0;
    mainFocus_ = 0;
    deleteColumnFocused_ = false;
    if (page != Page::SlotDeleteConfirmation) {
        pendingDeleteSlot_ = -1;
    }
    if (page != Page::SaveSlots && page != Page::SlotDeleteConfirmation) {
        slotPickForNewGame_ = false;
        saveSlotError_.clear();
    }
}

void TitleScreen::navigate(
    const menuKit::RowList& rows,
    const TitleScreenInput& input)
{
    if (rows.navigate(selectedRow_, input.up, input.down)) {
        deleteColumnFocused_ = false;
    }
}

bool TitleScreen::activeSlotHasSave() const
{
    return activeSlot_ >= 0 &&
        activeSlot_ < static_cast<int>(saveSlots_.size()) &&
        saveSlots_[static_cast<std::size_t>(activeSlot_)].state ==
        SaveSlotState::Ready;
}

bool TitleScreen::anySaveExists() const
{
    return std::any_of(
        saveSlots_.begin(), saveSlots_.end(), [](const SaveSlotInfo& slot) {
            return saveSlotHasStoredData(slot.state);
        });
}

void TitleScreen::drawBackground(UiContext& ui, Vec2 viewport)
{
    const UiRect fullscreen { {}, viewport };
    ui.image(fullscreen, aspectFillUv(viewport, titleBackgroundAspect));
    ui.rect(fullscreen, { 0.015f, 0.020f, 0.021f, 0.12f });
}

std::optional<TitleAction> TitleScreen::draw(
    UiContext& ui,
    Vec2 viewport,
    const TitleScreenInput& input)
{
    if (!open_) {
        return std::nullopt;
    }

    drawBackground(ui, viewport);
    const UiRect panel = page_ == Page::Main
        ? leftColumn(viewport, 520.0f)
        : menuKit::centeredColumn(viewport, 520.0f);

    const Page previousPage = page_;
    const int previousRow = selectedRow_;
    const bool previousColumn = deleteColumnFocused_;
    std::optional<TitleAction> action;
    switch (page_) {
    case Page::Main:
        action = drawMain(ui, panel, input);
        break;
    case Page::SaveSlots:
        action = drawSaveSlots(ui, panel, input);
        break;
    case Page::SlotDeleteConfirmation:
        action = drawSlotDeleteConfirmation(ui, panel, input);
        break;
    }
    if (action) {
        sounds_.push(UiSound::Confirm);
    } else if (page_ != previousPage) {
        sounds_.push(
            page_ == Page::Main || previousPage == Page::SlotDeleteConfirmation
                ? UiSound::Back
                : UiSound::Confirm);
    } else if (
        (input.up || input.down || input.left || input.right) &&
        (selectedRow_ != previousRow ||
         deleteColumnFocused_ != previousColumn)) {
        sounds_.push(UiSound::Navigate);
    }
    return action;
}

std::optional<TitleAction> TitleScreen::drawMain(
    UiContext& ui,
    UiRect panel,
    const TitleScreenInput& input)
{
    if (panel.size.y <= 0.0f) {
        return std::nullopt;
    }
    const bool showSaveSlots = anySaveExists();
    menuKit::MenuPage page(26.0f, true, 1.0f, &ui.frameArena());
    UiLayoutTree& tree = page.tree;
    tree.spacer(tree.root(), 36.0f);
    const UiLayoutNode primaryRow = tree.item(tree.root(), 58.0f);
    tree.spacer(tree.root(), 14.0f);
    UiLayoutNode saveSlotsRow {};
    if (showSaveSlots) {
        saveSlotsRow = tree.item(tree.root(), 58.0f);
        tree.spacer(tree.root(), 14.0f);
    }
    const UiLayoutNode makeRow = tree.item(tree.root(), 58.0f);
    tree.spacer(tree.root(), 14.0f);
    const UiLayoutNode optionsRow = tree.item(tree.root(), 58.0f);
    tree.flexibleSpacer(tree.root());
    const UiLayoutNode quitDivider = tree.item(tree.root(), 1.0f);
    tree.spacer(tree.root(), 20.0f);
    const UiLayoutNode quitRow = tree.item(tree.root(), 58.0f);
    // Fit the complete menu in short windows, including the optional save slot.
    const float layoutHeight = std::max(panel.size.y, tree.minimumSize().y);
    const float verticalScale = panel.size.y / layoutHeight;
    tree.arrange({ panel.position, { panel.size.x, layoutHeight } });
    const auto rowRect = [&](UiLayoutNode node) {
        UiRect rect = tree.rect(node);
        rect.position.y = panel.position.y +
            (rect.position.y - panel.position.y) * verticalScale;
        rect.size.y *= verticalScale;
        return rect;
    };

    std::array<UiControlRegion, 5> controls;
    std::size_t controlCount = 0;
    controls[controlCount++] = { MainControl::Play, rowRect(primaryRow) };
    if (showSaveSlots) {
        controls[controlCount++] = { MainControl::SaveSlots,
                                     rowRect(saveSlotsRow) };
    }
    controls[controlCount++] = { MainControl::Make, rowRect(makeRow) };
    controls[controlCount++] = { MainControl::Options, rowRect(optionsRow) };
    controls[controlCount++] = { MainControl::Quit, rowRect(quitRow) };
    const auto regions = std::span(controls).first(controlCount);
    const UiInteraction interaction = ui.resolveControls(
        "TitleMain",
        regions,
        mainFocus_,
        {
            .previous = input.up,
            .next = input.down,
            .activate = input.confirm,
        });
    mainFocus_ = interaction.focused;
    const auto focus =
        std::ranges::find(regions, mainFocus_, &UiControlRegion::id);
    selectedRow_ =
        focus == regions.end() ? 0 : static_cast<int>(focus - regions.begin());

    // The brand block keeps its custom subtitle size.
    ui.centeredText(
        rowRect(page.title),
        "SOKOBAN 3D",
        { 0.94f, 0.96f, 0.93f, 1.0f },
        44.0f * verticalScale);
    ui.centeredText(
        rowRect(page.subtitle),
        "a tile-pushing puzzle",
        { 0.62f, 0.67f, 0.65f, 1.0f },
        18.0f * verticalScale);
    ui.divider(rowRect(page.divider));

    std::optional<TitleAction> action;
    const bool hasSave = activeSlotHasSave();
    if (uiControls::button(
            ui,
            interaction,
            MainControl::Play,
            rowRect(primaryRow),
            hasSave ? "Continue" : "New Game",
            ButtonTone::Accent)) {
        if (hasSave) {
            action = title::Continue {};
        } else if (anySaveExists()) {
            action = title::NewGame {};
        } else {
            // First run (or every save deleted): pick the slot to begin on.
            slotPickForNewGame_ = true;
            setPage(Page::SaveSlots);
            slotPickForNewGame_ = true;
        }
    }
    char saveSlotLabel[32] {};
    std::snprintf(
        saveSlotLabel, sizeof(saveSlotLabel), "Save Slot %d", activeSlot_ + 1);
    if (showSaveSlots &&
        uiControls::button(
            ui,
            interaction,
            MainControl::SaveSlots,
            rowRect(saveSlotsRow),
            saveSlotLabel)) {
        setPage(Page::SaveSlots);
    }
    if (uiControls::button(
            ui, interaction, MainControl::Make, rowRect(makeRow), "Make")) {
        action = title::OpenMaker {};
    }
    if (uiControls::button(
            ui,
            interaction,
            MainControl::Options,
            rowRect(optionsRow),
            "Options")) {
        action = title::OpenOptions {};
    }
    ui.divider(rowRect(quitDivider));
    if (uiControls::button(
            ui,
            interaction,
            MainControl::Quit,
            rowRect(quitRow),
            "Quit",
            ButtonTone::Danger)) {
        action = title::Quit {};
    }
    return action;
}

std::optional<TitleAction> TitleScreen::drawSaveSlots(
    UiContext& ui,
    UiRect panel,
    const TitleScreenInput& input)
{
    menuKit::RowList rows;
    for (std::size_t i = 0; i < saveSlots_.size(); ++i) {
        (void)rows.add(); // slot rows share their vector index
    }
    const int backRowIndex = rows.add();
    navigate(rows, input);

    menuKit::MenuPage page(26.0f, true, 1.0f, &ui.frameArena());
    UiLayoutTree& tree = page.tree;
    FrameArray<UiLayoutNode> slotRows(ui.frameArena(), saveSlots_.size());
    slotRows.reserve(saveSlots_.size());
    for (std::size_t i = 0; i < saveSlots_.size(); ++i) {
        slotRows.push_back(tree.item(tree.root(), 58.0f));
        tree.spacer(tree.root(), 12.0f);
    }
    tree.spacer(tree.root(), 6.0f);
    const UiLayoutNode notice = tree.item(tree.root(), 24.0f);
    tree.flexibleSpacer(tree.root());
    const UiLayoutNode backRow = tree.item(tree.root(), 52.0f);
    tree.arrange(panel);

    page.drawHeader(
        ui,
        slotPickForNewGame_ ? "CHOOSE A SLOT" : "SAVE SLOTS",
        40.0f,
        slotPickForNewGame_ ? "Where should the new game live?"
                            : "Progress is per slot; settings are shared");

    std::optional<TitleAction> action;
    for (std::size_t i = 0; i < saveSlots_.size(); ++i) {
        const SaveSlotInfo& slot = saveSlots_[i];
        const bool active = static_cast<int>(i) == activeSlot_;
        const bool rowFocused = selectedRow_ == static_cast<int>(i);
        const UiRect row = tree.rect(slotRows[i]);
        const bool deletable = saveSlotHasStoredData(slot.state) &&
            slot.state != SaveSlotState::Unavailable && !slotPickForNewGame_;
        const bool loadable = saveSlotCanLoad(slot.state);

        if (rowFocused && deletable) {
            if (input.right) {
                deleteColumnFocused_ = true;
            }
            if (input.left) {
                deleteColumnFocused_ = false;
            }
        }
        const bool slotFocused =
            rowFocused && !(deletable && deleteColumnFocused_);
        const bool deleteFocused =
            rowFocused && deletable && deleteColumnFocused_;

        constexpr float deleteWidth = 104.0f;
        constexpr float deleteGap = 12.0f;
        UiRect slotRect = row;
        if (deletable) {
            slotRect.size.x -= deleteWidth + deleteGap;
        }

        if (uiControls::button(
                ui,
                slotRect,
                "Slot " + std::to_string(i + 1),
                {
                    .tone = active ? ButtonTone::Accent : ButtonTone::Normal,
                    .focused = slotFocused,
                    .activate = input.confirm && slotFocused,
                    .enabled = loadable,
                })) {
            if (slotPickForNewGame_) {
                action = title::NewGameOnSlot { static_cast<int>(i) };
            } else if (active) {
                setPage(Page::Main);
            } else {
                action = title::SwitchSlot { static_cast<int>(i) };
            }
        }
        if (deletable &&
            uiControls::button(
                ui,
                {
                    { row.position.x + row.size.x - deleteWidth,
                      row.position.y },
                    { deleteWidth, row.size.y },
                },
                "Delete",
                {
                    .tone = ButtonTone::Danger,
                    .focused = deleteFocused,
                    .activate = input.confirm && deleteFocused,
                })) {
            pendingDeleteSlot_ = static_cast<int>(i);
            setPage(Page::SlotDeleteConfirmation);
            pendingDeleteSlot_ = static_cast<int>(i);
        }

        char statusBuffer[64] {};
        std::string_view status;
        if (slot.state == SaveSlotState::Empty) {
            status = "Empty";
        } else if (slot.state == SaveSlotState::Recoverable) {
            status = "Backup available";
        } else if (slot.state == SaveSlotState::Corrupt) {
            status = "Corrupt";
        } else if (slot.state == SaveSlotState::Unavailable) {
            status = "Unavailable";
        } else if (slot.completed) {
            status = "Completed!";
        } else {
            if (slot.completedLevels > 0) {
                std::snprintf(
                    statusBuffer,
                    sizeof(statusBuffer),
                    "%d screens solved",
                    slot.completedLevels);
                status = statusBuffer;
            } else {
                status = "Overworld";
            }
        }
        if (active && !slotPickForNewGame_) {
            char activeStatus[64] {};
            std::snprintf(
                activeStatus,
                sizeof(activeStatus),
                "%.*s  (active)",
                static_cast<int>(status.size()),
                status.data());
            std::copy_n(activeStatus, sizeof(activeStatus), statusBuffer);
            status = statusBuffer;
        }
        const bool damaged = slot.state == SaveSlotState::Corrupt ||
            slot.state == SaveSlotState::Unavailable;
        menuKit::trailingText(
            ui,
            slotRect,
            status,
            damaged ? Vec4 { 0.95f, 0.48f, 0.40f, 1.0f }
                    : (rowFocused ? Vec4 { 0.68f, 0.88f, 0.82f, 1.0f }
                                  : Vec4 { 0.62f, 0.67f, 0.65f, 1.0f }),
            18.0f,
            18.0f);
    }

    const bool hasError = !saveSlotError_.empty();
    ui.centeredText(
        tree.rect(notice),
        hasError
            ? std::string_view(saveSlotError_)
            : (slotPickForNewGame_ ? ""
                                   : "Right focuses a slot's Delete button"),
        hasError ? Vec4 { 0.95f, 0.48f, 0.40f, 1.0f }
                 : Vec4 { 0.58f, 0.63f, 0.62f, 1.0f },
        15.0f);

    const bool backFocused = selectedRow_ == backRowIndex;
    if (uiControls::button(
            ui,
            tree.rect(backRow),
            "Back",
            {
                .focused = backFocused,
                .activate = input.confirm && backFocused,
            })) {
        slotPickForNewGame_ = false;
        setPage(Page::Main);
    }
    return action;
}

std::optional<TitleAction> TitleScreen::drawSlotDeleteConfirmation(
    UiContext& ui,
    UiRect panel,
    const TitleScreenInput& input)
{
    menuKit::RowList rows;
    const int cancelRowIndex = rows.add();
    const int confirmRowIndex = rows.add();
    navigate(rows, input);

    menuKit::MenuPage page(26.0f, true, 1.0f, &ui.frameArena());
    UiLayoutTree& tree = page.tree;
    tree.spacer(tree.root(), 8.0f);
    const UiLayoutNode message = tree.item(tree.root(), 44.0f);
    const UiLayoutNode detail = tree.item(tree.root(), 30.0f);
    tree.spacer(tree.root(), 58.0f);
    const UiLayoutNode cancelRow = tree.item(tree.root(), 58.0f);
    tree.spacer(tree.root(), 18.0f);
    const UiLayoutNode confirmRow = tree.item(tree.root(), 58.0f);
    tree.flexibleSpacer(tree.root());
    tree.arrange(panel);

    char heading[32] {};
    std::snprintf(
        heading, sizeof(heading), "DELETE SLOT %d?", pendingDeleteSlot_ + 1);
    page.drawHeader(ui, heading, 44.0f);
    ui.centeredText(
        tree.rect(message),
        "Erase this save slot?",
        { 0.83f, 0.86f, 0.83f, 1.0f },
        22.0f);
    ui.centeredText(
        tree.rect(detail),
        "Its progress and best records will be gone for good.",
        { 0.86f, 0.62f, 0.52f, 1.0f },
        18.0f);

    std::optional<TitleAction> action;
    const bool cancelFocused = selectedRow_ == cancelRowIndex;
    if (uiControls::button(
            ui,
            tree.rect(cancelRow),
            "Cancel",
            {
                .focused = cancelFocused,
                .activate = input.confirm && cancelFocused,
            })) {
        setPage(Page::SaveSlots);
    }
    const bool confirmFocused = selectedRow_ == confirmRowIndex;
    if (uiControls::button(
            ui,
            tree.rect(confirmRow),
            "Delete Save",
            {
                .tone = ButtonTone::Danger,
                .focused = confirmFocused,
                .activate = input.confirm && confirmFocused,
            })) {
        action = title::DeleteSlot { pendingDeleteSlot_ };
        setPage(Page::SaveSlots);
    }
    return action;
}

} // namespace sokoban
