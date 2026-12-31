#pragma once

#include "engine/ui/UiDialog.hpp"
#include "engine/ui/UiScroll.hpp"
#include "engine/ui/UiTextEdit.hpp"
#include "engine/ui/UiTextInput.hpp"

#include <array>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace sokoban {

struct UiSearchPickerEntry {
    std::string_view label;
    std::string_view key;
    std::size_t tab = 0;
    bool canDelete = true;
    // Small print below the start of the label.
    std::string_view note {};
};

struct UiSearchPickerOptions {
    std::string_view scope;
    std::string_view title;
    std::string_view submitLabel;
    std::span<const std::string> choices;
    std::string_view currentChoice;
    std::string_view emptyChoiceLabel;
    std::string_view description;
    std::string_view placeholder;
    std::string_view emptyMessage;
    std::string_view noMatchesMessage;
    std::string_view error;
    std::string_view rowRenameLabel;
    std::string_view rowDeleteLabel;
    bool selectEmptyChoiceInitially = false;
    std::array<std::string_view, 2> tabs {};
    std::span<const UiSearchPickerEntry> entries;
    std::string_view secondaryLabel;
    std::string_view filterLabel;
    std::string_view filterSummary;
    // A checklist handles each visible toggle in place. Submit applies the
    // whole selection, including choices hidden by the current search.
    std::function<
        void(const UiSearchPickerEntry&, UiRect, bool focused, bool activated)>
        drawToggle;
};

struct UiSearchPickerInput {
    UiNavigation navigation;
    std::optional<Vec2> wheelPosition;
    float wheelY = 0.0f;
    bool extendSelection = false;
    bool interactive = true;
    int rowActionStep = 0;
    bool doubleClick = false;
};

struct UiSearchPickerResult {
    enum class Command : uint8_t {
        None,
        Cancel,
        Choose,
        Rename,
        Delete,
        Secondary,
        Filter,
        Apply
    };
    Command command = Command::None;
    // Valid for the lifetime of the choices supplied to draw(). An empty
    // value can be explicitly chosen when emptyChoiceLabel is supplied.
    std::string_view choice;
    std::string_view key;
};

class UiSearchPicker {
public:
    void open(std::string_view initialChoice = {});
    // Shows a picker again as it was left: its search, tab and scroll offset.
    // The search is selected, so that typing starts a new one.
    void resume(std::string_view initialChoice = {});
    [[nodiscard]] std::size_t tab() const { return tab_; }
    void chooseTab(std::size_t tab) { tab_ = tab; }
    void resetResults();
    void focusSearch();
    void blurSearch() { search_.blur(); }
    [[nodiscard]] bool searchFocused() const { return search_.focused(); }
    [[nodiscard]] UiTextEdit* activeTextEdit() { return search_.activeEdit(); }
    [[nodiscard]] UiRect caret() const { return search_.caret(); }
    [[nodiscard]] bool handleSearchPress(
        UiContext& ui,
        Vec2 position,
        bool extendSelection);
    [[nodiscard]] UiSearchPickerResult draw(
        UiContext& ui,
        const UiDialogLayout& layout,
        const UiSearchPickerOptions& options,
        const UiSearchPickerInput& input);

private:
    struct Frame;

    void chooseFirstTab(const UiSearchPickerOptions& options, std::string_view initial);
    void updateSelection(Frame& frame, std::string_view initial);
    void revealSelection();
    [[nodiscard]] UiNavigation navigate(Frame& frame);
    void resolveControls(Frame& frame, UiNavigation navigation);
    [[nodiscard]] bool doubleClickedChoice(const Frame& frame);
    void drawRow(const Frame& frame, std::size_t row) const;
    void drawControls(const Frame& frame) const;
    [[nodiscard]] UiSearchPickerResult activate(const Frame& frame, bool doubleClicked);

    UiTextInput search_ { 128 };
    UiScroll scroll_;
    UiControlId focus_ = 0;
    std::size_t selection_ = 0;
    std::size_t tab_ = 0;
    std::string lastQuery_;
    std::string initialChoice_;
    std::string lastClickedChoice_;
    bool initializeSelection_ = true;
    bool resumed_ = false;
};

} // namespace sokoban
