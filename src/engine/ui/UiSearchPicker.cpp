#include "engine/ui/UiSearchPicker.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/FrameArray.hpp"
#include "engine/Lookup.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/ui/MenuKit.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <utility>

namespace sokoban {
namespace {

constexpr UiControlId cancelId = 1;
constexpr UiControlId submitId = 2;
constexpr UiControlId secondaryId = 3;
constexpr UiControlId firstTabId = 4;
constexpr UiControlId filterId = 6;
constexpr UiControlId firstRowId = 7;
constexpr UiControlId controlsPerRow = 3;
constexpr float rowHeight = 36.0f;
constexpr float rowPitch = 41.0f;
constexpr float rowActionWidth = 64.0f;
constexpr float rowActionGap = 6.0f;
constexpr float rowActionEndInset = 5.0f;
using Tone = uiControls::ButtonTone;

// What a row can be asked to do. The first is the row itself, and the others
// are buttons at its end.
enum class RowColumn : uint8_t { Choice, Rename, Delete };

constexpr UiControlId rowControl(
    std::size_t row,
    RowColumn column = RowColumn::Choice)
{
    return firstRowId + row * controlsPerRow + static_cast<UiControlId>(column);
}

constexpr std::size_t controlRow(UiControlId id)
{
    return static_cast<std::size_t>((id - firstRowId) / controlsPerRow);
}

constexpr RowColumn controlColumn(UiControlId id)
{
    return static_cast<RowColumn>((id - firstRowId) % controlsPerRow);
}

constexpr bool isRow(UiControlId id)
{
    return id >= firstRowId;
}

constexpr bool isTab(UiControlId id)
{
    return id >= firstTabId && id < filterId;
}

} // namespace

// One frame of the picker: where its parts go, and the rows that match the
// search.
struct UiSearchPicker::Frame {
    UiContext& ui;
    const UiDialogLayout& layout;
    const UiSearchPickerOptions& options;
    const UiSearchPickerInput& input;
    float scale = layout.scale;

    bool tabbed = !options.tabs.front().empty();
    bool hasFilter = !options.filterLabel.empty();
    bool filtered = !options.filterSummary.empty();
    bool hasSecondary = !options.secondaryLabel.empty();

    std::array<UiRect, 2> tabs;
    UiRect description;
    UiRect search;
    UiRect filter;
    UiRect summary;
    UiRect list;
    UiRect error;
    UiRect submit;
    UiRect cancel;
    UiRect secondary;

    // The detach action comes first when it is offered. It has no label.
    ArenaArray<UiSearchPickerEntry> matches;
    bool showsEmptyChoice = false;
    // The rows in view.
    std::size_t firstVisible = 0;
    std::size_t endVisible = 0;

    UiInteraction interaction;

    void place()
    {
        const float width = layout.content.size.x;
        const Vec2 step { 6.0f * scale, 0.0f };
        Vec2 top = layout.content.position;
        if (tabbed) {
            const float tabWidth = (width - step.x) / 2.0f;
            tabs[0] = { top, { tabWidth, 32.0f * scale } };
            tabs[1] = { top + Vec2 { tabWidth, 0.0f } + step, tabs[0].size };
            top.y += 40.0f * scale;
        }
        if (!options.description.empty()) {
            description = { top, { width, 22.0f * scale } };
            top.y += 24.0f * scale;
        }
        search = { top, { width, 36.0f * scale } };
        if (hasFilter) {
            const float filterWidth = std::min(140.0f * scale, width * 0.42f);
            search.size.x -= filterWidth + 8.0f * scale;
            filter = { top + Vec2 { search.size.x + 8.0f * scale, 0.0f }, { filterWidth, search.size.y } };
        }
        top.y += 48.0f * scale;
        if (filtered || options.drawToggle) {
            summary = { top - Vec2 { 0.0f, 5.0f * scale }, { width, 22.0f * scale } };
            top.y += 24.0f * scale;
        }
        const float bottom = layout.content.position.y + layout.content.size.y -
            (options.error.empty() ? 0.0f : 42.0f * scale);
        list = { top, { width - 14.0f * scale, std::max(0.0f, bottom - top.y) } };
        error = { { top.x, bottom + 11.0f * scale }, { width, 38.0f * scale } };

        const float footer = hasSecondary ? std::min(1.0f, width / (392.0f * scale)) : 1.0f;
        submit = layout.footerButton(126.0f * footer);
        cancel = layout.footerButton(96.0f * footer, 136.0f * footer);
        secondary = layout.footerButton(150.0f * footer, 242.0f * footer);
    }

    void findMatches(std::string_view query, std::size_t tab)
    {
        matches = ArenaArray<UiSearchPickerEntry>(
            ui.frameArena(), options.entries.size() + options.choices.size() + 1);
        showsEmptyChoice = !filtered && !options.emptyChoiceLabel.empty() &&
            query.find_first_not_of(" \t") == std::string_view::npos;
        if (showsEmptyChoice) matches.push_back({});
        if (tabbed || !options.entries.empty()) {
            for (const auto& entry : options.entries) {
                if ((!tabbed || entry.tab == tab) && matchesSearchTerms(entry.label, query)) matches.push_back(entry);
            }
        } else {
            for (const auto& choice : options.choices) {
                if (matchesSearchTerms(choice, query)) matches.push_back({ .label = choice });
            }
        }
    }

    // A checklist can be applied with nothing in view.
    [[nodiscard]] bool canSubmit() const { return !matches.empty() || options.drawToggle; }

    [[nodiscard]] bool hasColumn(std::size_t row, RowColumn column) const
    {
        const auto& entry = matches[row];
        switch (column) {
        case RowColumn::Choice: break;
        case RowColumn::Rename: return !entry.label.empty() && !options.rowRenameLabel.empty();
        case RowColumn::Delete: return !entry.label.empty() && !options.rowDeleteLabel.empty() && entry.canDelete;
        }
        return true;
    }

    [[nodiscard]] UiRect rowBounds(std::size_t row, const UiScroll& scroll) const
    {
        const float top = static_cast<float>(row) * rowPitch - scroll.offset();
        return { list.position + Vec2 { 0.0f, top * scale }, { list.size.x, rowHeight * scale } };
    }

    [[nodiscard]] UiRect actionBounds(UiRect bounds, std::size_t row, RowColumn column) const
    {
        const bool beforeDelete = column == RowColumn::Rename && hasColumn(row, RowColumn::Delete);
        const float fromRight =
            rowActionEndInset + rowActionWidth + (beforeDelete ? rowActionWidth + rowActionGap : 0.0f);
        return { bounds.position + Vec2 { bounds.size.x - fromRight * scale, 4.0f * scale },
                 { rowActionWidth * scale, (rowHeight - 8.0f) * scale } };
    }

    // The keyboard walks tabs, filter, results and footer, including results
    // that are out of view.
    [[nodiscard]] std::size_t tabCount() const { return tabbed ? tabs.size() : 0; }
    [[nodiscard]] std::size_t firstResult() const { return tabCount() + hasFilter; }
    [[nodiscard]] std::size_t firstFooter() const { return firstResult() + matches.size(); }
    [[nodiscard]] std::size_t controlCount() const { return firstFooter() + 1 + canSubmit() + hasSecondary; }

    [[nodiscard]] std::size_t positionOf(UiControlId id) const
    {
        if (isRow(id)) return firstResult() + controlRow(id);
        if (isTab(id)) return static_cast<std::size_t>(id - firstTabId);
        if (id == filterId) return tabCount();
        if (id == secondaryId) return controlCount() - 1;
        return firstFooter() + (id == submitId);
    }

    // A row keeps to `column` when it has one there.
    [[nodiscard]] UiControlId controlAt(std::size_t position, RowColumn column) const
    {
        if (position < tabCount()) return firstTabId + position;
        if (position < firstResult()) return filterId;
        if (position < firstFooter()) {
            const std::size_t row = position - firstResult();
            return rowControl(row, hasColumn(row, column) ? column : RowColumn::Choice);
        }
        if (position == firstFooter()) return cancelId;
        return hasSecondary && position + 1 == controlCount() ? secondaryId : submitId;
    }
};

void UiSearchPicker::open(std::string_view initialChoice)
{
    *this = UiSearchPicker {};
    initialChoice_ = initialChoice;
    focusSearch();
}

void UiSearchPicker::resume(std::string_view initialChoice)
{
    initialChoice_ = initialChoice;
    lastClickedChoice_.clear();
    resumed_ = true;
    focusSearch();
    search_.edit().selectAll();
}

void UiSearchPicker::resetResults()
{
    lastClickedChoice_.clear();
    selection_ = 0;
    focus_ = 0;
    scroll_ = {};
}

void UiSearchPicker::focusSearch()
{
    search_.focus();
    focus_ = 0;
}

bool UiSearchPicker::handleSearchPress(
    UiContext& ui,
    Vec2 position,
    bool extendSelection)
{
    const bool taken = search_.handlePress(ui, position, extendSelection);
    if (search_.focused()) focus_ = 0;
    return taken;
}

// Shows the tab of the choice in use, or one that has any choices.
void UiSearchPicker::chooseFirstTab(const UiSearchPickerOptions& options, std::string_view initial)
{
    if (options.entries.empty()) return;
    if (const auto* entry = findIn(options.entries, initial, &UiSearchPickerEntry::label)) {
        tab_ = entry->tab;
    } else if (!contains(options.entries, tab_, &UiSearchPickerEntry::tab)) {
        tab_ = options.entries.front().tab;
    }
}

void UiSearchPicker::updateSelection(Frame& frame, std::string_view initial)
{
    const std::string& query = search_.text();
    if (lastQuery_ != query) {
        lastQuery_ = query;
        resetResults();
        if (frame.input.interactive) frame.ui.cancelPointerInteraction();
    }
    const auto& matches = frame.matches;
    if (std::exchange(initializeSelection_, false) && !initial.empty()) {
        const auto selected = std::ranges::find(matches, initial, &UiSearchPickerEntry::label);
        if (selected != matches.end()) selection_ = static_cast<std::size_t>(selected - matches.begin());
    }
    // Clearing a search or a filter can bring back the detach action.
    // Prefer a real result until the user explicitly selects that action.
    if (frame.showsEmptyChoice && !frame.options.selectEmptyChoiceInitially && focus_ == 0 &&
        selection_ == 0 && matches.size() > 1) {
        selection_ = 1;
    }
    const bool resumed = std::exchange(resumed_, false);
    if (resumed && !initial.empty()) {
        const auto selected = std::ranges::find(matches, initial, &UiSearchPickerEntry::label);
        if (selected != matches.end()) selection_ = static_cast<std::size_t>(selected - matches.begin());
    }
    selection_ = matches.empty() ? 0 : std::min(selection_, matches.size() - 1);
    // A row that has the focus is not scrolled to.
    if (resumed && !matches.empty()) focus_ = rowControl(selection_);
}

void UiSearchPicker::revealSelection()
{
    const float top = static_cast<float>(selection_) * rowPitch;
    scroll_.reveal(top, top + rowHeight);
}

// Moves the focus with the keyboard, and scrolls the list. Returns what is
// left for the controls to handle.
UiNavigation UiSearchPicker::navigate(Frame& frame)
{
    const auto& input = frame.input;
    const bool hasMatches = !frame.matches.empty();
    UiNavigation navigation = input.navigation;
    int actionStep = input.rowActionStep;
    if (frame.ui.mousePressPosition() || !search_.edit().composition().text.empty()) {
        navigation = {};
        actionStep = 0;
    }
    if (input.interactive &&
        (frame.canSubmit() || frame.tabbed || frame.hasSecondary || frame.hasFilter)) {
        if (focus_ == 0 || focus_ >= rowControl(frame.matches.size())) {
            focus_ = hasMatches ? rowControl(selection_) : frame.tabbed ? firstTabId + tab_ : cancelId;
            if (hasMatches) revealSelection();
        }
        scroll_.scrollWheel(frame.ui, frame.list, input.wheelY, input.wheelPosition);
        const auto previousFocus = focus_;
        if (actionStep != 0 && frame.tabbed && isTab(focus_)) {
            focus_ = actionStep > 0 ? firstTabId + 1 : firstTabId;
        } else if (actionStep != 0 && isRow(focus_)) {
            const auto row = controlRow(focus_);
            const int step = actionStep > 0 ? 1 : -1;
            int column = static_cast<int>(controlColumn(focus_)) + step;
            const auto exists = [&] { return column >= 0 && column < static_cast<int>(controlsPerRow); };
            while (exists() && !frame.hasColumn(row, static_cast<RowColumn>(column))) column += step;
            if (exists()) focus_ = rowControl(row, static_cast<RowColumn>(column));
        } else if (navigation.previous != navigation.next) {
            const std::size_t count = frame.controlCount();
            focus_ = frame.controlAt(
                (frame.positionOf(focus_) + (navigation.next ? 1 : count - 1)) % count,
                isRow(focus_) ? controlColumn(focus_) : RowColumn::Choice);
        }
        if ((focus_ != previousFocus || navigation.activate) && isRow(focus_)) {
            selection_ = controlRow(focus_);
            revealSelection();
        }
        scroll_.drawScrollbar(frame.ui, frame.options.scope,
            { frame.list.position + Vec2 { frame.list.size.x + 6.0f * frame.scale, 0.0f },
                { 8.0f * frame.scale, frame.list.size.y } });
        navigation.previous = navigation.next = false;
    }
    // Enter on a missed search must not dismiss the checklist and lose edits.
    if (!hasMatches && !frame.tabbed && search_.focused() &&
        (!frame.options.drawToggle || focus_ == cancelId)) {
        navigation.activate = false;
    }
    return navigation;
}

void UiSearchPicker::resolveControls(Frame& frame, UiNavigation navigation)
{
    UiContext& ui = frame.ui;
    FrameArray<UiControlRegion> regions(
        ui.frameArena(), (frame.endVisible - frame.firstVisible) * controlsPerRow + 6);
    if (frame.tabbed) {
        for (std::size_t tab = 0; tab < frame.tabs.size(); ++tab)
            regions.push_back({ firstTabId + tab, frame.tabs[tab] });
    }
    if (frame.hasFilter) regions.push_back({ filterId, frame.filter });
    ui.pushClip(frame.list);
    for (std::size_t row = frame.firstVisible; row < frame.endVisible; ++row) {
        const UiRect bounds = frame.rowBounds(row, scroll_);
        regions.push_back({ rowControl(row), ui.visibleRect(bounds) });
        for (const auto column : { RowColumn::Rename, RowColumn::Delete }) {
            if (frame.hasColumn(row, column))
                regions.push_back({ rowControl(row, column), ui.visibleRect(frame.actionBounds(bounds, row, column)) });
        }
    }
    ui.popClip();
    regions.push_back({ cancelId, frame.cancel });
    regions.push_back({ submitId, frame.submit, frame.canSubmit() });
    if (frame.hasSecondary) regions.push_back({ secondaryId, frame.secondary });
    const auto& interaction = frame.interaction =
        ui.resolveControls(frame.options.scope, regions, focus_, navigation);
    // A pointer scroll alone must not change the chosen row.
    if (frame.matches.empty() || interaction.pressed != 0 || interaction.activated != 0) focus_ = interaction.focused;
    if (isRow(interaction.activated)) selection_ = controlRow(interaction.activated);
}

// SDL can count clicks on adjacent rows as a double-click. Only a pair of
// completed clicks on the same choice should submit it.
bool UiSearchPicker::doubleClickedChoice(const Frame& frame)
{
    if (!frame.ui.mouseReleasePosition()) return false;
    const UiControlId activated = frame.interaction.activated;
    if (!isRow(activated) || controlColumn(activated) != RowColumn::Choice) {
        lastClickedChoice_.clear();
        return false;
    }
    const auto& choice = frame.matches[selection_];
    const auto key = choice.key.empty() ? choice.label : choice.key;
    const bool again = !key.empty() && lastClickedChoice_ == key;
    lastClickedChoice_ = key;
    return again && frame.input.doubleClick;
}

void UiSearchPicker::drawRow(const Frame& frame, std::size_t row) const
{
    UiContext& ui = frame.ui;
    const auto& options = frame.options;
    const float scale = frame.scale;
    const auto& entry = frame.matches[row];
    const UiRect bounds = frame.rowBounds(row, scroll_);
    const auto id = rowControl(row);
    if (options.drawToggle) {
        options.drawToggle(entry, bounds, frame.interaction.focused == id, frame.interaction.activated == id);
        return;
    }
    const auto face = uiControls::drawButtonSurface(ui, frame.interaction, id, bounds,
        { .selected = row == selection_, .choice = true, .quiet = true }, scale);
    // The choice in use has a mark, and room for it on every row.
    const bool marked = !options.currentChoice.empty();
    if (marked && entry.label == options.currentChoice) {
        uiControls::latticeMark(ui, bounds.position + Vec2 { 16.0f * scale, bounds.size.y * 0.5f },
            10.0f * scale, uiTheme::accent);
    }
    const Vec2 labelPosition = bounds.position + Vec2 { marked ? 27.0f : 12.0f, 6.0f } * scale;
    float labelRight = bounds.position.x + bounds.size.x;
    for (const auto column : { RowColumn::Rename, RowColumn::Delete }) {
        if (!frame.hasColumn(row, column)) continue;
        const UiRect action = frame.actionBounds(bounds, row, column);
        const bool rename = column == RowColumn::Rename;
        (void)uiControls::button(ui, frame.interaction, rowControl(row, column), action,
            rename ? options.rowRenameLabel : options.rowDeleteLabel,
            rename ? Tone::Normal : Tone::Danger, 0.625f * scale);
        labelRight = std::min(labelRight, action.position.x - rowActionGap * scale);
    }
    ui.pushClip({ { labelPosition.x, bounds.position.y },
        { std::max(0.0f, labelRight - labelPosition.x), bounds.size.y } });
    ui.text(labelPosition, entry.label.empty() ? options.emptyChoiceLabel : entry.label, uiTheme::ink, 17.0f * scale);
    if (!entry.note.empty()) {
        Vec4 ink = uiTheme::mutedInk;
        ink.w *= 0.7f;
        ui.text({ labelPosition.x, bounds.position.y + 23.0f * scale }, entry.note, ink, 9.5f * scale);
    }
    ui.popClip();
}

void UiSearchPicker::drawControls(const Frame& frame) const
{
    UiContext& ui = frame.ui;
    const auto& options = frame.options;
    const float scale = frame.scale;
    if (frame.tabbed) {
        for (std::size_t tab = 0; tab < frame.tabs.size(); ++tab) {
            const auto face = uiControls::drawButtonSurface(ui, frame.interaction, firstTabId + tab,
                frame.tabs[tab], { .selected = tab == tab_, .choice = true }, scale);
            const auto bounds = uiControls::buttonLabelBounds(frame.tabs[tab], scale);
            ui.centeredText(bounds, options.tabs[tab], face.ink,
                menuKit::fittedTextSize(ui, options.tabs[tab], 19.0f * scale, bounds.size.x));
        }
    }
    if (frame.hasFilter) {
        (void)uiControls::button(ui, frame.interaction, filterId, frame.filter, options.filterLabel,
            frame.filtered ? Tone::Accent : Tone::Normal, 0.72f * scale);
    }
    ui.pushClip(frame.list);
    if (!frame.matches.empty()) {
        ui.paperRect(frame.list, uiTheme::field, UiPaper::Inset, scale);
    } else if (options.error.empty()) {
        ui.text(frame.list.position,
            search_.text().empty() && !frame.filtered ? options.emptyMessage : options.noMatchesMessage,
            uiTheme::mutedInk, 16.0f * scale);
    }
    for (std::size_t row = frame.firstVisible; row < frame.endVisible; ++row) drawRow(frame, row);
    ui.popClip();
    if (!options.error.empty()) {
        const float size = 15.0f * scale;
        const auto& lines = ui.wrapText(options.error, frame.error.size.x, size);
        ui.pushClip(frame.error);
        for (std::size_t line = 0; line < std::min<std::size_t>(2, lines.size()); ++line) {
            ui.text(frame.error.position + Vec2 { 0.0f, static_cast<float>(line) * size * 1.25f }, lines[line],
                uiTheme::danger, size);
        }
        ui.popClip();
    }
    const auto footerButton = [&](UiControlId id, UiRect bounds, std::string_view label, Tone tone, bool enabled) {
        (void)uiControls::button(ui, frame.interaction, id, bounds, label, tone, 0.76f * scale, enabled);
    };
    footerButton(cancelId, frame.cancel, tr(CommonText::Cancel), Tone::Normal, true);
    footerButton(submitId, frame.submit, options.submitLabel, Tone::Accent, frame.canSubmit());
    if (frame.hasSecondary) footerButton(secondaryId, frame.secondary, options.secondaryLabel, Tone::Normal, true);
}

UiSearchPickerResult UiSearchPicker::activate(const Frame& frame, bool doubleClicked)
{
    using Command = UiSearchPickerResult::Command;
    const UiControlId activated = frame.interaction.activated;
    if (isTab(activated)) {
        tab_ = static_cast<std::size_t>(activated - firstTabId);
        // The tabs of a checklist are choices about the whole list.
        if (frame.options.drawToggle) return {};
        // Prefer the first result to the detach action. The next draw clamps
        // this to zero when detaching is the only choice in the new tab.
        resetResults();
        selection_ = frame.showsEmptyChoice ? 1 : 0;
        return {};
    }
    const auto selected = [&](Command command) -> UiSearchPickerResult {
        const auto& entry = frame.matches[selection_];
        return { command, entry.label, entry.key };
    };
    switch (activated) {
    case 0: return {};
    case secondaryId: return { .command = Command::Secondary };
    case filterId: return { .command = Command::Filter };
    case cancelId: return { .command = Command::Cancel };
    case submitId: return frame.options.drawToggle ? UiSearchPickerResult { .command = Command::Apply }
                                                   : selected(Command::Choose);
    default: break;
    }
    // drawToggle() has dealt with the rows of a checklist.
    if (frame.options.drawToggle) return {};
    switch (controlColumn(activated)) {
    case RowColumn::Choice:
        // One click selects a row, and Enter or a second click chooses it.
        return frame.interaction.released == 0 || doubleClicked ? selected(Command::Choose)
                                                                : UiSearchPickerResult {};
    case RowColumn::Rename: return selected(Command::Rename);
    case RowColumn::Delete: return selected(Command::Delete);
    }
    return {};
}

UiSearchPickerResult UiSearchPicker::draw(
    UiContext& ui,
    const UiDialogLayout& layout,
    const UiSearchPickerOptions& options,
    const UiSearchPickerInput& input)
{
    if (layout.scale <= 0.0f) return {};
    Frame frame { ui, layout, options, input };
    frame.place();
    const float scale = frame.scale;
    const auto clippedText = [&](UiRect bounds, std::string_view text, Vec4 color) {
        ui.pushClip(bounds);
        ui.text(bounds.position, text, color, 15.0f * scale);
        ui.popClip();
    };
    layout.draw(ui, options.title);
    if (!options.description.empty()) clippedText(frame.description, options.description, uiTheme::mutedInk);
    if (search_.draw(ui, options.scope, frame.search,
            {
                .enabled = input.interactive,
                .extendSelection = input.extendSelection,
                .placeholder = options.placeholder,
                .textSize = 17.0f * scale,
            })) {
        focus_ = 0;
    }

    const auto initial = initialChoice_.empty() ? options.currentChoice : std::string_view(initialChoice_);
    if (frame.tabbed && initializeSelection_) chooseFirstTab(options, initial);
    frame.findMatches(search_.text(), tab_);
    updateSelection(frame, initial);
    if (frame.filtered || options.drawToggle) clippedText(frame.summary, options.filterSummary, uiTheme::accent);

    scroll_.setExtents(frame.list.size.y / scale, static_cast<float>(frame.matches.size()) * rowPitch);
    const UiNavigation navigation = navigate(frame);
    frame.firstVisible = static_cast<std::size_t>(scroll_.offset() / rowPitch);
    frame.endVisible = std::min(frame.matches.size(),
        frame.firstVisible + static_cast<std::size_t>(frame.list.size.y / (rowPitch * scale)) + 2);
    if (input.interactive) resolveControls(frame, navigation);
    const bool doubleClicked = doubleClickedChoice(frame);
    drawControls(frame);
    return activate(frame, doubleClicked);
}

} // namespace sokoban
