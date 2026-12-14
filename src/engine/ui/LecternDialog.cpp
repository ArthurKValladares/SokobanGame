#include "engine/ui/LecternDialog.hpp"

#include "engine/text/CommonText.hpp"
#include "engine/text/ShellText.hpp"
#include "engine/ui/LecternConfig.hpp"
#include "engine/ui/SelectorPrompt.hpp"
#include "engine/ui/TextLayout.hpp"
#include "engine/ui/UiControls.hpp"
#include "engine/ui/UiTheme.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sokoban {

namespace {

// Zero disables either bound, and the minimum wins when the two cross. The
// bounds arrive as parameters because the tunables behind them are
// compile-time constants in builds without developer tools, where a branch
// on one directly is a constant condition (MSVC C4127).
float boundedFontSize(float proportional, float minimum, float maximum)
{
    float size = std::max(proportional, minimum);
    if (maximum > 0.0f) {
        size = std::min(size, std::max(minimum, maximum));
    }
    return size;
}

} // namespace

void LecternDialog::turnPage(bool previous, bool next)
{
    if (previous == next) return;
    const std::size_t oldPage = page_;
    if (previous && page_ > 0) --page_;
    if (next && page_ + 1 < pageCount_) ++page_;
    if (page_ != oldPage) sounds_.push(UiSound::PageTurn);
}

std::vector<std::string> LecternDialog::wrapText(
    std::string_view text,
    float width,
    const std::function<float(std::string_view)>& measure)
{
    return wrapTextLines(text, width, measure);
}

void LecternDialog::rebuildLines(
    UiContext& ui,
    std::string_view text,
    float width,
    float fontSize,
    const PromptContext& context)
{
    lines_.clear();
    std::vector<Run> line;
    float used = 0.0f;
    std::string whitespace;
    const auto finishLine = [&] {
        lines_.push_back(std::move(line));
        line.clear();
        used = 0.0f;
        whitespace.clear();
    };
    const auto appendRun = [&](Run run) {
        if (!run.glyph && !line.empty() && !line.back().glyph &&
            line.back().error == run.error && line.back().scale == run.scale) {
            used -= line.back().width;
            line.back().text += run.text;
            line.back().width =
                ui.measureText(line.back().text, fontSize * run.scale).x;
            used += line.back().width;
        } else {
            used += run.width;
            line.push_back(std::move(run));
        }
    };
    const auto appendWhitespace = [&] {
        if (!line.empty() && !whitespace.empty()) {
            const float spaceWidth = ui.measureText(whitespace, fontSize).x;
            appendRun({ .text = whitespace, .width = spaceWidth });
        }
        whitespace.clear();
    };
    const auto appendWord = [&](std::string_view word, bool error) {
        const float wordWidth = ui.measureText(word, fontSize).x;
        const float spaceWidth =
            line.empty() ? 0.0f : ui.measureText(whitespace, fontSize).x;
        if (!line.empty() &&
            used + spaceWidth + std::min(wordWidth, width) > width)
            finishLine();
        appendWhitespace();
        if (wordWidth <= width) {
            appendRun({ .text = std::string(word),
                        .width = wordWidth,
                        .error = error });
            return;
        }
        // Oversized text and error messages can split; key combinations stay
        // atomic.
        std::size_t offset = 0;
        const auto boundaries = textBoundaries(word);
        while (offset < word.size()) {
            std::size_t count = 0;
            float extent = 0.0f;
            for (const TextBoundary boundary : boundaries) {
                if (boundary.end <= offset) continue;
                const float measured =
                    ui.measureText(
                          word.substr(offset, boundary.end - offset), fontSize)
                        .x;
                if (used + measured > width) break;
                extent = measured;
                count = boundary.end - offset;
            }
            if (count == 0 && !line.empty()) {
                finishLine();
                continue;
            }
            if (count == 0) {
                const auto next = std::ranges::find_if(
                    boundaries, [&](TextBoundary b) { return b.end > offset; });
                count = next->end - offset;
                extent = ui.measureText(word.substr(offset, count), fontSize).x;
            }
            appendRun({ .text = std::string(word.substr(offset, count)),
                        .width = extent,
                        .error = error });
            offset += count;
            if (offset < word.size()) finishLine();
        }
    };
    const auto appendText = [&](std::string_view value, bool error) {
        std::size_t position = 0;
        while (position < value.size()) {
            if (value[position] == ' ' || value[position] == '\t') {
                whitespace += value[position++];
            } else {
                const std::size_t end = value.find_first_of(" \t", position);
                const std::size_t count = end == std::string_view::npos
                    ? value.size() - position
                    : end - position;
                appendWord(value.substr(position, count), error);
                position += count;
            }
        }
    };
    const auto appendBinding = [&](const InputBinding& binding) {
        std::vector<Run> parts;
        const auto appendPart = [&](const InputBinding& part) {
            const auto glyph = context.prompts
                ? context.prompts->glyphForBinding(part, context.gamepad)
                : std::nullopt;
            if (glyph) {
                parts.push_back(
                    { .glyph = glyph, .width = fontSize * glyph->aspectRatio });
            } else {
                const std::string label = "[" + bindingDisplayName(part) + "]";
                parts.push_back({ .text = label,
                                  .width = ui.measureText(label, fontSize).x });
            }
        };
        if (const auto* key = std::get_if<KeyboardBinding>(&binding)) {
            for (const KeyModifier modifier :
                 { keyModifierCtrl, keyModifierShift, keyModifierAlt }) {
                if ((key->modifiers & modifier) == 0U) continue;
                const std::string scancode = modifier == keyModifierCtrl
                    ? "Left Ctrl"
                    : modifier == keyModifierShift ? "Left Shift"
                                                   : "Left Alt";
                appendPart(KeyboardBinding { scancode });
                parts.push_back(
                    { .text = "+", .width = ui.measureText("+", fontSize).x });
            }
            appendPart(KeyboardBinding { key->scancode });
        } else {
            appendPart(binding);
        }
        float extent = 0.0f;
        for (const Run& part : parts)
            extent += part.width;
        if (extent > width) {
            const float fit = width / extent;
            for (Run& part : parts) {
                part.width *= fit;
                part.scale = fit;
            }
            extent = width;
        }
        const float spaceWidth =
            line.empty() ? 0.0f : ui.measureText(whitespace, fontSize).x;
        if (!line.empty() && used + spaceWidth + extent > width) finishLine();
        appendWhitespace();
        for (Run& part : parts)
            appendRun(std::move(part));
    };

    std::size_t paragraph = 0;
    do {
        const auto separator = findTextLineBreak(text.substr(paragraph));
        const auto part = text.substr(
            paragraph, separator ? separator->offset : std::string_view::npos);
        std::size_t position = 0;
        while (position < part.size()) {
            const std::size_t begin = part.find("<!", position);
            if (begin == std::string_view::npos) {
                appendText(part.substr(position), false);
                break;
            }
            appendText(part.substr(position, begin - position), false);
            const std::size_t end = part.find("!>", begin + 2);
            if (end == std::string_view::npos) {
                appendText(tr(ShellText::LecternInvalidTag), true);
                break;
            }
            const std::string_view name =
                part.substr(begin + 2, end - begin - 2);
            const auto action = findInputAction(name);
            const InputBinding* binding = action && context.bindings
                ? SelectorPrompt::bindingView(
                      *context.bindings, *action, context.deviceClass)
                : nullptr;
            if (!action)
                appendText(
                    trf(ShellText::LecternUnknownAction, { { "name", name } }),
                    true);
            else if (!binding)
                appendText(
                    trf(ShellText::LecternUnboundAction, { { "name", name } }),
                    true);
            else
                appendBinding(*binding);
            position = end + 2;
        }
        finishLine();
        if (!separator) break;
        paragraph += separator->offset + separator->length;
    } while (paragraph <= text.size());
}

void LecternDialog::draw(UiContext& ui, Vec2 viewport, std::string_view text)
{
    draw(ui, viewport, text, {});
}

void LecternDialog::draw(
    UiContext& ui,
    Vec2 viewport,
    std::string_view text,
    const PromptContext& context,
    float uiScale)
{
    const float baseScale = std::min(viewport.x / 836.0f, viewport.y / 720.0f);
    // Let the page reflow before reducing the requested type size. The
    // minimum sheet still has room for navigation and a full line of text.
    const float scale = std::min({baseScale * uiScale, viewport.x / 620.0f, viewport.y / 350.0f});
    if (scale <= 0.0f) return;
    const float pageWidth = std::min(720.0f * scale, viewport.x - 24.0f * scale);
    const float maxHeight = std::min(452.0f * scale, viewport.y - 20.0f * scale);
    const float padding = 44.0f * scale;
    const float headerHeight = 95.0f * scale;
    const float footerHeight = 76.0f * scale;
    const std::string_view contents =
        text.empty() ? tr(ShellText::LecternEmpty) : text;
    const float width = pageWidth - padding * 2.0f;
    // Keep the reading text proportional to the box, including on larger
    // displays.
    const float fontSize = boundedFontSize(
        32.0f * scale,
        config::lecternMinimumFontSize,
        config::lecternMaximumFontSize);
    const float lineHeight = fontSize * 1.34f;
    const bool bindingsChanged = context.bindings
        ? !cachedBindings_ || *cachedBindings_ != *context.bindings
        : cachedBindings_.has_value();
    const auto theme = context.prompts
        ? context.prompts->themeForGamepad(context.gamepad)
        : InputPromptTheme::Generic;
    if (contents != cachedText_ || width != cachedWidth_ ||
        fontSize != cachedFontSize_ || bindingsChanged ||
        context.prompts != cachedPrompts_ ||
        context.deviceClass != cachedDeviceClass_ || theme != cachedTheme_ ||
        context.gamepad.type != cachedGamepadType_ ||
        context.gamepad.faceButtonLabels != cachedFaceButtonLabels_) {
        cachedText_ = contents;
        cachedWidth_ = width;
        cachedFontSize_ = fontSize;
        cachedBindings_ = context.bindings
            ? std::optional<InputBindings>(*context.bindings)
            : std::nullopt;
        cachedPrompts_ = context.prompts;
        cachedDeviceClass_ = context.deviceClass;
        cachedTheme_ = theme;
        cachedGamepadType_ = context.gamepad.type;
        cachedFaceButtonLabels_ = context.gamepad.faceButtonLabels;
        rebuildLines(ui, contents, width, fontSize, context);
    }
    const std::size_t perPage = static_cast<std::size_t>(std::max(
        1.0f,
        std::floor((maxHeight - headerHeight - footerHeight) / lineHeight)));
    pageCount_ =
        std::max(std::size_t { 1 }, (lines_.size() + perPage - 1) / perPage);
    page_ = std::min(page_, pageCount_ - 1);

    // Short notes sit on a smaller sheet. Keep all sheets of a longer
    // message the same height so the buttons stay put between page turns.
    const float bodyHeight =
        static_cast<float>(std::min(lines_.size(), perPage)) * lineHeight;
    const Vec2 size { pageWidth,
                      std::min(
                          viewport.y - 20.0f * scale,
                          headerHeight + std::max(bodyHeight, 84.0f * scale) +
                              footerHeight) };
    const UiRect panel { (viewport - size) * 0.5f, size };
    ui.rect({ {}, viewport }, uiTheme::veil);
    ui.panel(panel, UiPanelPattern::Diamonds);
    const Vec2 spine = panel.position + Vec2 { 60, 50 } * scale;
    for (const float side : { -1.0f, 1.0f }) {
        const Vec2 top = spine + Vec2 { side * 13.0f, -4.0f } * scale;
        const Vec2 bottom = top + Vec2 { 0, 14 } * scale;
        ui.line(spine, top, uiTheme::brass, 1.6f * scale);
        ui.line(top, bottom, uiTheme::brass, 1.6f * scale);
        ui.line(
            bottom,
            spine + Vec2 { 0, 14 } * scale,
            uiTheme::brass,
            1.6f * scale);
    }
    ui.line(
        spine, spine + Vec2 { 0, 14 } * scale, uiTheme::brass, 1.6f * scale);
    ui.heading(
        panel.position + Vec2 { 88, 31 } * scale,
        tr(ShellText::LecternTitle),
        uiTheme::ink,
        33.0f * scale);
    ui.divider(
        { panel.position + Vec2 { padding, 81.0f * scale }, { width, scale } });
    ui.pushClip({ panel.position + Vec2 { padding, headerHeight },
                  { width, size.y - headerHeight - footerHeight } });
    for (std::size_t i = 0; i < perPage && page_ * perPage + i < lines_.size();
         ++i) {
        float x = panel.position.x + padding;
        const float y = panel.position.y + headerHeight +
            static_cast<float>(i) * lineHeight;
        for (const Run& run : lines_[page_ * perPage + i]) {
            const float runSize = fontSize * run.scale;
            const Vec2 position { x, y + (fontSize - runSize) * 0.5f };
            if (run.glyph) {
                const UiInlineRun inlineRun { .texture = run.glyph->texture,
                                              .uvRect = run.glyph->uvRect,
                                              .iconAspectRatio =
                                                  run.glyph->aspectRatio };
                ui.inlineText(
                    position,
                    std::span(&inlineRun, 1),
                    uiTheme::accent,
                    runSize);
            } else {
                ui.text(
                    position,
                    run.text,
                    run.error ? uiTheme::danger : uiTheme::ink,
                    runSize);
            }
            x += run.width;
        }
    }
    ui.popClip();
    const float footer = panel.position.y + size.y - 60.0f * scale;
    ui.divider({ { panel.position.x + padding, footer - 8.0f * scale },
                 { width, scale } });
    if (pageCount_ > 1) {
        const bool previous = uiControls::button(
            ui,
            { { panel.position.x + padding, footer },
              { 100.0f * scale, 36.0f * scale } },
            tr(CommonText::Previous),
            { .tone = page_ + 1 == pageCount_ ? uiControls::ButtonTone::Accent
                                              : uiControls::ButtonTone::Normal,
              .enabled = page_ > 0,
              .contentScale = scale });
        const bool next = uiControls::button(
            ui,
            { { panel.position.x + padding + 110.0f * scale, footer },
              { 90.0f * scale, 36.0f * scale } },
            tr(CommonText::Next),
            { .tone = uiControls::ButtonTone::Accent,
              .enabled = page_ + 1 < pageCount_,
              .contentScale = scale });
        turnPage(previous, next);
        const std::string page =
            std::to_string(page_ + 1) + " / " + std::to_string(pageCount_);
        ui.text(
            { panel.position.x + padding + 215.0f * scale,
              footer + 7.0f * scale },
            page,
            uiTheme::mutedInk,
            18.0f * scale);
    }
    const std::string_view hint = tr(ShellText::LecternMoveAway);
    const float hintSize = 18.0f * scale;
    const Vec2 measured = ui.measureText(hint, hintSize);
    const float mid = footer + 18.0f * scale;
    const float hintX = panel.position.x + size.x - padding - measured.x;
    // Movement dismisses the sheet. This inline cue also appears when a
    // short passage needs no page-turn buttons.
    uiControls::latticeMark(ui, { hintX - 13.0f * scale, mid },
                            10.0f * scale, uiTheme::brass);
    ui.text({ hintX, mid - measured.y * 0.5f }, hint, uiTheme::mutedInk, hintSize);
}

} // namespace sokoban
