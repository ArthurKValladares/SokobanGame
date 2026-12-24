#pragma once

// Finds text in what a UI frame drew, which holds glyphs and not strings.

#include "engine/ui/FontAtlas.hpp"
#include "engine/ui/Ui.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

namespace sokoban::uiTextSearch {

struct Glyph {
    uint32_t curves;
    Vec2 uv;
    UiRect rect;
    float size;
};

inline std::vector<Glyph> glyphs(const UiContext& ui)
{
    std::vector<Glyph> result;
    for (const auto& command : ui.drawData().commands) {
        if (command.kind == UiDrawKind::FontGlyph)
            result.push_back({ command.glyphCurveOffset,
                               command.uvRect.position,
                               command.rect,
                               command.fontSize });
    }
    return result;
}

// Where the first glyph of `text` is, for the copy that was drawn last.
inline std::optional<Vec2> find(
    const UiContext& ui,
    const FontAtlas& font,
    std::string_view text)
{
    const auto drawn = glyphs(ui);
    std::set<float> sizes;
    for (const auto& glyph : drawn) sizes.insert(glyph.size);
    std::optional<std::size_t> last;
    for (const float size : sizes) {
        // A glyph has one image for each quarter of a pixel it can start at,
        // and every glyph of a line rounds to its own.
        std::array<std::vector<Glyph>, 4> phases;
        for (std::size_t phase = 0; phase < phases.size(); ++phase) {
            UiContext scratch(font);
            scratch.beginFrame({ 4000.0f, 200.0f }, {});
            scratch.text(
                { 10.0f + 0.25f * static_cast<float>(phase), 10.0f },
                text,
                { 1, 1, 1, 1 },
                size);
            scratch.endFrame();
            phases[phase] = glyphs(scratch);
        }
        const auto& wanted = phases.front();
        if (wanted.empty()) continue;
        for (std::size_t at = 0; at + wanted.size() <= drawn.size(); ++at) {
            bool same = true;
            for (std::size_t i = 0; i < wanted.size() && same; ++i) {
                const auto& glyph = drawn[at + i];
                // The advance from the first glyph tells spaces apart.
                const float advance =
                    glyph.rect.position.x - drawn[at].rect.position.x;
                const float expected =
                    wanted[i].rect.position.x - wanted[0].rect.position.x;
                same = glyph.size == size &&
                    std::abs(advance - expected) < 1.6f &&
                    std::ranges::any_of(phases, [&](const auto& phase) {
                           return phase[i].curves == glyph.curves &&
                               phase[i].uv == glyph.uv;
                       });
            }
            if (same && (!last || at > *last)) last = at;
        }
    }
    if (!last) return std::nullopt;
    const auto& rect = drawn[*last].rect;
    return rect.position + rect.size * 0.5f;
}

} // namespace sokoban::uiTextSearch
