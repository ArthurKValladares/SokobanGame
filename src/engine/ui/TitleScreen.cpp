#include "engine/ui/TitleScreen.hpp"

#include "engine/CampaignLibrary.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/ShellText.hpp"
#include "engine/ui/MenuKit.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiLayout.hpp"
#include "engine/ui/UiTheme.hpp"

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
constexpr float mainPageHeight = 456.0f;
constexpr float mainPageHeightWithSlots = 508.0f;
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

// An isometric crate resting on its goal, drawn like a small printer's mark.
void drawCrateMark(UiContext& ui, UiRect bounds, float scale)
{
    const Vec2 center {bounds.position.x + bounds.size.x * 0.5f,
                       bounds.position.y + bounds.size.y * 0.5f};
    const auto point = [&](float x, float y) {
        return Vec2 {center.x + x * scale, center.y + y * scale};
    };
    const auto stroke = [&](float x, float y, float x2, float y2, Vec4 color) {
        ui.line(point(x, y), point(x2, y2), color, 1.6f * scale);
    };
    for (const float side : {-1.0f, 1.0f}) {
        stroke(0, -19, side * 15, -11, uiTheme::ink);
        stroke(side * 15, -11, 0, -3, uiTheme::ink);
        stroke(side * 15, -11, side * 15, 5, uiTheme::ink);
        stroke(side * 15, 5, 0, 13, uiTheme::ink);
        stroke(side * 12, -6, side * 3, 7, uiTheme::brass);
        stroke(side * 21, 8, 0, 19, uiTheme::brass);
        stroke(side * 27, 0, side * 48, 0, uiTheme::rule);
    }
    stroke(0, -3, 0, 13, uiTheme::ink);
}

void drawCampaignName(
    UiContext& ui,
    UiRect bounds,
    std::string_view name,
    Vec4 color,
    float size)
{
    const float width = ui.measureText(name, size).x;
    const float available = std::max(1.0f, bounds.size.x - size * 0.65f);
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
        ui.centeredText(line, text, uiTheme::danger, size);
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

std::optional<TitleAction> TitleScreen::draw(
    UiContext& ui,
    Vec2 viewport,
    const TitleScreenInput& input,
    float uiScale)
{
    if (!open_) {
        return std::nullopt;
    }

    const bool main = page_ == Page::Main;
    float height = 400.0f;
    if (main) height = anySaveExists() ? mainPageHeightWithSlots : mainPageHeight;
    if (page_ == Page::Campaigns) height = 640.0f;
    if (page_ == Page::CampaignRename) height = 306.0f;
    if (page_ == Page::SaveSlots) height = 482.0f;
    if (!std::isfinite(uiScale) || uiScale <= 0.0f) uiScale = 1.0f;
    const float width = main ? 432.0f : 520.0f;
    const UiRect panel = menuKit::centeredPanel(viewport, width * uiScale, height * uiScale);
    // Campaign lists can give up vertical space below the last row. The
    // rename form needs its full field, notice and footer even on short screens.
    const float contentHeight = page_ == Page::Campaigns ? 590.0f :
        (page_ == Page::CampaignRename ? 330.0f : height);
    const float scale = std::min({ uiScale, panel.size.x / width, panel.size.y / contentHeight });
    if (scale <= 0.0f) {
        renameBounds_ = {};
        renameCaret_ = {};
        return std::nullopt;
    }
    ui.rect({{}, viewport}, uiTheme::veil);
    ui.panel(panel);

    const Page previousPage = page_;
    const int previousRow = selectedRow_;
    const bool previousColumn = deleteColumnFocused_;
    std::optional<TitleAction> action;
    switch (page_) {
    case Page::Main:
        action = drawMain(ui, panel, scale, input);
        break;
    case Page::SaveSlots:
        action = drawSaveSlots(ui, panel, scale, input);
        break;
    case Page::SlotDeleteConfirmation:
        action = drawSlotDeleteConfirmation(ui, panel, scale, input);
        break;
    case Page::Campaigns:
        action = drawCampaigns(ui, panel, scale, input);
        break;
    case Page::CampaignRemovalConfirmation:
        action = drawCampaignRemovalConfirmation(ui, panel, scale, input);
        break;
    case Page::CampaignRename:
        action = drawCampaignRename(ui, panel, scale, input);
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
    float scale,
    const TitleScreenInput& input)
{
    const bool showSaveSlots = anySaveExists();
    UiLayoutTree tree(UiLayoutAxis::Vertical,
        {36 * scale, 23 * scale, 36 * scale, 23 * scale}, 0, &ui.frameArena());
    const auto root = tree.root();
    const auto crest = tree.item(root, 42 * scale);
    const auto heading = tree.item(root, 54 * scale);
    const auto subtitle = tree.item(root, 24 * scale);
    tree.spacer(root, 14 * scale);
    const auto headerRule = tree.item(root, 1 * scale);
    tree.spacer(root, 15 * scale);
    const auto addRow = [&]() {
        const auto row = tree.item(root, 44 * scale);
        tree.spacer(root, 5 * scale);
        return row;
    };
    const auto primaryRow = addRow();
    const auto saveSlotsRow = showSaveSlots ? addRow() : UiLayoutNode {};
    const auto makeRow = addRow();
    const auto optionsRow = addRow();
    const auto campaignsRow = addRow();
    tree.flexibleSpacer(root);
    const auto quitDivider = tree.item(root, 1 * scale);
    tree.spacer(root, 9 * scale);
    const auto quitRow = tree.item(root, 41 * scale);
    tree.arrange(panel);

    std::array<UiControlRegion, 6> controls;
    std::size_t controlCount = 0;
    controls[controlCount++] = { MainControl::Play, tree.rect(primaryRow) };
    if (showSaveSlots) {
        controls[controlCount++] = { MainControl::SaveSlots,
                                     tree.rect(saveSlotsRow) };
    }
    controls[controlCount++] = { MainControl::Make, tree.rect(makeRow) };
    controls[controlCount++] = { MainControl::Options, tree.rect(optionsRow) };
    controls[controlCount++] = { MainControl::Campaigns,
                                 tree.rect(campaignsRow) };
    controls[controlCount++] = { MainControl::Quit, tree.rect(quitRow) };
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

    drawCrateMark(ui, tree.rect(crest), scale);
    ui.centeredHeading(tree.rect(heading), "Sokoban 3D", uiTheme::ink, 44.0f * scale);
    if (activeCampaign_)
        drawCampaignName(ui, tree.rect(subtitle), campaigns_[*activeCampaign_].name,
                         uiTheme::mutedInk, 19.0f * scale);
    ui.divider(tree.rect(headerRule));

    const auto menuRow = [&](MainControl control, UiLayoutNode node, std::string_view label,
                             bool opensPage = false) {
        menuKit::drawMenuRow(ui, tree.rect(node), label, focus_ == control,
            interaction.hovered == control, control == MainControl::Quit, opensPage, scale);
        return interaction.activated == control;
    };
    std::optional<TitleAction> action;
    const bool hasSave = activeSlotHasSave();
    if (menuRow(
            MainControl::Play,
            primaryRow,
            hasSave ? tr(ShellText::TitleContinue)
                    : tr(ShellText::TitleNewGame),
            !showSaveSlots)) {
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
    TextBuffer<96> saveSlotText;
    const std::string_view saveSlotLabel = saveSlotText.format(
        ShellText::TitleSaveSlot, { { "slot", activeSlot_ + 1 } });
    if (showSaveSlots &&
        menuRow(MainControl::SaveSlots, saveSlotsRow, saveSlotLabel, true)) {
        setPage(Page::SaveSlots);
    }
    if (menuRow(MainControl::Make, makeRow, tr(ShellText::TitleMaker), true)) {
        action = title::OpenMaker {};
    }
    if (menuRow(
            MainControl::Options, optionsRow, tr(ShellText::Options), true)) {
        action = title::OpenOptions {};
    }
    if (menuRow(
            MainControl::Campaigns,
            campaignsRow,
            tr(ShellText::TitleCampaigns),
            true)) {
        setPage(Page::Campaigns);
    }
    ui.divider(tree.rect(quitDivider));
    if (menuRow(MainControl::Quit, quitRow, tr(ShellText::TitleQuitGame))) {
        action = title::Quit {};
    }
    return action;
}

std::optional<TitleAction> TitleScreen::drawCampaigns(
    UiContext& ui,
    UiRect panel,
    float scale,
    const TitleScreenInput& input)
{
    const std::size_t first = campaignPage_ * campaignsPerPage;
    const std::size_t count =
        std::min(campaignsPerPage, campaigns_.size() - first);
    menuKit::MenuPage page(18.0f, true, scale, &ui.frameArena());
    auto& tree = page.tree;
    const auto root = tree.root();
    std::array<UiLayoutNode, campaignsPerPage> items {};
    std::array<UiLayoutNode, campaignsPerPage> renameItems {};
    std::array<UiLayoutNode, campaignsPerPage> removeItems {};
    const float actionWidth = std::min(90.0f * scale,
        std::max(0.0f, panel.size.x - 84.0f * scale) * 0.22f);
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
            tree.row(root, UiLayoutSize::fixed(44.0f * scale), 10.0f * scale);
        previous = tree.item(pager, UiLayoutSize::fill(), UiLayoutSize::fill());
        next = tree.item(pager, UiLayoutSize::fill(), UiLayoutSize::fill());
    }
    tree.flexibleSpacer(root);
    tree.spacer(root, 8.0f * scale);
    const auto back = tree.item(root, 46.0f * scale);
    tree.arrange(panel);
    page.drawHeader(
        ui,
        tr(ShellText::TitleCampaigns),
        36.0f * scale,
        tr(ShellText::CampaignsInstalledHere));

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
        const bool active = activeCampaign_ == index;
        const auto tone = active ? ButtonTone::Accent : ButtonTone::Normal;
        const bool chosen = uiControls::button(
            ui,
            interaction,
            campaignRowId(index),
            bounds,
            {},
            tone, scale);
        UiRect nameBounds = bounds;
        if (active) {
            uiControls::selectionRule(ui, bounds, uiTheme::onAccent, scale);
            nameBounds.position.x += 10.0f * scale;
            nameBounds.size.x -= 20.0f * scale;
        }
        drawCampaignName(
            ui,
            nameBounds,
            campaign.name,
            uiControls::buttonInk(tone, focus_ == campaignRowId(index)),
            24.0f * scale);
        if (chosen) action = title::SelectCampaign { campaign.id };
        const auto renameBounds = tree.rect(renameItems[i]);
        const bool rename = uiControls::button(ui, interaction,
            campaignRowId(index) + renameOffset, renameBounds, {}, ButtonTone::Normal, scale);
        drawCampaignName(
            ui,
            renameBounds,
            tr(CommonText::Rename),
            uiControls::buttonInk(
                ButtonTone::Normal,
                focus_ == campaignRowId(index) + renameOffset),
            19.0f * scale);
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
                removeBounds, {}, ButtonTone::Danger, scale);
            drawCampaignName(
                ui,
                removeBounds,
                restore ? tr(CommonText::Restore) : tr(CommonText::Delete),
                uiControls::buttonInk(
                    ButtonTone::Danger,
                    focus_ == campaignRowId(index) + removeOffset),
                19.0f * scale);
            if (remove) {
                pendingCampaignId_ = campaign.id;
                setPage(Page::CampaignRemovalConfirmation);
                return std::nullopt;
            }
        }
    }
    if (!campaignError_.empty() || campaigns_.empty()) {
        drawCampaignNotice(
            ui,
            tree.rect(notice),
            campaignError_.empty() ? tr(ShellText::CampaignsNoneInstalled)
                                   : std::string_view(campaignError_),
            scale);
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
        if (pageButton(
                PreviousPage, previous, tr(CommonText::Previous), first > 0)) {
            --campaignPage_;
            focus_ = campaignRowId(campaignPage_ * campaignsPerPage);
            sounds_.push(UiSound::Navigate);
        } else if (pageButton(
                       NextPage,
                       next,
                       tr(CommonText::Next),
                       first + count < campaigns_.size())) {
            ++campaignPage_;
            focus_ = campaignRowId(campaignPage_ * campaignsPerPage);
            sounds_.push(UiSound::Navigate);
        }
    }
    if (uiControls::button(
            ui,
            interaction,
            BackToTitle,
            tree.rect(back),
            tr(CommonText::Back),
            ButtonTone::Normal,
            scale))
        setPage(Page::Main);
    return action;
}

std::optional<TitleAction> TitleScreen::drawCampaignRemovalConfirmation(
    UiContext& ui,
    UiRect panel,
    float scale,
    const TitleScreenInput& input)
{
    const auto campaign = std::ranges::find(campaigns_, pendingCampaignId_, &TitleCampaignInfo::id);
    if (campaign == campaigns_.end() || !campaign->canRemove) {
        setPage(Page::Campaigns);
        return std::nullopt;
    }
    const bool restore = campaign->id == CampaignLibrary::defaultId;
    menuKit::MenuPage page(20.0f, true, scale, &ui.frameArena());
    auto& tree = page.tree;
    const auto message = tree.item(tree.root(), UiLayoutSize::fill(), UiLayoutSize::fill());
    const auto cancel = tree.item(tree.root(), 52.0f * scale);
    tree.spacer(tree.root(), 10.0f * scale);
    const auto confirm = tree.item(tree.root(), 52.0f * scale);
    tree.arrange(panel);

    page.drawHeader(
        ui,
        restore ? tr(ShellText::CampaignRestoreQuestion)
                : tr(ShellText::CampaignDeleteQuestion),
        36.0f * scale);
    drawCampaignName(ui, tree.rect(page.subtitle), campaign->name,
        uiTheme::mutedInk, 21.0f * scale);
    const auto bounds = tree.rect(message);
    const auto detail = restore ? tr(ShellText::CampaignRestoreBody)
                                : tr(ShellText::CampaignDeleteBody);
    const auto& lines = ui.wrapText(detail, bounds.size.x, 20.0f * scale);
    auto line = bounds;
    line.size.y = std::min(26.0f * scale,
        bounds.size.y / static_cast<float>(std::max<std::size_t>(lines.size(), 1)));
    ui.pushClip(bounds);
    for (const auto& text : lines) {
        ui.centeredText(line, text, uiTheme::ink, line.size.y * (20.0f / 26.0f));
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
    if (uiControls::button(
            ui,
            interaction,
            cancelId,
            tree.rect(cancel),
            tr(CommonText::Cancel),
            ButtonTone::Normal,
            scale)) {
        setPage(Page::Campaigns);
    } else if (uiControls::button(
                   ui,
                   interaction,
                   confirmId,
                   tree.rect(confirm),
                   restore ? tr(ShellText::CampaignRestoreShipped)
                           : tr(ShellText::CampaignDelete),
                   ButtonTone::Danger,
                   scale)) {
        const title::RemoveCampaign action { campaign->id };
        setPage(Page::Campaigns);
        return action;
    }
    return std::nullopt;
}

std::optional<TitleAction> TitleScreen::drawCampaignRename(
    UiContext& ui, UiRect panel, float scale, const TitleScreenInput& input)
{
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
    page.drawHeader(ui, tr(ShellText::CampaignRename), 36.0f * scale);
    renameBounds_ = tree.rect(field);
    renameTextSize_ = 20.0f * scale;
    if (const auto press = ui.mousePressPosition(); press && !renamePressHandled_)
        handleTextPress(ui, *press, false);
    const auto name = renameField_.draw(
        ui,
        "TitleCampaignRenameField",
        renameBounds_,
        renameEdit_,
        { .focused = renameFocused_,
          .pressAlreadyHandled = std::exchange(renamePressHandled_, false),
          .placeholder = tr(ShellText::CampaignNamePlaceholder),
          .textSize = renameTextSize_ });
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

    const bool saveClicked = uiControls::button(
        ui,
        interaction,
        SaveName,
        tree.rect(save),
        tr(CommonText::Save),
        ButtonTone::Accent,
        scale);
    if (uiControls::button(
            ui,
            interaction,
            CancelRename,
            tree.rect(cancel),
            tr(CommonText::Cancel),
            ButtonTone::Normal,
            scale)) {
        setPage(Page::Campaigns);
    } else if (std::exchange(renameSubmit_, false) || saveClicked) {
        return title::RenameCampaign { pendingCampaignId_, renameEdit_.text() };
    }
    return std::nullopt;
}

std::optional<TitleAction> TitleScreen::drawSaveSlots(
    UiContext& ui,
    UiRect panel,
    float scale,
    const TitleScreenInput& input)
{
    menuKit::RowList rows;
    for (std::size_t i = 0; i < saveSlots_.size(); ++i) {
        (void)rows.add(); // slot rows share their vector index
    }
    const int backRowIndex = rows.add();
    navigate(rows, input);

    menuKit::MenuPage page(16.0f, true, scale, &ui.frameArena());
    UiLayoutTree& tree = page.tree;
    FrameArray<UiLayoutNode> slotRows(ui.frameArena(), saveSlots_.size());
    slotRows.reserve(saveSlots_.size());
    for (std::size_t i = 0; i < saveSlots_.size(); ++i) {
        slotRows.push_back(tree.item(tree.root(), 54.0f * scale));
        tree.spacer(tree.root(), 7.0f * scale);
    }
    const UiLayoutNode notice = tree.item(tree.root(), 48.0f * scale);
    tree.flexibleSpacer(tree.root());
    const UiLayoutNode backRow = tree.item(tree.root(), 44.0f * scale);
    tree.arrange(panel);

    page.drawHeader(
        ui,
        slotPickForNewGame_ ? tr(ShellText::SlotsChoose)
                            : tr(ShellText::SlotsTitle),
        38.0f * scale);
    drawCampaignName(
        ui,
        tree.rect(page.subtitle),
        activeCampaign_ ? std::string_view(campaigns_[*activeCampaign_].name)
                        : tr(ShellText::SlotsLocalProgress),
        uiTheme::mutedInk,
        17.0f * scale);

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

        const float deleteWidth = std::min(88.0f * scale, row.size.x * 0.24f);
        const float deleteGap = 8.0f * scale;
        UiRect slotRect = row;
        if (deletable) {
            slotRect.size.x -= deleteWidth + deleteGap;
        }

        TextBuffer<64> slotText;
        const std::string_view slotLabel =
            slotText.format(ShellText::SlotNumber, { { "slot", i + 1 } });
        if (uiControls::button(
                ui,
                slotRect,
                {},
                {
                    .tone = active ? ButtonTone::Accent : ButtonTone::Normal,
                    .focused = slotFocused,
                    .activate = input.confirm && slotFocused,
                    .enabled = loadable,
                    .contentScale = scale,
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
                tr(CommonText::Delete),
                {
                    .tone = ButtonTone::Danger,
                    .focused = deleteFocused,
                    .activate = input.confirm && deleteFocused,
                    .contentScale = scale,
                })) {
            pendingDeleteSlot_ = static_cast<int>(i);
            setPage(Page::SlotDeleteConfirmation);
            pendingDeleteSlot_ = static_cast<int>(i);
        }

        TextBuffer<128> statusText;
        TextBuffer<160> activeStatusText;
        std::string_view status;
        if (slot.state == SaveSlotState::Empty) {
            status = tr(ShellText::SlotEmpty);
        } else if (slot.state == SaveSlotState::Recoverable) {
            status = tr(ShellText::SlotBackupAvailable);
        } else if (slot.state == SaveSlotState::Corrupt) {
            status = tr(ShellText::SlotCorrupt);
        } else if (slot.state == SaveSlotState::Unavailable) {
            status = tr(ShellText::SlotUnavailable);
        } else if (slot.completed) {
            status = tr(ShellText::SlotCompleted);
        } else {
            if (slot.completedPuzzles > 0) {
                status = statusText.count(
                    ShellText::SlotPuzzlesSolved, slot.completedPuzzles);
            } else {
                status = tr(ShellText::SlotOverworld);
            }
        }
        if (active && !slotPickForNewGame_) {
            status = activeStatusText.format(
                ShellText::SlotActive, { { "status", status } });
        }
        const Vec4 ink = uiControls::buttonInk(
            active ? ButtonTone::Accent : ButtonTone::Normal, slotFocused, loadable);
        if (active && !slotPickForNewGame_)
            uiControls::selectionRule(ui, slotRect, ink, scale);
        UiRect titleLine = slotRect;
        titleLine.size.y *= 0.56f;
        drawCampaignName(ui, titleLine, slotLabel, ink, 23.0f * scale);
        UiRect statusLine = slotRect;
        statusLine.position.y += titleLine.size.y;
        statusLine.size.y -= titleLine.size.y;
        drawCampaignName(ui, statusLine, status, ink, 16.0f * scale);
    }

    const bool hasError = !saveSlotError_.empty();
    if (hasError) {
        drawCampaignNotice(ui, tree.rect(notice), saveSlotError_, scale);
    } else {
        drawCampaignName(
            ui,
            tree.rect(notice),
            slotPickForNewGame_ ? tr(ShellText::SlotsChooseForCampaign)
                                : tr(ShellText::SlotsPressRightToDelete),
            uiTheme::mutedInk,
            16.0f * scale);
    }

    const bool backFocused = selectedRow_ == backRowIndex;
    if (uiControls::button(
            ui,
            tree.rect(backRow),
            tr(CommonText::Back),
            {
                .focused = backFocused,
                .activate = input.confirm && backFocused,
                .contentScale = scale,
            })) {
        slotPickForNewGame_ = false;
        setPage(Page::Main);
    }
    return action;
}

std::optional<TitleAction> TitleScreen::drawSlotDeleteConfirmation(
    UiContext& ui,
    UiRect panel,
    float scale,
    const TitleScreenInput& input)
{
    menuKit::RowList rows;
    const int cancelRowIndex = rows.add();
    const int confirmRowIndex = rows.add();
    navigate(rows, input);

    menuKit::MenuPage page(16.0f, true, scale, &ui.frameArena());
    UiLayoutTree& tree = page.tree;
    const UiLayoutNode message = tree.item(tree.root(), 35.0f * scale);
    const UiLayoutNode detail = tree.item(tree.root(), 28.0f * scale);
    tree.flexibleSpacer(tree.root());
    const UiLayoutNode cancelRow = tree.item(tree.root(), 46.0f * scale);
    tree.spacer(tree.root(), 6.0f * scale);
    const UiLayoutNode confirmRow = tree.item(tree.root(), 46.0f * scale);
    tree.arrange(panel);

    TextBuffer<96> headingText;
    const std::string_view heading = headingText.format(
        ShellText::SlotDeleteQuestion, { { "slot", pendingDeleteSlot_ + 1 } });
    page.drawHeader(ui, heading, 38.0f * scale);
    if (activeCampaign_)
        drawCampaignName(
            ui,
            tree.rect(page.subtitle),
            campaigns_[*activeCampaign_].name,
            uiTheme::mutedInk,
            17.0f * scale);
    drawCampaignName(
        ui,
        tree.rect(message),
        tr(ShellText::SlotEraseProgress),
        uiTheme::ink,
        22.0f * scale);
    drawCampaignName(
        ui,
        tree.rect(detail),
        tr(ShellText::SlotEraseWarning),
        uiTheme::danger,
        18.0f * scale);

    std::optional<TitleAction> action;
    const bool cancelFocused = selectedRow_ == cancelRowIndex;
    if (uiControls::button(
            ui,
            tree.rect(cancelRow),
            tr(CommonText::Cancel),
            {
                .focused = cancelFocused,
                .activate = input.confirm && cancelFocused,
                .contentScale = scale,
            })) {
        setPage(Page::SaveSlots);
    }
    const bool confirmFocused = selectedRow_ == confirmRowIndex;
    if (uiControls::button(
            ui,
            tree.rect(confirmRow),
            tr(ShellText::SlotDeleteSave),
            {
                .tone = ButtonTone::Danger,
                .focused = confirmFocused,
                .activate = input.confirm && confirmFocused,
                .contentScale = scale,
            })) {
        action = title::DeleteSlot { pendingDeleteSlot_ };
        setPage(Page::SaveSlots);
    }
    return action;
}

} // namespace sokoban
