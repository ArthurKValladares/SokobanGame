#include "engine/ui/UiTextArea.hpp"

#include "engine/ui/UiTextCaret.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <utility>

namespace sokoban {
namespace {

constexpr float referenceTextSize = UiTextAreaOptions { }.textSize;
constexpr float scrollbarWidth = 8.0f;

} // namespace

void UiTextArea::setText(std::string_view text)
{
    edit_.setText(text);
    shownCaret_ = edit_.caret();
    aimX_.reset();
    scroll_ = { };
}

void UiTextArea::blur()
{
    focused_ = false;
    caret_ = { };
    edit_.clearComposition();
}

void UiTextArea::hide()
{
    blur();
    hitBounds_ = { };
    pressHandled_ = false;
}

UiTextArea::Metrics UiTextArea::metrics(UiContext& ui) const
{
    const float scale = textSize_ / referenceTextSize;
    const Vec2 padding = Vec2 { 11.0f, 8.0f } * scale;
    const float track = scrollbarWidth * scale;
    return {
        // The scrollbar has its place also without anything to scroll, so
        // that the text does not wrap differently when it appears.
        .content = { bounds_.position + padding,
                     { std::max(
                           1.0f, bounds_.size.x - padding.x * 2.0f - track),
                       std::max(1.0f, bounds_.size.y - padding.y * 2.0f) } },
        .track = { { bounds_.position.x + bounds_.size.x - track - 3.0f * scale,
                     bounds_.position.y + padding.y },
                   { track,
                     std::max(1.0f, bounds_.size.y - padding.y * 2.0f) } },
        .lineHeight = ui.layoutText(" ", textSize_, TextLayoutPurpose::Editing)
                          .lineHeight,
    };
}

void UiTextArea::wrap(UiContext& ui, std::string_view text, float width)
{
    if (!lines_.empty() && wrapped_ == text && wrappedWidth_ == width &&
        wrappedSize_ == textSize_)
        return;
    wrapped_ = text;
    wrappedWidth_ = width;
    wrappedSize_ = textSize_;
    lines_.clear();
    const auto measure = [&](std::string_view part) {
        // A space at the end of a line does not need to fit.
        const std::size_t last = part.find_last_not_of(' ');
        part = part.substr(0, last == std::string_view::npos ? 0 : last + 1);
        return part.empty()
            ? 0.0f
            : ui.layoutText(part, textSize_, TextLayoutPurpose::Editing)
                  .extent.x;
    };
    std::size_t start = 0;
    while (true) {
        const std::size_t end =
            std::min(wrapped_.find('\n', start), wrapped_.size());
        do {
            const std::string_view paragraph =
                std::string_view(wrapped_).substr(start, end - start);
            const std::size_t length = paragraph.empty()
                ? 0
                : wrappedLineLength(paragraph, width, measure);
            lines_.push_back({ start, start + length });
            start += length;
        } while (start < end);
        if (end == wrapped_.size()) break;
        start = end + 1;
    }
}

std::size_t UiTextArea::lineAt(std::size_t offset) const
{
    const auto after =
        std::ranges::upper_bound(lines_, offset, { }, &UiTextRange::start);
    return after == lines_.begin()
        ? 0
        : static_cast<std::size_t>(after - lines_.begin()) - 1;
}

std::string_view UiTextArea::lineText(std::size_t line) const
{
    return std::string_view(wrapped_).substr(
        lines_[line].start, lines_[line].end - lines_[line].start);
}

const TextLayout& UiTextArea::lineLayout(UiContext& ui, std::size_t line) const
{
    return ui.layoutText(lineText(line), textSize_, TextLayoutPurpose::Editing);
}

float UiTextArea::caretX(UiContext& ui, std::size_t offset) const
{
    const std::size_t line = lineAt(offset);
    return lines_[line].empty()
        ? 0.0f
        : textCaret::caretX(
              lineLayout(ui, line), offset - lines_[line].start, false);
}

std::size_t UiTextArea::offsetAt(UiContext& ui, std::size_t line, float x) const
{
    const UiTextRange range = lines_[line];
    if (range.empty()) return range.start;
    return std::min(
        range.start + textCaret::hitCaret(lineLayout(ui, line), x).offset,
        lineEnd(line));
}

std::size_t UiTextArea::lineEnd(std::size_t line) const
{
    const UiTextRange range = lines_[line];
    // The end of a line that goes on is where the next line starts, so the
    // last place on this one is before the character it ends with.
    const bool goesOn =
        line + 1 < lines_.size() && lines_[line + 1].start == range.end;
    return goesOn ? edit_.previousBoundary(range.end) : range.end;
}

void UiTextArea::placeCaret(UiContext& ui, Vec2 pointer, bool extend)
{
    if (textSize_ <= 0.0f) return;
    edit_.clearComposition();
    const Metrics area = metrics(ui);
    wrap(ui, edit_.text(), area.content.size.x);
    const float row = (pointer.y - area.content.position.y + scroll_.offset()) /
        area.lineHeight;
    const auto line = static_cast<std::size_t>(
        std::clamp(row, 0.0f, static_cast<float>(lines_.size() - 1)));
    edit_.setCaret(
        offsetAt(ui, line, pointer.x - area.content.position.x), extend);
}

void UiTextArea::moveBetweenLines(UiContext& ui)
{
    while (const auto move = edit_.takeLineMove()) {
        const std::size_t line = lineAt(edit_.caret());
        std::size_t target = edit_.caret();
        std::optional<float> aim;
        switch (move->movement) {
        case UiTextLineMovement::Start:
            target = lines_[line].start;
            break;
        case UiTextLineMovement::End:
            target = lineEnd(line);
            break;
        case UiTextLineMovement::Up:
        case UiTextLineMovement::Down: {
            const bool up = move->movement == UiTextLineMovement::Up;
            aim = aimX_ && aimedCaret_ == edit_.caret()
                ? *aimX_
                : caretX(ui, edit_.caret());
            if (up)
                target = line == 0 ? 0 : offsetAt(ui, line - 1, *aim);
            else
                target = line + 1 == lines_.size()
                    ? edit_.text().size()
                    : offsetAt(ui, line + 1, *aim);
            break;
        }
        }
        edit_.setCaret(target, move->extend);
        aimX_ = aim;
        aimedCaret_ = edit_.caret();
    }
}

bool UiTextArea::handlePress(UiContext& ui, Vec2 position, bool extendSelection)
{
    if (hitBounds_.size.x <= 0.0f || hitBounds_.size.y <= 0.0f) return false;
    pressHandled_ = true;
    if (ui.contains(hitBounds_, position)) {
        focused_ = true;
        if (!ui.contains(metrics(ui).track, position))
            placeCaret(ui, position, extendSelection);
        return true;
    }
    const bool wasFocused = focused_;
    blur();
    return wasFocused;
}

bool UiTextArea::draw(
    UiContext& ui,
    std::string_view id,
    UiRect bounds,
    const UiTextAreaOptions& options)
{
    bounds_ = bounds;
    hitBounds_ = ui.visibleRect(bounds);
    textSize_ = options.textSize;
    const bool pressHandled = std::exchange(pressHandled_, false);
    const Metrics area = metrics(ui);
    bool pressed = false;
    if (const auto press = ui.mousePressPosition()) {
        pressed = ui.contains(hitBounds_, *press);
        if (!pressHandled) {
            if (pressed)
                focused_ = true;
            else
                blur();
            if (pressed && !ui.contains(area.track, *press))
                placeCaret(ui, *press, false);
        }
    }

    const bool preedit = focused_ && !edit_.composition().text.empty();
    wrap(
        ui,
        textCaret::displayText(edit_, preedit, preeditText_),
        area.content.size.x);
    const float scale = textSize_ / referenceTextSize;
    ui.latticeSurface(
        bounds,
        uiTheme::field,
        focused_ || options.highlighted ? uiTheme::brass : uiTheme::rule,
        scale,
        UiPaper::Inset);

    const auto measureScroll = [&] {
        scroll_.setExtents(
            area.content.size.y,
            area.lineHeight * static_cast<float>(lines_.size()));
    };
    measureScroll();
    scroll_.scrollWheel(
        ui,
        bounds,
        options.wheel,
        options.wheelPosition,
        area.lineHeight * 2.0f);
    scroll_.drawScrollbar(ui, "TextAreaScrollbar", area.track);

    // The scrollbar comes first, because it lies on the text's surface.
    if (const auto drag =
            focused_ ? ui.dragPosition(id, bounds) : std::nullopt) {
        const bool outside = !ui.contains(bounds, *drag);
        if (lastDrag_ &&
            (outside || lastDrag_->x != drag->x || lastDrag_->y != drag->y)) {
            placeCaret(ui, *drag, true);
        }
        lastDrag_ = *drag;
    } else {
        lastDrag_.reset();
    }
    if (!preedit) moveBetweenLines(ui);

    UiTextRange selected = edit_.selection();
    UiTextRange composing;
    std::size_t caret = edit_.caret();
    if (preedit) {
        const UiTextComposition& composition = edit_.composition();
        composing = { selected.start,
                      selected.start + composition.text.size() };
        selected = { composing.start + composition.selection.start,
                     composing.start + composition.selection.end };
        caret = selected.end;
    }
    const std::size_t caretLine = lineAt(caret);
    if (focused_ && (std::exchange(shownCaret_, caret) != caret || preedit)) {
        const float top = static_cast<float>(caretLine) * area.lineHeight;
        scroll_.reveal(top, top + area.lineHeight);
    }

    ui.pushClip(area.content);
    const auto first =
        static_cast<std::size_t>(scroll_.offset() / area.lineHeight);
    for (std::size_t line = first; line < lines_.size(); ++line) {
        const Vec2 origin { area.content.position.x,
                            area.content.position.y +
                                static_cast<float>(line) * area.lineHeight -
                                scroll_.offset() };
        if (origin.y >= area.content.position.y + area.content.size.y) break;
        const UiTextRange range = lines_[line];
        if (range.empty()) continue;
        const TextLayout& layout = lineLayout(ui, line);
        const auto within = [&](UiTextRange bytes) {
            const std::size_t start =
                std::clamp(bytes.start, range.start, range.end) - range.start;
            const std::size_t end =
                std::clamp(bytes.end, range.start, range.end) - range.start;
            return UiTextRange { start, end };
        };
        if (focused_) {
            textCaret::drawTextRange(
                ui,
                layout,
                within(selected),
                origin,
                area.lineHeight,
                textCaret::selectionColor);
        }
        ui.drawTextLayout(origin, layout, uiTheme::ink, textSize_);
        textCaret::drawTextRange(
            ui,
            layout,
            within(composing),
            origin + Vec2 { 0.0f, area.lineHeight - 2.0f * scale },
            1.5f * scale,
            uiTheme::brass);
    }
    if (wrapped_.empty())
        ui.text(
            area.content.position,
            options.placeholder,
            uiTheme::mutedInk,
            textSize_);
    if (focused_) {
        const Vec2 position { area.content.position.x + caretX(ui, caret),
                              area.content.position.y +
                                  static_cast<float>(caretLine) *
                                      area.lineHeight -
                                  scroll_.offset() + scale };
        caret_ = ui.visibleRect(
            { position,
              { std::max(1.0f, 1.5f * scale),
                area.lineHeight - 2.0f * scale } });
        ui.rect(caret_, uiTheme::accent);
    }
    ui.popClip();
    return pressed;
}

} // namespace sokoban
