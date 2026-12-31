#include "engine/ui/UiTextCaret.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace sokoban::textCaret {

CaretHit hitCaret(const TextLayout& layout, float x)
{
    CaretHit hit;
    float distance = std::numeric_limits<float>::infinity();
    const auto consider = [&](float edge, CaretHit candidate) {
        const float candidateDistance = std::abs(x - edge);
        if (candidateDistance < distance) {
            distance = candidateDistance;
            hit = candidate;
        }
    };
    for (const TextCaretSpan& span : layout.caretSpans) {
        const auto [left, right] = std::minmax(span.startX, span.endX);
        // Adjacent visual spans at a bidi boundary can share a coordinate
        // while mapping to different logical offsets. Use the clicked span.
        if (x >= left && x < right) {
            return std::abs(x - span.startX) <= std::abs(x - span.endX)
                ? CaretHit { span.start, false }
                : CaretHit { span.end, true };
        }
        consider(span.startX, { span.start, false });
        consider(span.endX, { span.end, true });
    }
    return hit;
}

float caretX(const TextLayout& layout, std::size_t offset, bool preferTrailing)
{
    std::optional<float> leading;
    std::optional<float> trailing;
    for (const TextCaretSpan& span : layout.caretSpans) {
        if (span.start == offset) leading = span.startX;
        // Composition may combine with adjacent committed text into a single
        // grapheme. Its internal selection shares the grapheme's trailing edge.
        if (span.start < offset && offset <= span.end) trailing = span.endX;
    }
    return preferTrailing ? trailing.value_or(leading.value_or(0.0f))
                          : leading.value_or(trailing.value_or(0.0f));
}

std::string_view displayText(
    const UiTextEdit& edit,
    bool preedit,
    std::string& scratch)
{
    if (!preedit) return edit.text();
    const UiTextRange replaced = edit.selection();
    const std::string_view committed = edit.text();
    scratch.assign(committed.substr(0, replaced.start));
    scratch.append(edit.composition().text);
    scratch.append(committed.substr(replaced.end));
    return scratch;
}

void drawTextRange(
    UiContext& ui,
    const TextLayout& layout,
    UiTextRange bytes,
    Vec2 origin,
    float height,
    Vec4 color)
{
    if (bytes.start == bytes.end) return;
    std::optional<float> segmentStart;
    float segmentEnd = 0.0f;
    const auto flush = [&] {
        if (!segmentStart) return;
        ui.rect(
            { { origin.x + *segmentStart, origin.y },
              { segmentEnd - *segmentStart, height } },
            color);
        segmentStart.reset();
    };
    for (const TextCaretSpan& span : layout.caretSpans) {
        if (span.start >= bytes.end || span.end <= bytes.start) {
            flush();
            continue;
        }
        const auto [left, right] = std::minmax(span.startX, span.endX);
        if (!segmentStart || left > segmentEnd + 0.01f) {
            flush();
            segmentStart = left;
            segmentEnd = right;
        } else {
            segmentEnd = std::max(segmentEnd, right);
        }
    }
    flush();
}

} // namespace sokoban::textCaret
