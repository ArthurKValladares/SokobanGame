#include "engine/ui/DemoScreen.hpp"

#include "engine/ArenaText.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/text/ShellText.hpp"
#include "engine/ui/MenuKit.hpp"
#include "engine/ui/SelectorPrompt.hpp"
#include "engine/ui/Ui.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiLayout.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace sokoban {
namespace {

using uiControls::ButtonTone;

enum LevelsControl : UiControlId { ShareOpinions = 1, OpenOptions, Quit };
// Two for each level, by its number: play it, and say what one thinks of it.
constexpr UiControlId firstLevelControl = 100;

constexpr UiControlId playControl(int level)
{
    return firstLevelControl + static_cast<UiControlId>(level) * 2;
}
constexpr UiControlId opinionControl(int level)
{
    return playControl(level) + 1;
}
constexpr bool isLevelControl(UiControlId control)
{
    return control >= firstLevelControl;
}
constexpr int levelOf(UiControlId control)
{
    return static_cast<int>((control - firstLevelControl) / 2);
}

constexpr int ratings = DemoOpinion::highestRating;
// The ratings are at these plus their value.
enum OpinionControl : UiControlId {
    Good = 10,
    Difficult = 20,
    Written = 30,
    Next,
    AllLevels
};

constexpr float headingHeight = 44.0f;
constexpr float levelHeight = 46.0f;
constexpr float levelGap = 6.0f;

bool anyDirection(const TitleScreenInput& input)
{
    return input.up || input.down || input.left || input.right;
}

std::string_view timeText(FrameArena& arena, double seconds)
{
    const auto whole = static_cast<long long>(std::max(seconds, 0.0));
    const long long rest = whole % 60;
    return joinText(arena, { whole / 60, rest < 10 ? ":0" : ":", rest });
}

} // namespace

DemoScreen::DemoScreen(
    const DemoList& list,
    const DemoOpinions& opinions,
    const std::vector<DemoResult>& solved)
    : list_(list)
    , opinions_(opinions)
    , solved_(solved)
{
}

void DemoScreen::openLevels(int level)
{
    blurTextField();
    text_.hide();
    open_ = true;
    page_ = Page::Levels;
    focus_ = playControl(level);
    revealFocus_ = true;
    notice_.clear();
}

void DemoScreen::openOpinion(int level)
{
    open_ = true;
    page_ = Page::Opinion;
    const DemoOpinion* kept = opinions_.find(level);
    opinion_ = kept ? *kept : DemoOpinion { .level = level };
    opinionChanged_ = false;
    solve_.reset();
    text_.setText(opinion_.text);
    focus_ = Good +
        static_cast<UiControlId>(opinion_.good.value_or((ratings + 1) / 2));
}

void DemoScreen::openSolved(int level, int moves, double seconds)
{
    openOpinion(level);
    solve_ = Solve { moves, seconds };
}

void DemoScreen::close()
{
    blurTextField();
    text_.hide();
    open_ = false;
}

void DemoScreen::back()
{
    if (!open_ || page_ == Page::Levels) return;
    sounds_.push(UiSound::Back);
    openLevels(opinion_.level);
}

std::optional<DemoOpinion> DemoScreen::takeChangedOpinion()
{
    return std::exchange(opinionChanged_, false) ? std::optional(opinion_)
                                                 : std::nullopt;
}

void DemoScreen::setNotice(std::string text, bool failure)
{
    if (failure) sounds_.push(UiSound::Error);
    notice_ = std::move(text);
    noticeIsFailure_ = failure;
}

bool DemoScreen::handleTextPress(UiContext& ui, Vec2 position, bool extend)
{
    if (!textAvailable()) return false;
    const bool wasFocused = text_.focused();
    const bool taken = text_.handlePress(ui, position, extend);
    if (text_.focused())
        focus_ = Written;
    else if (wasFocused)
        blurTextField();
    return taken;
}

void DemoScreen::handleTextResult(const SDL_Event& event)
{
    if (!text_.focused()) return;
    blurTextField();
    if (event.key.key != SDLK_TAB) return;
    if ((event.key.mod & SDL_KMOD_SHIFT) != 0) {
        focus_ = Difficult +
            static_cast<UiControlId>(opinion_.difficult.value_or(1));
    } else {
        focus_ = nextLevel() ? Next : AllLevels;
    }
}

void DemoScreen::blurTextField()
{
    text_.blur();
    if (page_ != Page::Opinion || opinion_.text == text_.text()) return;
    opinion_.text = text_.text();
    opinionChanged_ = true;
}

bool DemoScreen::isSolved(int level) const
{
    return std::ranges::find(solved_, level, &DemoResult::level) !=
        solved_.end();
}

// Only offered to who has just solved a level.
std::optional<int> DemoScreen::nextLevel() const
{
    if (!solve_) return std::nullopt;
    const auto place = list_.find(opinion_.level);
    const auto next = place ? list_.after(*place) : std::nullopt;
    return next ? std::optional(list_.at(*next).number) : std::nullopt;
}

std::optional<DemoAction> DemoScreen::draw(
    UiContext& ui,
    Vec2 viewport,
    const DemoScreenInput& input,
    float uiScale)
{
    if (!open_) return std::nullopt;
    constexpr Vec2 size { 620.0f, 780.0f };
    // The least height at which everything but the list, or the written
    // opinion, still has its size.
    constexpr float leastHeight = 565.0f;
    if (!std::isfinite(uiScale) || uiScale <= 0.0f) uiScale = 1.0f;
    const UiRect panel =
        menuKit::centeredPanel(viewport, size.x * uiScale, size.y * uiScale);
    const float scale = std::min(
        { uiScale, panel.size.x / size.x, panel.size.y / leastHeight });
    if (scale <= 0.0f) return std::nullopt;

    const UiContext::Popup popup(ui, UiPopup::Title);
    ui.rect({ { }, viewport }, uiTheme::veil);
    ui.panel(panel);
    const Page previousPage = page_;
    const UiControlId previousFocus = focus_;
    const auto action = page_ == Page::Levels
        ? drawLevels(ui, panel, scale, input)
        : drawOpinion(ui, panel, scale, input);
    if (action || (page_ != previousPage && page_ == Page::Opinion))
        sounds_.push(UiSound::Confirm);
    else if (page_ != previousPage)
        sounds_.push(UiSound::Back);
    else if (anyDirection(input.menu) && focus_ != previousFocus)
        sounds_.push(UiSound::Navigate);
    return action;
}

void DemoScreen::moveInLevels(const TitleScreenInput& input)
{
    if (!anyDirection(input)) return;
    revealFocus_ = true;
    const bool canShare = opinions_.countIn(list_) > 0;
    const bool vertical = input.up != input.down;
    if (isLevelControl(focus_)) {
        const int level = levelOf(focus_);
        if (input.left || input.right)
            focus_ = input.right ? opinionControl(level) : playControl(level);
        if (!vertical) return;
        const UiControlId column = focus_ - playControl(level);
        // The neighbour in the order of the list.
        std::optional<int> before;
        std::optional<int> after;
        bool passed = false;
        for (const DemoGroup& group : list_.groups) {
            for (const DemoLevel& each : group.levels) {
                if (each.number == level)
                    passed = true;
                else if (!passed)
                    before = each.number;
                else if (!after)
                    after = each.number;
            }
        }
        if (const auto target = input.up ? before : after)
            focus_ = playControl(*target) + column;
        else
            focus_ = input.up ? OpenOptions
                : canShare    ? ShareOpinions
                              : OpenOptions;
        return;
    }
    if (focus_ == ShareOpinions) {
        if (!vertical) return;
        if (input.down) {
            focus_ = OpenOptions;
            return;
        }
    } else {
        if (input.left || input.right)
            focus_ = input.right ? Quit : OpenOptions;
        if (!vertical) return;
        if (input.up && canShare) {
            focus_ = ShareOpinions;
            return;
        }
    }
    // Up from the buttons to the last level, or down around to the first.
    for (const DemoGroup& group : list_.groups) {
        for (const DemoLevel& level : group.levels) {
            focus_ = playControl(level.number);
            if (input.down) return;
        }
    }
}

std::optional<DemoAction> DemoScreen::drawLevels(
    UiContext& ui,
    UiRect panel,
    float scale,
    const DemoScreenInput& input)
{
    FrameArena& arena = ui.frameArena();
    menuKit::MenuPage page(14.0f, true, scale, &arena);
    auto& tree = page.tree;
    const auto root = tree.root();
    const auto listNode =
        tree.item(root, UiLayoutSize::fill(), UiLayoutSize::fill());
    tree.spacer(root, 10.0f * scale);
    const auto controlsNode =
        tree.item(root, (input.bindings ? 46.0f : 0.0f) * scale);
    const auto noticeNode = tree.item(root, 44.0f * scale);
    tree.spacer(root, 8.0f * scale);
    const auto share = tree.item(root, 48.0f * scale);
    tree.spacer(root, 8.0f * scale);
    const auto row =
        tree.row(root, UiLayoutSize::fixed(44.0f * scale), 10.0f * scale);
    const auto options =
        tree.item(row, UiLayoutSize::fill(), UiLayoutSize::fill());
    const auto quit =
        tree.item(row, UiLayoutSize::fill(), UiLayoutSize::fill());
    tree.arrange(panel);
    page.drawHeader(
        ui,
        list_.title,
        38.0f * scale,
        trf(arena,
            ShellText::DemoLevelsSolved,
            { { "solved", solved_.size() }, { "total", list_.levelCount() } }));

    moveInLevels(input.menu);

    const UiRect list = tree.rect(listNode);
    const float gutter = 14.0f * scale;
    const float width = list.size.x - gutter;
    const float opinionWidth = 150.0f * scale;
    const float rowHeight = levelHeight * scale;
    const auto forEachRow = [&](const auto& onGroup, const auto& onLevel) {
        float top = 0.0f;
        for (const DemoGroup& group : list_.groups) {
            onGroup(group, top);
            top += headingHeight * scale;
            for (const DemoLevel& level : group.levels) {
                onLevel(level, top);
                top += rowHeight + levelGap * scale;
            }
        }
        return top;
    };
    const auto nothing = [](const auto&, float) { };
    std::optional<float> focusedTop;
    float firstTop = 0.0f;
    const float height =
        forEachRow(nothing, [&](const DemoLevel& level, float top) {
            if (firstTop == 0.0f) firstTop = top;
            if (isLevelControl(focus_) && levelOf(focus_) == level.number)
                focusedTop = top;
        });
    scroll_.setExtents(list.size.y, height);
    scroll_.scrollWheel(ui, list, input.wheel, input.wheelPosition);
    if (std::exchange(revealFocus_, false) && focusedTop) {
        // With the group's name, for its first level at the top of the list.
        const float above =
            *focusedTop == firstTop ? headingHeight * scale : 0.0f;
        scroll_.reveal(*focusedTop - above, *focusedTop + rowHeight);
    }
    scroll_.drawScrollbar(
        ui,
        "DemoLevelsScrollbar",
        { { list.position.x + list.size.x - 8.0f * scale, list.position.y },
          { 8.0f * scale, list.size.y } });

    struct ShownLevel {
        const DemoLevel* level;
        UiRect play;
        UiRect opinion;
    };
    ArenaArray<ShownLevel> shown(arena, list_.levelCount());
    ArenaArray<UiControlRegion> controls(arena, list_.levelCount() * 2 + 3);
    const float top = list.position.y - scroll_.offset();
    const auto onScreen = [&](float y, float rowSize) {
        return top + y + rowSize > list.position.y &&
            top + y < list.position.y + list.size.y;
    };
    ui.pushClip(list);
    (void)forEachRow(
        [&](const DemoGroup& group, float y) {
            if (!onScreen(y, headingHeight * scale)) return;
            const UiRect bounds { { list.position.x, top + y },
                                  { width, headingHeight * scale } };
            const float size = menuKit::fittedTextSize(
                ui, group.name, 23.0f * scale, width - 8.0f * scale);
            ui.heading(
                { bounds.position.x + 4.0f * scale,
                  bounds.position.y + 10.0f * scale },
                group.name,
                uiTheme::brass,
                size);
        },
        [&](const DemoLevel& level, float y) {
            if (!onScreen(y, rowHeight)) return;
            const float playWidth = width - opinionWidth - 8.0f * scale;
            const ShownLevel entry {
                .level = &level,
                .play = { { list.position.x, top + y },
                          { playWidth, rowHeight } },
                .opinion = { { list.position.x + playWidth + 8.0f * scale,
                               top + y },
                             { opinionWidth, rowHeight } },
            };
            shown.push_back(entry);
            controls.push_back(
                { playControl(level.number), ui.visibleRect(entry.play) });
            controls.push_back(
                { opinionControl(level.number),
                  ui.visibleRect(entry.opinion) });
        });
    ui.popClip();
    const std::size_t given = opinions_.countIn(list_);
    controls.push_back({ ShareOpinions, tree.rect(share), given > 0 });
    controls.push_back({ OpenOptions, tree.rect(options) });
    controls.push_back({ Quit, tree.rect(quit) });

    // A level that the wheel has scrolled away keeps the focus.
    const bool focusHidden = isLevelControl(focus_) &&
        std::ranges::find(controls, focus_, &UiControlRegion::id) ==
            controls.end();
    auto interaction = ui.resolveControls(
        "DemoLevels",
        { controls.data(), controls.size() },
        focus_,
        { .activate = input.menu.confirm && !focusHidden });
    if (!focusHidden || interaction.pressed != 0)
        focus_ = interaction.focused;
    else
        interaction.focused = 0;
    if (focusHidden && input.menu.confirm) revealFocus_ = true;

    ui.pushClip(list);
    for (const ShownLevel& entry : shown) {
        const int level = entry.level->number;
        {
            const auto face = uiControls::drawButtonSurface(
                ui,
                interaction,
                playControl(level),
                entry.play,
                { .choice = true },
                scale);
            const float solvedWidth = isSolved(level) ? 116.0f * scale : 0.0f;
            menuKit::leadingText(
                ui,
                entry.play,
                entry.level->name,
                face.ink,
                22.0f * scale,
                18.0f * scale,
                entry.play.size.x - 30.0f * scale - solvedWidth);
            if (solvedWidth > 0.0f) {
                const float labelSize = menuKit::fittedTextSize(
                    ui,
                    tr(ShellText::DemoSolved),
                    17.0f * scale,
                    solvedWidth - 34.0f * scale);
                menuKit::trailingText(
                    ui,
                    entry.play,
                    tr(ShellText::DemoSolved),
                    uiTheme::brass,
                    labelSize,
                    34.0f * scale);
                uiControls::latticeMark(
                    ui,
                    entry.play.position +
                        Vec2 { entry.play.size.x - 20.0f * scale,
                               rowHeight * 0.5f },
                    14.0f * scale,
                    uiTheme::brass);
            }
        }
        const bool has = opinions_.find(level) != nullptr;
        const auto face = uiControls::drawButtonSurface(
            ui,
            interaction,
            opinionControl(level),
            entry.opinion,
            { .selected = has, .choice = true },
            scale);
        const std::string_view label =
            tr(has ? ShellText::DemoYourOpinion : ShellText::DemoGiveOpinion);
        const UiRect labelBounds =
            uiControls::buttonLabelBounds(entry.opinion, scale);
        ui.centeredText(
            labelBounds,
            label,
            face.ink,
            menuKit::fittedTextSize(
                ui, label, 18.0f * scale, labelBounds.size.x - 8.0f * scale));
    }
    ui.popClip();

    if (input.bindings) {
        const auto key = [&](InputAction action) {
            return SelectorPrompt::bindingLabel(
                *input.bindings, action, input.device, arena);
        };
        UiRect controlsLine = tree.rect(controlsNode);
        controlsLine.size.y = 21.0f * scale;
        const std::array lines {
            trf(arena,
                ShellText::DemoControls,
                { { "up", key(InputAction::MoveUp) },
                  { "left", key(InputAction::MoveLeft) },
                  { "down", key(InputAction::MoveDown) },
                  { "right", key(InputAction::MoveRight) },
                  { "use", key(InputAction::MenuConfirm) },
                  { "undo", key(InputAction::Undo) },
                  { "restart", key(InputAction::Restart) } }),
            trf(arena,
                ShellText::DemoMoreControls,
                { { "hero", key(InputAction::CycleHero) },
                  { "gem", key(InputAction::HandleGem) },
                  { "menu", key(InputAction::MenuBack) } }),
        };
        for (const std::string_view text : lines) {
            ui.centeredText(
                controlsLine,
                text,
                uiTheme::ink,
                menuKit::fittedTextSize(
                    ui, text, 16.0f * scale, controlsLine.size.x));
            controlsLine.position.y += controlsLine.size.y;
        }
    }

    const std::string_view notice = !notice_.empty() ? std::string_view(notice_)
        : given > 0
        ? trn(arena, ShellText::DemoShareReady, static_cast<long long>(given))
        : tr(ShellText::DemoShareHint);
    UiRect line = tree.rect(noticeNode);
    const UiRect noticeBounds = line;
    ui.pushClip(noticeBounds);
    const float noticeSize = 16.0f * scale;
    line.size.y = 21.0f * scale;
    for (const std::string& text :
         ui.wrapText(notice, noticeBounds.size.x, noticeSize)) {
        ui.centeredText(
            line,
            text,
            !notice_.empty() && noticeIsFailure_ ? uiTheme::danger
                                                 : uiTheme::mutedInk,
            noticeSize);
        line.position.y += line.size.y;
    }
    ui.popClip();

    const bool shareChosen = uiControls::button(
        ui,
        interaction,
        ShareOpinions,
        tree.rect(share),
        tr(ShellText::DemoShareOpinions),
        ButtonTone::Accent,
        scale,
        given > 0);
    const bool optionsChosen = uiControls::button(
        ui,
        interaction,
        OpenOptions,
        tree.rect(options),
        tr(ShellText::Options),
        ButtonTone::Normal,
        scale);
    const bool quitChosen = uiControls::button(
        ui,
        interaction,
        Quit,
        tree.rect(quit),
        tr(ShellText::TitleQuitGame),
        ButtonTone::Normal,
        scale);
    if (shareChosen) return demo::Share { };
    if (optionsChosen) return demo::OpenOptions { };
    if (quitChosen) return demo::Quit { };
    if (isLevelControl(interaction.activated)) {
        const int level = levelOf(interaction.activated);
        if (interaction.activated == playControl(level))
            return demo::Play { level };
        openOpinion(level);
    }
    return std::nullopt;
}

void DemoScreen::moveInOpinion(const TitleScreenInput& input)
{
    if (!anyDirection(input)) return;
    // A gamepad moves the focus also while the text has the keyboard.
    if (text_.focused()) blurTextField();
    const bool rating = focus_ < Written;
    const UiControlId row = focus_ < Difficult ? Good : Difficult;
    const UiControlId firstButton = nextLevel() ? Next : AllLevels;
    if (input.left != input.right) {
        if (rating) {
            const auto value =
                static_cast<int>(focus_ - row) + (input.right ? 1 : -1);
            focus_ =
                row + static_cast<UiControlId>(std::clamp(value, 1, ratings));
        } else if (focus_ != Written) {
            focus_ = input.right ? AllLevels : firstButton;
        }
    }
    if (input.up == input.down) return;
    if (rating) {
        const UiControlId column = focus_ - row;
        if (row == Good)
            focus_ = input.down ? Difficult + column : firstButton;
        else
            focus_ = input.down ? UiControlId { Written } : Good + column;
    } else if (focus_ == Written) {
        focus_ = input.down ? firstButton
                            : Difficult +
                static_cast<UiControlId>(opinion_.difficult.value_or(
                    (ratings + 1) / 2));
    } else {
        focus_ = input.up ? UiControlId { Written }
                          : Good +
                static_cast<UiControlId>(
                                opinion_.good.value_or((ratings + 1) / 2));
    }
}

std::optional<DemoAction> DemoScreen::drawOpinion(
    UiContext& ui,
    UiRect panel,
    float scale,
    const DemoScreenInput& input)
{
    FrameArena& arena = ui.frameArena();
    const auto place = list_.find(opinion_.level);
    if (!place) {
        openLevels(0);
        return std::nullopt;
    }
    const DemoLevel& level = list_.at(*place);
    const auto next = nextLevel();

    menuKit::MenuPage page(16.0f, true, scale, &arena);
    auto& tree = page.tree;
    const auto root = tree.root();
    struct RatingNodes {
        UiLayoutNode question { };
        std::array<UiLayoutNode, ratings> values { };
    };
    const auto addRating = [&] {
        RatingNodes nodes;
        nodes.question = tree.item(root, 28.0f * scale);
        tree.spacer(root, 4.0f * scale);
        const auto row =
            tree.row(root, UiLayoutSize::fixed(46.0f * scale), 8.0f * scale);
        for (UiLayoutNode& value : nodes.values)
            value = tree.item(row, UiLayoutSize::fill(), UiLayoutSize::fill());
        tree.spacer(root, 14.0f * scale);
        return nodes;
    };
    const RatingNodes goodNodes = addRating();
    const RatingNodes difficultNodes = addRating();
    const auto writtenLabel = tree.item(root, 28.0f * scale);
    tree.spacer(root, 4.0f * scale);
    const auto written =
        tree.item(root, UiLayoutSize::fill(), UiLayoutSize::fill());
    tree.spacer(root, 16.0f * scale);
    const auto buttons =
        tree.row(root, UiLayoutSize::fixed(48.0f * scale), 10.0f * scale);
    const auto nextNode = next
        ? tree.item(buttons, UiLayoutSize::fill(), UiLayoutSize::fill())
        : UiLayoutNode { };
    const auto levelsNode =
        tree.item(buttons, UiLayoutSize::fill(), UiLayoutSize::fill());
    tree.arrange(panel);

    if (solve_) {
        page.drawHeader(ui, tr(ShellText::DemoLevelComplete), 38.0f * scale);
        const std::string_view result =
            trn(arena,
                ShellText::DemoLevelResult,
                solve_->moves,
                { { "level", level.name },
                  { "time", timeText(arena, solve_->seconds) } });
        const UiRect bounds = tree.rect(page.subtitle);
        ui.centeredText(
            bounds,
            result,
            uiTheme::mutedInk,
            menuKit::fittedTextSize(ui, result, 17.0f * scale, bounds.size.x));
    } else {
        page.drawHeader(
            ui, level.name, 38.0f * scale, list_.groups[place->group].name);
    }

    moveInOpinion(input.menu);

    // Its press and drag come before the controls' own.
    if (text_.draw(
            ui,
            "DemoOpinionText",
            tree.rect(written),
            { .placeholder = tr(ShellText::DemoOpinionPlaceholder),
              .textSize = 19.0f * scale,
              .highlighted = focus_ == Written,
              .wheel = input.wheel,
              .wheelPosition = input.wheelPosition })) {
        focus_ = Written;
    }
    if (!text_.focused()) blurTextField();

    std::array<UiControlRegion, ratings * 2 + 3> controls { };
    std::size_t count = 0;
    for (std::size_t value = 0; value < goodNodes.values.size(); ++value) {
        controls[count++] = { Good + value + 1,
                              tree.rect(goodNodes.values[value]) };
    }
    for (std::size_t value = 0; value < difficultNodes.values.size(); ++value) {
        controls[count++] = { Difficult + value + 1,
                              tree.rect(difficultNodes.values[value]) };
    }
    controls[count++] = { Written, tree.rect(written) };
    if (next) controls[count++] = { Next, tree.rect(nextNode) };
    controls[count++] = { AllLevels, tree.rect(levelsNode) };
    const auto interaction = ui.resolveControls(
        "DemoOpinion",
        std::span(controls).first(count),
        focus_,
        { .activate = input.menu.confirm });
    focus_ = interaction.focused;
    if (focus_ == Written && input.menu.confirm) text_.focus();

    const auto question =
        [&](UiLayoutNode node, std::string_view text, std::string_view hint) {
            const UiRect bounds = tree.rect(node);
            const float hintSize = 16.0f * scale;
            const float hintWidth = ui.measureText(hint, hintSize).x;
            menuKit::leadingText(
                ui,
                bounds,
                text,
                uiTheme::ink,
                21.0f * scale,
                2.0f * scale,
                bounds.size.x - hintWidth - 16.0f * scale);
            menuKit::trailingText(
                ui, bounds, hint, uiTheme::mutedInk, hintSize, 2.0f * scale);
        };
    const auto drawRating = [&](const RatingNodes& nodes,
                                UiControlId firstControl,
                                std::optional<int>& rating) {
        for (int value = DemoOpinion::lowestRating; value <= ratings; ++value) {
            const UiControlId id =
                firstControl + static_cast<UiControlId>(value);
            const UiRect bounds =
                tree.rect(nodes.values[static_cast<std::size_t>(value - 1)]);
            const auto face = uiControls::drawButtonSurface(
                ui,
                interaction,
                id,
                bounds,
                { .selected = rating == value, .choice = true },
                scale);
            ui.centeredText(
                bounds, joinText(arena, { value }), face.ink, 24.0f * scale);
            if (interaction.activated != id) continue;
            // The same again takes it back.
            rating = rating == value ? std::nullopt : std::optional(value);
            opinionChanged_ = true;
            sounds_.push(UiSound::Adjust);
        }
    };
    question(
        goodNodes.question,
        tr(ShellText::DemoHowGood),
        tr(ShellText::DemoHowGoodScale));
    drawRating(goodNodes, Good, opinion_.good);
    question(
        difficultNodes.question,
        tr(ShellText::DemoHowDifficult),
        tr(ShellText::DemoHowDifficultScale));
    drawRating(difficultNodes, Difficult, opinion_.difficult);
    question(writtenLabel, tr(ShellText::DemoWhatDoYouThink), { });

    if (next &&
        uiControls::button(
            ui,
            interaction,
            Next,
            tree.rect(nextNode),
            tr(ShellText::DemoNextLevel),
            ButtonTone::Accent,
            scale)) {
        blurTextField();
        return demo::Play { *next };
    }
    if (uiControls::button(
            ui,
            interaction,
            AllLevels,
            tree.rect(levelsNode),
            tr(solve_ ? ShellText::DemoAllLevels : ShellText::DemoDone),
            next ? ButtonTone::Normal : ButtonTone::Accent,
            scale)) {
        openLevels(opinion_.level);
    }
    return std::nullopt;
}

} // namespace sokoban
