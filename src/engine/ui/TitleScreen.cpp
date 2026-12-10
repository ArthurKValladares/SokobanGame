#include "engine/ui/TitleScreen.hpp"

#include "engine/CampaignLibrary.hpp"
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
#include <utility>

namespace sokoban {
namespace {

using uiControls::ButtonTone;

enum MainControl : uint8_t {
    Play = 1,
    SaveSlots,
    Make,
    Options,
    Quit,
    Campaigns,
};

constexpr std::size_t campaignsPerPage = 5;
enum CampaignControl : UiControlId {
    PreviousPage = 1,
    NextPage,
    BackToTitle,
    FirstCampaign,
};

enum RenameControl : UiControlId { NameField = 1, SaveName, CancelRename };
constexpr UiControlId removeOffset = 1;
constexpr UiControlId renameOffset = 2;
constexpr UiControlId controlsPerCampaign = 3;

UiControlId campaignRowId(std::size_t index)
{
    return FirstCampaign + index * controlsPerCampaign;
}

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

void drawCampaignName(
    UiContext& ui,
    UiRect bounds,
    std::string_view name,
    Vec4 color,
    float size)
{
    const float width = ui.measureText(name, size).x;
    const float available = std::max(1.0f, bounds.size.x - 14.0f);
    ui.centeredText(
        bounds,
        name,
        color,
        width > available ? size * available / width : size);
}

void drawCampaignNotice(UiContext& ui, UiRect bounds, std::string_view message, float scale)
{
    const float size = 16.0f * scale;
    const auto& lines = ui.wrapText(message, bounds.size.x, size);
    ui.pushClip(bounds);
    auto line = bounds;
    line.size.y = 20.0f * scale;
    for (const auto& text : lines) {
        ui.centeredText(line, text, { 1.0f, 0.76f, 0.63f, 1.0f }, size);
        line.position.y += line.size.y;
        if (line.position.y >= bounds.position.y + bounds.size.y) break;
    }
    ui.popClip();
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

void TitleScreen::setCampaigns(
    std::vector<TitleCampaignInfo> campaigns,
    std::string activeId)
{
    campaigns_ = std::move(campaigns);
    const auto active =
        std::ranges::find(campaigns_, activeId, &TitleCampaignInfo::id);
    activeCampaign_.reset();
    if (active != campaigns_.end())
        activeCampaign_ = static_cast<std::size_t>(active - campaigns_.begin());
    if (page_ == Page::Campaigns) {
        const auto lastPage = campaigns_.empty() ? 0 : (campaigns_.size() - 1) / campaignsPerPage;
        campaignPage_ = std::min(campaignPage_, lastPage);
    } else if (page_ == Page::CampaignRemovalConfirmation || page_ == Page::CampaignRename) {
        const auto pending = std::ranges::find(campaigns_, pendingCampaignId_, &TitleCampaignInfo::id);
        if (pending == campaigns_.end() ||
            (page_ == Page::CampaignRemovalConfirmation && !pending->canRemove))
            setPage(Page::Campaigns);
    }
    campaignError_.clear();
}

void TitleScreen::setCampaignError(std::string message)
{
    if (!message.empty() && message != campaignError_)
        sounds_.push(UiSound::Error);
    campaignError_ = std::move(message);
    if (page_ == Page::CampaignRename && !campaignError_.empty()) {
        focus_ = NameField;
        renameFocused_ = true;
    }
}

void TitleScreen::campaignRenamed()
{
    if (page_ == Page::CampaignRename) setPage(Page::Campaigns);
}

void TitleScreen::blurTextField()
{
    renameFocused_ = false;
    renameEdit_.clearComposition();
    renameCaret_ = {};
}

bool TitleScreen::handleTextPress(UiContext& ui, Vec2 position, bool extend)
{
    if (page_ != Page::CampaignRename) return false;
    renamePressHandled_ = true;
    if (ui.contains(renameBounds_, position)) {
        focus_ = NameField;
        renameFocused_ = true;
        renameField_.placeCaret(ui, renameBounds_, renameEdit_, renameTextSize_, position, extend);
        return true;
    }
    const bool hadFocus = renameFocused_;
    blurTextField();
    return hadFocus;
}

void TitleScreen::handleTextResult(const SDL_Event& event, SdlTextInputResult result)
{
    if (!renameFocused_) return;
    if (result == SdlTextInputResult::Submit) {
        renameSubmit_ = true;
        blurTextField();
    } else if (result == SdlTextInputResult::Blur) {
        if (event.key.key == SDLK_ESCAPE) {
            back();
        } else {
            blurTextField();
            focus_ = (event.key.mod & SDL_KMOD_SHIFT) ? CancelRename : SaveName;
        }
    }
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
    if (page_ == Page::CampaignRemovalConfirmation || page_ == Page::CampaignRename) {
        setPage(Page::Campaigns);
        return;
    }
    slotPickForNewGame_ = false;
    setPage(Page::Main);
}

void TitleScreen::setPage(Page page)
{
    if (page_ == Page::CampaignRename || page == Page::CampaignRename)
        campaignError_.clear();
    page_ = page;
    selectedRow_ = 0;
    focus_ = 0;
    deleteColumnFocused_ = false;
    if (page != Page::SlotDeleteConfirmation) {
        pendingDeleteSlot_ = -1;
    }
    if (page != Page::SaveSlots && page != Page::SlotDeleteConfirmation) {
        slotPickForNewGame_ = false;
        saveSlotError_.clear();
    }
    if (page == Page::Campaigns) {
        auto row = activeCampaign_.value_or(0);
        const auto pending = std::ranges::find(campaigns_, pendingCampaignId_, &TitleCampaignInfo::id);
        if (pending != campaigns_.end()) row = static_cast<std::size_t>(pending - campaigns_.begin());
        campaignPage_ = row / campaignsPerPage;
        if (row < campaigns_.size()) focus_ = campaignRowId(row);
    }
    if (page != Page::CampaignRemovalConfirmation && page != Page::CampaignRename)
        pendingCampaignId_.clear();
    if (page == Page::CampaignRename) {
        focus_ = NameField;
        renameFocused_ = true;
    } else {
        blurTextField();
    }
    renameBounds_ = {};
    renamePressHandled_ = false;
    renameSubmit_ = false;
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
    case Page::Campaigns:
        action = drawCampaigns(ui, panel, input);
        break;
    case Page::CampaignRemovalConfirmation:
        action = drawCampaignRemovalConfirmation(ui, panel, input);
        break;
    case Page::CampaignRename:
        action = drawCampaignRename(ui, panel, input);
        break;
    }
    if (action) {
        sounds_.push(UiSound::Confirm);
    } else if (page_ != previousPage) {
        sounds_.push(
            page_ == Page::Main || previousPage == Page::SlotDeleteConfirmation ||
                previousPage == Page::CampaignRemovalConfirmation || previousPage == Page::CampaignRename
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
    tree.spacer(tree.root(), 14.0f);
    const UiLayoutNode campaignsRow = tree.item(tree.root(), 58.0f);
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

    std::array<UiControlRegion, 6> controls;
    std::size_t controlCount = 0;
    controls[controlCount++] = { MainControl::Play, rowRect(primaryRow) };
    if (showSaveSlots) {
        controls[controlCount++] = { MainControl::SaveSlots,
                                     rowRect(saveSlotsRow) };
    }
    controls[controlCount++] = { MainControl::Make, rowRect(makeRow) };
    controls[controlCount++] = { MainControl::Options, rowRect(optionsRow) };
    controls[controlCount++] = { MainControl::Campaigns,
                                 rowRect(campaignsRow) };
    controls[controlCount++] = { MainControl::Quit, rowRect(quitRow) };
    const auto regions = std::span(controls).first(controlCount);
    const UiInteraction interaction = ui.resolveControls(
        "TitleMain",
        regions,
        focus_,
        {
            .previous = input.up,
            .next = input.down,
            .activate = input.confirm,
        });
    focus_ = interaction.focused;
    const auto focus = std::ranges::find(regions, focus_, &UiControlRegion::id);
    selectedRow_ =
        focus == regions.end() ? 0 : static_cast<int>(focus - regions.begin());

    // The brand block keeps its custom subtitle size.
    ui.centeredText(
        rowRect(page.title),
        "SOKOBAN 3D",
        { 0.94f, 0.96f, 0.93f, 1.0f },
        44.0f * verticalScale);
    const UiRect subtitle = rowRect(page.subtitle);
    drawCampaignName(
        ui,
        subtitle,
        activeCampaign_ ? std::string_view(campaigns_[*activeCampaign_].name)
                        : "a tile-pushing puzzle",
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
    if (uiControls::button(
            ui,
            interaction,
            MainControl::Campaigns,
            rowRect(campaignsRow),
            "Campaign Browser")) {
        setPage(Page::Campaigns);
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

std::optional<TitleAction> TitleScreen::drawCampaigns(
    UiContext& ui,
    UiRect panel,
    const TitleScreenInput& input)
{
    if (panel.size.x <= 0 || panel.size.y <= 0) return std::nullopt;
    const float scale = std::min(1.0f, panel.size.y / 640.0f);
    const std::size_t first = campaignPage_ * campaignsPerPage;
    const std::size_t count =
        std::min(campaignsPerPage, campaigns_.size() - first);
    menuKit::MenuPage page(18.0f, true, scale, &ui.frameArena());
    auto& tree = page.tree;
    const auto root = tree.root();
    std::array<UiLayoutNode, campaignsPerPage> items {};
    std::array<UiLayoutNode, campaignsPerPage> renameItems {};
    std::array<UiLayoutNode, campaignsPerPage> removeItems {};
    const float actionWidth = std::min(90.0f * scale, std::max(0.0f, panel.size.x - 84.0f) * 0.22f);
    for (std::size_t i = 0; i < count; ++i) {
        const auto row = tree.row(root, UiLayoutSize::fixed(48.0f * scale), 8.0f * scale);
        renameItems[i] = tree.item(row, UiLayoutSize::fixed(actionWidth), UiLayoutSize::fill());
        items[i] = tree.item(row, UiLayoutSize::fill(), UiLayoutSize::fill());
        if (campaigns_[first + i].canRemove)
            removeItems[i] = tree.item(row, UiLayoutSize::fixed(actionWidth), UiLayoutSize::fill());
        tree.spacer(root, 6.0f * scale);
    }
    const auto notice = tree.item(root, 50.0f * scale);
    const bool paginated = campaigns_.size() > campaignsPerPage;
    UiLayoutNode previous {}, next {};
    if (paginated) {
        const auto pager =
            tree.row(root, UiLayoutSize::fixed(44.0f * scale), 10.0f);
        previous = tree.item(pager, UiLayoutSize::fill(), UiLayoutSize::fill());
        next = tree.item(pager, UiLayoutSize::fill(), UiLayoutSize::fill());
    }
    tree.flexibleSpacer(root);
    const auto online = tree.item(root, 24.0f * scale);
    const auto status = tree.item(root, 26.0f * scale);
    tree.spacer(root, 8.0f * scale);
    const auto back = tree.item(root, 46.0f * scale);
    tree.arrange(panel);
    page.drawHeader(
        ui, "CAMPAIGN BROWSER", 36.0f * scale, "Installed on this device");

    if (focus_ >= FirstCampaign) {
        const auto index = static_cast<std::size_t>((focus_ - FirstCampaign) / controlsPerCampaign);
        if (index >= first && index < first + count) {
            const auto row = campaignRowId(index);
            if (input.up || input.down) focus_ = row;
            else if (input.left) focus_ = focus_ == row + removeOffset ? row : row + renameOffset;
            else if (input.right && focus_ == row + renameOffset) focus_ = row;
            else if (input.right && campaigns_[index].canRemove) focus_ = row + removeOffset;
        }
    }
    std::array<UiControlRegion, controlsPerCampaign * campaignsPerPage + 3> controls;
    std::size_t total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto id = campaignRowId(first + i);
        controls[total++] = { id, tree.rect(items[i]) };
        controls[total++] = { id + renameOffset, tree.rect(renameItems[i]), true, focus_ == id + renameOffset };
        if (campaigns_[first + i].canRemove) {
            controls[total++] = { id + removeOffset, tree.rect(removeItems[i]), true, focus_ == id + removeOffset };
        }
    }
    if (paginated) {
        controls[total++] = { PreviousPage, tree.rect(previous), first > 0 };
        controls[total++] = { NextPage,
                              tree.rect(next),
                              first + count < campaigns_.size() };
    }
    controls[total++] = { BackToTitle, tree.rect(back) };
    const auto regions = std::span(controls).first(total);
    const auto interaction = ui.resolveControls(
        "TitleCampaigns",
        regions,
        focus_,
        { .previous = input.up,
          .next = input.down,
          .activate = input.confirm });
    focus_ = interaction.focused;
    const auto focused =
        std::ranges::find(regions, focus_, &UiControlRegion::id);
    selectedRow_ = static_cast<int>(focused - regions.begin());

    std::optional<TitleAction> action;
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = first + i;
        const auto bounds = tree.rect(items[i]);
        const auto& campaign = campaigns_[index];
        const bool chosen = uiControls::button(
            ui,
            interaction,
            campaignRowId(index),
            bounds,
            {},
            activeCampaign_ == index ? ButtonTone::Accent : ButtonTone::Normal);
        drawCampaignName(
            ui,
            bounds,
            campaign.name,
            { 0.92f, 0.94f, 0.92f, 1.0f },
            24.0f * scale);
        if (chosen) action = title::SelectCampaign { campaign.id };
        const auto renameBounds = tree.rect(renameItems[i]);
        const bool rename = uiControls::button(ui, interaction,
            campaignRowId(index) + renameOffset, renameBounds, {});
        drawCampaignName(ui, renameBounds, "Rename", { 0.92f, 0.94f, 0.92f, 1.0f }, 19.0f * scale);
        if (rename) {
            pendingCampaignId_ = campaign.id;
            renameEdit_.setText(campaign.name);
            renameEdit_.selectAll();
            setPage(Page::CampaignRename);
            return std::nullopt;
        }
        if (campaign.canRemove) {
            const auto removeBounds = tree.rect(removeItems[i]);
            const bool restore = campaign.id == CampaignLibrary::defaultId;
            const bool remove = uiControls::button(ui, interaction, campaignRowId(index) + removeOffset,
                removeBounds, {}, ButtonTone::Danger);
            drawCampaignName(ui, removeBounds, restore ? "Restore" : "Delete",
                { 0.96f, 0.88f, 0.85f, 1.0f }, 19.0f * scale);
            if (remove) {
                pendingCampaignId_ = campaign.id;
                setPage(Page::CampaignRemovalConfirmation);
                return std::nullopt;
            }
        }
    }
    if (!campaignError_.empty() || campaigns_.empty()) {
        drawCampaignNotice(ui, tree.rect(notice),
            campaignError_.empty() ? "No installed campaigns" : std::string_view(campaignError_), scale);
    }
    if (paginated) {
        const auto pageButton = [&](UiControlId id,
                                    UiLayoutNode node,
                                    std::string_view label,
                                    bool enabled) {
            return uiControls::button(
                ui,
                tree.rect(node),
                label,
                { .focused = focus_ == id,
                  .activate = interaction.activated == id,
                  .enabled = enabled,
                  .contentScale = scale });
        };
        if (pageButton(PreviousPage, previous, "Previous", first > 0)) {
            --campaignPage_;
            focus_ = campaignRowId(campaignPage_ * campaignsPerPage);
            sounds_.push(UiSound::Navigate);
        } else if (pageButton(
                       NextPage,
                       next,
                       "Next",
                       first + count < campaigns_.size())) {
            ++campaignPage_;
            focus_ = campaignRowId(campaignPage_ * campaignsPerPage);
            sounds_.push(UiSound::Navigate);
        }
    }
    ui.centeredText(
        tree.rect(online),
        "Online catalog",
        { 0.82f, 0.86f, 0.84f, 1.0f },
        18.0f * scale);
    ui.centeredText(
        tree.rect(status),
        "Downloads will open when the server is ready.",
        { 0.65f, 0.70f, 0.68f, 1.0f },
        16.0f * scale);
    if (uiControls::button(
            ui, interaction, BackToTitle, tree.rect(back), "Back"))
        setPage(Page::Main);
    return action;
}

std::optional<TitleAction> TitleScreen::drawCampaignRemovalConfirmation(
    UiContext& ui,
    UiRect panel,
    const TitleScreenInput& input)
{
    const auto campaign = std::ranges::find(campaigns_, pendingCampaignId_, &TitleCampaignInfo::id);
    if (campaign == campaigns_.end() || !campaign->canRemove) {
        setPage(Page::Campaigns);
        return std::nullopt;
    }
    const bool restore = campaign->id == CampaignLibrary::defaultId;
    const float scale = std::min(1.0f, panel.size.y / 640.0f);
    menuKit::MenuPage page(20.0f, true, scale, &ui.frameArena());
    auto& tree = page.tree;
    const auto message = tree.item(tree.root(), UiLayoutSize::fill(), UiLayoutSize::fill());
    const auto cancel = tree.item(tree.root(), 52.0f * scale);
    tree.spacer(tree.root(), 10.0f * scale);
    const auto confirm = tree.item(tree.root(), 52.0f * scale);
    tree.arrange(panel);

    drawCampaignName(ui, tree.rect(page.title), restore ? "RESTORE CAMPAIGN?" : "DELETE CAMPAIGN?",
        { 0.94f, 0.96f, 0.93f, 1.0f }, 36.0f * scale);
    drawCampaignName(ui, tree.rect(page.subtitle), campaign->name,
        { 0.82f, 0.86f, 0.83f, 1.0f }, 21.0f * scale);
    ui.divider(tree.rect(page.divider));
    const auto bounds = tree.rect(message);
    const auto detail = restore
        ? "Restore the shipped name and overworld? Your shared puzzle drafts and play saves are kept."
        : "Permanently delete this campaign, its overworld drafts and all its play saves from this device? Your shared puzzle drafts are kept.";
    const auto& lines = ui.wrapText(detail, bounds.size.x, 20.0f * scale);
    auto line = bounds;
    line.size.y = 26.0f * scale;
    ui.pushClip(bounds);
    for (const auto& text : lines) {
        ui.centeredText(line, text, { 0.90f, 0.76f, 0.68f, 1.0f }, 20.0f * scale);
        line.position.y += line.size.y;
    }
    ui.popClip();

    constexpr UiControlId cancelId = 1, confirmId = 2;
    const std::array controls { UiControlRegion { cancelId, tree.rect(cancel) },
                                UiControlRegion { confirmId, tree.rect(confirm) } };
    const auto interaction = ui.resolveControls("TitleCampaignRemoval", controls, focus_,
        { .previous = input.up, .next = input.down, .activate = input.confirm });
    focus_ = interaction.focused;
    selectedRow_ = focus_ == confirmId ? 1 : 0;
    if (uiControls::button(ui, interaction, cancelId, tree.rect(cancel), "Cancel")) {
        setPage(Page::Campaigns);
    } else if (uiControls::button(ui, interaction, confirmId, tree.rect(confirm),
                   restore ? "Restore Shipped Campaign" : "Delete Campaign", ButtonTone::Danger)) {
        const title::RemoveCampaign action { campaign->id };
        setPage(Page::Campaigns);
        return action;
    }
    return std::nullopt;
}

std::optional<TitleAction> TitleScreen::drawCampaignRename(
    UiContext& ui, UiRect panel, const TitleScreenInput& input)
{
    if (panel.size.x <= 0 || panel.size.y <= 0) return std::nullopt;
    const float scale = std::min(1.0f, panel.size.y / 640.0f);
    menuKit::MenuPage page(20.0f, false, scale, &ui.frameArena());
    auto& tree = page.tree;
    const auto root = tree.root();
    const auto field = tree.item(root, 48.0f * scale);
    tree.spacer(root, 8.0f * scale);
    const auto notice = tree.item(root, 60.0f * scale);
    const auto row = tree.row(root, UiLayoutSize::fixed(48.0f * scale), 10.0f * scale);
    const auto save = tree.item(row, UiLayoutSize::fill(), UiLayoutSize::fill());
    const auto cancel = tree.item(row, UiLayoutSize::fill(), UiLayoutSize::fill());
    tree.arrange(panel);
    drawCampaignName(ui, tree.rect(page.title), "RENAME CAMPAIGN",
        { 0.94f, 0.96f, 0.93f, 1.0f }, 36.0f * scale);
    ui.divider(tree.rect(page.divider));
    renameBounds_ = tree.rect(field);
    renameTextSize_ = 20.0f * scale;
    if (const auto press = ui.mousePressPosition(); press && !renamePressHandled_)
        handleTextPress(ui, *press, false);
    const auto name = renameField_.draw(ui, "TitleCampaignRenameField", renameBounds_, renameEdit_,
        { .focused = renameFocused_, .pressAlreadyHandled = std::exchange(renamePressHandled_, false),
          .placeholder = "Campaign name", .textSize = renameTextSize_ });
    if (renameFocused_) renameCaret_ = name.caret;

    const std::array controls {
        UiControlRegion { NameField, renameBounds_ },
        UiControlRegion { SaveName, tree.rect(save) },
        UiControlRegion { CancelRename, tree.rect(cancel) }
    };
    const auto interaction = ui.resolveControls("TitleCampaignRename", controls, focus_,
        { .previous = input.up || input.left, .next = input.down || input.right, .activate = input.confirm });
    focus_ = interaction.focused;
    selectedRow_ = static_cast<int>(focus_ - NameField);
    if (focus_ != NameField) blurTextField();
    else if (interaction.activated == NameField || input.up || input.down || input.left || input.right)
        renameFocused_ = true;
    if (!campaignError_.empty()) drawCampaignNotice(ui, tree.rect(notice), campaignError_, scale);

    const bool saveClicked = uiControls::button(ui, interaction, SaveName, tree.rect(save), "Save", ButtonTone::Accent);
    if (uiControls::button(ui, interaction, CancelRename, tree.rect(cancel), "Cancel")) {
        setPage(Page::Campaigns);
    } else if (std::exchange(renameSubmit_, false) || saveClicked) {
        return title::RenameCampaign { pendingCampaignId_, renameEdit_.text() };
    }
    return std::nullopt;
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
        ui, slotPickForNewGame_ ? "CHOOSE A SLOT" : "SAVE SLOTS", 40.0f);
    drawCampaignName(
        ui,
        tree.rect(page.subtitle),
        activeCampaign_ ? std::string_view(campaigns_[*activeCampaign_].name) : "Local progress",
        { 0.62f, 0.67f, 0.65f, 1.0f },
        16.0f);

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

        char slotLabel[32];
        std::snprintf(slotLabel, sizeof(slotLabel), "Slot %zu", i + 1);
        if (uiControls::button(
                ui,
                slotRect,
                slotLabel,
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
            if (slot.completedPuzzles > 0) {
                std::snprintf(
                    statusBuffer,
                    sizeof(statusBuffer),
                    "%d puzzles solved",
                    slot.completedPuzzles);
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
            : (slotPickForNewGame_ ? "Choose a slot for this campaign."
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
    if (activeCampaign_)
        drawCampaignName(
            ui,
            tree.rect(page.subtitle),
            campaigns_[*activeCampaign_].name,
            { 0.62f, 0.67f, 0.65f, 1.0f },
            16.0f);
    ui.centeredText(
        tree.rect(message),
        "Erase this campaign's progress in this slot?",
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
