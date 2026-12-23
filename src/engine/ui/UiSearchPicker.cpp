#include "engine/ui/UiSearchPicker.hpp"

#include "engine/ArenaArray.hpp"
#include "engine/FrameArray.hpp"
#include "engine/ui/UiTheme.hpp"

#include "engine/text/CommonText.hpp"
#include "engine/ui/UiControls.hpp"

#include <algorithm>
#include <utility>
#include <vector>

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
using uiTheme::mutedInk;
using uiTheme::danger;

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

} // namespace

void UiSearchPicker::open(std::string_view initialChoice)
{
    *this = UiSearchPicker {};
    initialChoice_ = initialChoice;
    focusSearch();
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
    searchFocused_ = true;
    focus_ = 0;
}

void UiSearchPicker::blurSearch()
{
    searchFocused_ = false;
    caret_ = {};
    searchEdit_.clearComposition();
}

bool UiSearchPicker::handleSearchPress(
    UiContext& ui,
    Vec2 position,
    bool extendSelection)
{
    if (searchBounds_.size.x <= 0.0f || searchBounds_.size.y <= 0.0f)
        return false;
    searchPressHandled_ = true;
    if (ui.contains(searchBounds_, position)) {
        focusSearch();
        searchField_.placeCaret(
            ui,
            searchBounds_,
            searchEdit_,
            searchTextSize_,
            position,
            extendSelection);
        return true;
    }
    const bool wasFocused = searchFocused_;
    blurSearch();
    return wasFocused;
}

UiSearchPickerResult UiSearchPicker::draw(
    UiContext& ui,
    const UiDialogLayout& layout,
    const UiSearchPickerOptions& options,
    const UiSearchPickerInput& input)
{
    using Command = UiSearchPickerResult::Command;
    using Tone = uiControls::ButtonTone;
    const float scale = layout.scale;
    if (scale <= 0.0f) return {};
    layout.draw(ui, options.title);
    const bool tabbed = !options.tabs.front().empty();
    std::array<UiRect, 2> tabBounds;
    Vec2 contentTop = layout.content.position;
    if (tabbed) {
        const float width = (layout.content.size.x - 6.0f * scale) / 2.0f;
        for (std::size_t i = 0; i < tabBounds.size(); ++i) {
            tabBounds[i] = { contentTop + Vec2 { static_cast<float>(i) * (width + 6.0f * scale), 0.0f },
                             { width, 32.0f * scale } };
        }
        contentTop.y += 40.0f * scale;
    }
    if (!options.description.empty()) {
        ui.pushClip({ contentTop,
                      { layout.content.size.x, 22.0f * scale } });
        ui.text(
            contentTop,
            options.description,
            mutedInk,
            15.0f * scale);
        ui.popClip();
    }

    searchBounds_ = {
        contentTop +
            Vec2 { 0.0f, options.description.empty() ? 0.0f : 24.0f } * scale,
        { layout.content.size.x, 36.0f * scale }
    };
    const bool hasFilter = !options.filterLabel.empty();
    const bool filtered = !options.filterSummary.empty();
    UiRect filter;
    if (hasFilter) {
        const float width =
            std::min(140.0f * scale, layout.content.size.x * 0.42f);
        searchBounds_.size.x -= width + 8.0f * scale;
        filter = { searchBounds_.position +
                       Vec2 { searchBounds_.size.x + 8.0f * scale, 0.0f },
                   { width, searchBounds_.size.y } };
    }
    searchTextSize_ = 17.0f * scale;
    const bool pressHandled = std::exchange(searchPressHandled_, false);
    if (input.interactive && !pressHandled) {
        if (const auto press = ui.mousePressPosition()) {
            if (ui.contains(searchBounds_, *press))
                focusSearch();
            else
                blurSearch();
        }
    }
    caret_ = searchField_
                 .draw(
                     ui,
                     options.scope,
                     searchBounds_,
                     searchEdit_,
                     {
                         .focused = input.interactive && searchFocused_,
                         .enabled = input.interactive,
                         .extendSelection = input.extendSelection,
                         .pressAlreadyHandled = pressHandled,
                         .placeholder = options.placeholder,
                         .textSize = searchTextSize_,
                     })
                 .caret;

    const auto& query = searchEdit_.text();
    const auto initial = initialChoice_.empty() ? options.currentChoice : std::string_view(initialChoice_);
    if (tabbed && initializeSelection_ && !options.entries.empty()) {
        const auto row = std::ranges::find(options.entries, initial, &UiSearchPickerEntry::label);
        if (row != options.entries.end()) {
            tab_ = row->tab;
        } else if (std::ranges::find(options.entries, tab_, &UiSearchPickerEntry::tab) == options.entries.end()) {
            tab_ = options.entries.front().tab;
        }
    }
    ArenaArray<UiSearchPickerEntry> matches(
        ui.frameArena(), options.entries.size() + options.choices.size() + 1);
    const bool showEmptyChoice = !filtered &&
        !options.emptyChoiceLabel.empty() &&
        query.find_first_not_of(" \t") == std::string::npos;
    if (showEmptyChoice) matches.push_back({});
    if (tabbed || !options.entries.empty()) {
        for (const auto& entry : options.entries) {
            if ((!tabbed || entry.tab == tab_) && matchesSearchTerms(entry.label, query))
                matches.push_back(entry);
        }
    } else {
        for (const auto& choice : options.choices) {
            if (matchesSearchTerms(choice, query)) matches.push_back({ .label = choice });
        }
    }

    if (lastQuery_ != query) {
        lastQuery_ = query;
        resetResults();
        if (input.interactive) ui.cancelPointerInteraction();
    }
    if (std::exchange(initializeSelection_, false)) {
        const auto selected = initial.empty()
            ? matches.end()
            : std::ranges::find(matches, initial, &UiSearchPickerEntry::label);
        if (selected != matches.end())
            selection_ = static_cast<std::size_t>(selected - matches.begin());
    }
    // Clearing a search or a filter can bring back the detach action.
    // Prefer a real result until the user explicitly selects that action.
    if (showEmptyChoice && !options.selectEmptyChoiceInitially && focus_ == 0 &&
        selection_ == 0 && matches.size() > 1)
        selection_ = 1;

    const bool hasSecondary = !options.secondaryLabel.empty();
    const float footerScale = hasSecondary ? std::min(1.0f, layout.content.size.x / (392.0f * scale)) : 1.0f;
    const auto submit = layout.footerButton(126.0f * footerScale);
    const auto cancel = layout.footerButton(96.0f * footerScale, 136.0f * footerScale);
    const auto secondary = layout.footerButton(150.0f * footerScale, 242.0f * footerScale);
    float listTop =
        searchBounds_.position.y + searchBounds_.size.y + 12.0f * scale;
    if (filtered || options.drawToggle) {
        const UiRect summary { { layout.content.position.x,
                                 listTop - 5.0f * scale },
                               { layout.content.size.x, 22.0f * scale } };
        ui.pushClip(summary);
        ui.text(
            summary.position,
            options.filterSummary,
            uiTheme::accent,
            15.0f * scale);
        ui.popClip();
        listTop += 24.0f * scale;
    }
    const float listBottom = layout.content.position.y + layout.content.size.y -
        (options.error.empty() ? 0.0f : 42.0f * scale);
    const UiRect list { { layout.content.position.x, listTop },
                        { layout.content.size.x - 14.0f * scale,
                          std::max(0.0f, listBottom - listTop) } };
    const bool hasMatches = !matches.empty();
    const bool canSubmit = hasMatches || options.drawToggle;
    selection_ = hasMatches ? std::min(selection_, matches.size() - 1) : 0;
    const bool canDelete = !options.rowDeleteLabel.empty();
    const auto availableColumn = [&](std::size_t index, RowColumn column) {
        const auto& entry = matches[index];
        return column == RowColumn::Choice || (!entry.label.empty() &&
            (column == RowColumn::Rename ? !options.rowRenameLabel.empty()
                                         : canDelete && entry.canDelete));
    };
    const auto rowBounds = [&](std::size_t index) -> UiRect {
        return { list.position +
                     Vec2 { 0.0f,
                            (static_cast<float>(index) * rowPitch -
                             scroll_.offset()) *
                                scale },
                 { list.size.x, rowHeight * scale } };
    };
    const auto actionBounds = [&](UiRect row, RowColumn column, std::size_t index) -> UiRect {
        const float right =
            row.position.x + row.size.x - rowActionEndInset * scale;
        const float offset = column == RowColumn::Rename && availableColumn(index, RowColumn::Delete)
            ? rowActionWidth + rowActionGap
            : 0.0f;
        return { { right - (rowActionWidth + offset) * scale,
                   row.position.y + 4.0f * scale },
                 { rowActionWidth * scale, (rowHeight - 8.0f) * scale } };
    };
    const auto revealSelection = [&] {
        const float top = static_cast<float>(selection_) * rowPitch;
        scroll_.reveal(top, top + rowHeight);
    };
    scroll_.setExtents(
        list.size.y / scale, static_cast<float>(matches.size()) * rowPitch);
    UiNavigation navigation = input.navigation;
    int actionStep = input.rowActionStep;
    if (ui.mousePressPosition() || !searchEdit_.composition().text.empty()) {
        navigation = {};
        actionStep = 0;
    }
    if (input.interactive &&
        (canSubmit || tabbed || hasSecondary || hasFilter)) {
        if (focus_ == 0 || focus_ >= rowControl(matches.size())) {
            focus_ = hasMatches ? rowControl(selection_) : tabbed ? firstTabId + tab_ : cancelId;
            if (hasMatches) revealSelection();
        }
        scroll_.scrollWheel(ui, list, input.wheelY, input.wheelPosition);
        const auto previousFocus = focus_;
        if (actionStep != 0 && tabbed && focus_ >= firstTabId &&
            focus_ < filterId) {
            focus_ = actionStep > 0 ? firstTabId + 1 : firstTabId;
        } else if (actionStep != 0 && focus_ >= firstRowId) {
            const auto row = controlRow(focus_);
            const int step = actionStep > 0 ? 1 : -1;
            for (int column = static_cast<int>(controlColumn(focus_)) + step;
                 column >= 0 && column < static_cast<int>(controlsPerRow);
                 column += step) {
                const auto candidate = static_cast<RowColumn>(column);
                if (availableColumn(row, candidate)) {
                    focus_ = rowControl(row, candidate);
                    break;
                }
            }
        } else if (navigation.previous != navigation.next) {
            // Walk tabs, filter, results and footer, including off-screen
            // results.
            const std::size_t tabCount = tabbed ? tabBounds.size() : 0;
            const auto firstResult = tabCount + hasFilter;
            const auto firstFooter = firstResult + matches.size();
            const auto count = firstFooter + 1 + canSubmit + hasSecondary;
            std::size_t position = focus_ == secondaryId ? count - 1 : firstFooter + (focus_ == submitId);
            auto column = RowColumn::Choice;
            if (focus_ >= firstRowId) {
                position = firstResult + controlRow(focus_);
                column = controlColumn(focus_);
            } else if (focus_ == filterId) {
                position = tabCount;
            } else if (focus_ >= firstTabId) {
                position = static_cast<std::size_t>(focus_ - firstTabId);
            }
            position = (position + (navigation.next ? 1 : count - 1)) % count;
            if (position < tabCount) focus_ = firstTabId + position;
            else if (position < firstResult) focus_ = filterId;
            else if (position >= firstFooter)
                focus_ = position == firstFooter ? cancelId : hasSecondary && position == count - 1 ? secondaryId : submitId;
            else {
                const auto row = position - firstResult;
                focus_ = rowControl(row, availableColumn(row, column) ? column : RowColumn::Choice);
            }
        }
        if ((focus_ != previousFocus || navigation.activate) &&
            focus_ >= firstRowId) {
            selection_ = controlRow(focus_);
            revealSelection();
        }
        navigation.previous = navigation.next = false;
        scroll_.drawScrollbar(
            ui,
            options.scope,
            {
                { list.position.x + list.size.x + 6.0f * scale,
                  list.position.y },
                { 8.0f * scale, list.size.y },
            });
    }
    // Enter on a missed search must not dismiss the checklist and lose edits.
    if (!hasMatches && !tabbed && searchFocused_ &&
        (!options.drawToggle || focus_ == cancelId))
        navigation.activate = false;

    const auto firstVisible =
        static_cast<std::size_t>(scroll_.offset() / rowPitch);
    const auto endVisible = std::min(
        matches.size(),
        firstVisible +
            static_cast<std::size_t>(list.size.y / (rowPitch * scale)) + 2);
    UiInteraction interaction;
    if (input.interactive) {
        FrameArray<UiControlRegion> regions(
            ui.frameArena(),
            (endVisible - firstVisible) * controlsPerRow + 6);
        if (tabbed) {
            for (std::size_t i = 0; i < tabBounds.size(); ++i)
                regions.push_back({ firstTabId + i, tabBounds[i] });
        }
        if (hasFilter) regions.push_back({ filterId, filter });
        ui.pushClip(list);
        for (std::size_t index = firstVisible; index < endVisible; ++index) {
            const auto row = rowBounds(index);
            regions.push_back({ rowControl(index), ui.visibleRect(row) });
            for (const auto column : { RowColumn::Rename, RowColumn::Delete }) {
                if (availableColumn(index, column)) {
                    regions.push_back(
                        { rowControl(index, column),
                          ui.visibleRect(actionBounds(row, column, index)) });
                }
            }
        }
        ui.popClip();
        regions.push_back({ cancelId, cancel });
        regions.push_back({ submitId, submit, canSubmit });
        if (hasSecondary) regions.push_back({ secondaryId, secondary });
        interaction =
            ui.resolveControls(options.scope, regions, focus_, navigation);
        if (!hasMatches || interaction.pressed != 0 ||
            interaction.activated != 0) {
            // A pointer scroll alone must not change the chosen row.
            focus_ = interaction.focused;
        }
        if (interaction.activated >= firstRowId) {
            selection_ = controlRow(interaction.activated);
        }
    }

    // SDL can count clicks on adjacent rows as a double-click. Only a pair
    // of completed clicks on the same choice should submit it.
    bool doubleClickedChoice = false;
    if (ui.mouseReleasePosition()) {
        if (interaction.activated >= firstRowId &&
            controlColumn(interaction.activated) == RowColumn::Choice) {
            const auto& choice = matches[selection_];
            const auto key = choice.key.empty() ? choice.label : choice.key;
            doubleClickedChoice =
                input.doubleClick && !key.empty() && lastClickedChoice_ == key;
            lastClickedChoice_ = key;
        } else {
            lastClickedChoice_.clear();
        }
    }

    if (tabbed) {
        for (std::size_t i = 0; i < tabBounds.size(); ++i) {
            const UiControlId id = firstTabId + i;
            const auto bounds = tabBounds[i];
            const auto face = uiControls::drawButtonSurface(ui, interaction, id, bounds,
                { .selected = i == tab_, .choice = true }, scale);
            const auto labelBounds = uiControls::buttonLabelBounds(bounds, scale);
            const float textSize = 19.0f * scale;
            const float width = ui.measureText(options.tabs[i], textSize).x;
            ui.centeredText(labelBounds, options.tabs[i], face.ink,
                width > labelBounds.size.x ? textSize * labelBounds.size.x / width : textSize);
        }
    }
    if (hasFilter) {
        (void)uiControls::button(
            ui,
            interaction,
            filterId,
            filter,
            options.filterLabel,
            filtered ? Tone::Accent : Tone::Normal,
            0.72f * scale);
    }
    ui.pushClip(list);
    if (hasMatches) ui.paperRect(list, uiTheme::field, UiPaper::Inset, scale);
    if (!hasMatches && options.error.empty()) {
        ui.text(
            list.position,
            query.empty() && !filtered ? options.emptyMessage : options.noMatchesMessage,
            mutedInk,
            16.0f * scale);
    }
    for (std::size_t index = firstVisible; index < endVisible; ++index) {
        const UiRect row = rowBounds(index);
        const auto id = rowControl(index);
        if (options.drawToggle) {
            options.drawToggle(
                matches[index],
                row,
                interaction.focused == id,
                interaction.activated == id);
            continue;
        }
        const bool selected = index == selection_;
        const bool applied = !options.currentChoice.empty() &&
            matches[index].label == options.currentChoice;
        const auto face = uiControls::drawButtonSurface(ui, interaction, id, row,
            { .selected = selected, .choice = true, .quiet = true }, scale);
        if (applied) {
            uiControls::latticeMark(ui,
                row.position + Vec2 { 16.0f * scale, row.size.y * 0.5f },
                10.0f * scale, uiTheme::accent);
        }
        const float leftInset = options.currentChoice.empty() ? 12.0f : 27.0f;
        const Vec2 labelPosition = row.position + Vec2 { leftInset, 6.0f } * scale;
        float labelRight = row.position.x + row.size.x;
        for (const auto column : { RowColumn::Rename, RowColumn::Delete }) {
            if (!availableColumn(index, column)) continue;
            const auto bounds = actionBounds(row, column, index);
            const bool rename = column == RowColumn::Rename;
            (void)uiControls::button(
                ui,
                interaction,
                rowControl(index, column),
                bounds,
                rename ? options.rowRenameLabel : options.rowDeleteLabel,
                rename ? Tone::Normal : Tone::Danger,
                0.625f * scale);
            labelRight =
                std::min(labelRight, bounds.position.x - rowActionGap * scale);
        }
        ui.pushClip(
            { { labelPosition.x, row.position.y },
              { std::max(0.0f, labelRight - labelPosition.x), row.size.y } });
        ui.text(
            labelPosition,
            matches[index].label.empty() ? options.emptyChoiceLabel : matches[index].label,
            uiTheme::ink,
            17.0f * scale);
        ui.popClip();
    }
    ui.popClip();
    if (!options.error.empty()) {
        const float errorSize = 15.0f * scale;
        const UiRect error { { layout.content.position.x,
                               listBottom + 11.0f * scale },
                             { layout.content.size.x, 38.0f * scale } };
        const auto& lines = ui.wrapText(options.error, error.size.x, errorSize);
        ui.pushClip(error);
        for (std::size_t line = 0;
             line < std::min<std::size_t>(2, lines.size());
             ++line) {
            ui.text(
                error.position +
                    Vec2 { 0.0f, static_cast<float>(line) * errorSize * 1.25f },
                lines[line],
                danger,
                errorSize);
        }
        ui.popClip();
    }
    (void)uiControls::button(ui, interaction, cancelId, cancel, tr(CommonText::Cancel),
        Tone::Normal, 0.76f * scale);
    (void)uiControls::button(ui, interaction, submitId, submit, options.submitLabel,
        Tone::Accent, 0.76f * scale, canSubmit);
    if (hasSecondary) {
        (void)uiControls::button(ui, interaction, secondaryId, secondary, options.secondaryLabel,
            Tone::Normal, 0.76f * scale);
        if (interaction.activated == secondaryId) return { .command = Command::Secondary };
    }
    if (interaction.activated == filterId)
        return { .command = Command::Filter };
    if (tabbed && interaction.activated >= firstTabId &&
        interaction.activated < filterId) {
        tab_ = static_cast<std::size_t>(interaction.activated - firstTabId);
        // Prefer the first result to the detach action. The next draw clamps
        // this to zero when detaching is the only choice in the new tab.
        resetResults();
        selection_ = showEmptyChoice ? 1 : 0;
        return {};
    }
    if (interaction.activated == cancelId)
        return { .command = Command::Cancel };
    if (options.drawToggle)
        return { .command = interaction.activated == submitId ? Command::Apply
                                                              : Command::None };
    if (hasMatches && interaction.activated == submitId)
        return { Command::Choose, matches[selection_].label, matches[selection_].key };
    if (interaction.activated >= firstRowId) {
        switch (controlColumn(interaction.activated)) {
        case RowColumn::Choice:
            if (interaction.released == 0 || doubleClickedChoice)
                return { Command::Choose, matches[selection_].label, matches[selection_].key };
            break;
        case RowColumn::Rename:
            return { Command::Rename, matches[selection_].label, matches[selection_].key };
        case RowColumn::Delete:
            return { Command::Delete, matches[selection_].label, matches[selection_].key };
        }
    }
    return {};
}

} // namespace sokoban
