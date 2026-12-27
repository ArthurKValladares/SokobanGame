#include "engine/ui/MakerViewParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/UiControls.hpp"

#include <algorithm>
#include <cmath>

// Below a solution that is shown: its moves, and the buttons to go through them.
namespace sokoban::makerView {
namespace {

constexpr float trackTop = 12.0f;
constexpr float trackHeight = 26.0f;
constexpr float buttonTop = 47.0f;
constexpr float buttonWidth = 44.0f;
constexpr float buttonHeight = 32.0f;
constexpr float buttonGap = 6.0f;
constexpr float widestCell = 34.0f;
// Below this, a move is only a part of the line.
constexpr float narrowestCell = 10.0f;

std::string_view moveIcon(char key)
{
    switch (key) {
    case 'U': return "move-up";
    case 'D': return "move-down";
    case 'L': return "move-left";
    case 'R': return "move-right";
    default: return {};
    }
}

// A cell for the start, and one for the board after each move.
struct Track {
    UiRect bounds;
    std::size_t cells;

    [[nodiscard]] float cellWidth() const { return bounds.size.x / static_cast<float>(cells); }
    [[nodiscard]] UiRect cell(std::size_t index) const
    {
        const float width = cellWidth();
        return { { bounds.position.x + width * static_cast<float>(index), bounds.position.y },
                 { width, bounds.size.y } };
    }
    [[nodiscard]] std::size_t at(float x) const
    {
        const float cell = std::floor((x - bounds.position.x) / cellWidth());
        return static_cast<std::size_t>(std::clamp(cell, 0.0f, static_cast<float>(cells - 1)));
    }
};

Track trackOf(const MakerLayout& layout, const MakerTimeline& timeline)
{
    const float scale = layout.scale;
    const UiRect bar = layout.footer;
    const std::size_t cells = timeline.moves.size() + 1;
    const float width = std::clamp(
        widestCell * scale * static_cast<float>(cells), 1.0f, std::max(1.0f, bar.size.x - 2.0f * margin * scale));
    return { { { bar.position.x + (bar.size.x - width) * 0.5f, bar.position.y + trackTop * scale },
               { width, trackHeight * scale } },
             cells };
}

void drawCells(UiContext& ui, const Track& track, const MakerTimeline& timeline, float scale)
{
    for (std::size_t index = 0; index < track.cells; ++index) {
        const UiRect cell = track.cell(index);
        const UiRect face { cell.position + Vec2 { scale, 0.0f }, cell.size - Vec2 { 2.0f * scale, 0.0f } };
        const bool now = index == timeline.made;
        const Vec4 fill = now ? uiTheme::brass : index < timeline.made ? uiTheme::accent : uiTheme::paperShade;
        const Vec4 mark = index <= timeline.made ? uiTheme::onAccent : ink;
        ui.rect(face, fill, 3.0f * scale);
        const Vec2 center = cell.position + cell.size * 0.5f;
        if (index == 0) {
            const float dot = 5.0f * scale;
            ui.rect({ center - Vec2 { dot, dot } * 0.5f, { dot, dot } }, mark, dot * 0.5f);
        } else {
            const char key = timeline.moves[index - 1];
            if (const auto icon = moveIcon(key); !icon.empty()) {
                const float size = std::min(16.0f * scale, face.size.x);
                ui.svgIcon({ center - Vec2 { size, size } * 0.5f, { size, size } }, icon, mark);
            } else {
                ui.centeredText(face, std::string_view(&timeline.moves[index - 1], 1), mark,
                    std::min(14.0f * scale, cell.size.x));
            }
        }
        if (!now && ui.hovered(cell)) {
            const float rule = 2.0f * scale;
            ui.rect({ { face.position.x, cell.position.y + cell.size.y + scale }, { face.size.x, rule } },
                uiTheme::brass);
        }
    }
}

// Too many moves for a cell each.
void drawLine(UiContext& ui, const Track& track, const MakerTimeline& timeline, float scale)
{
    ui.paperRect(track.bounds, uiTheme::paperShade, UiPaper::Inset, scale);
    const UiRect now = track.cell(timeline.made);
    const float middle = now.position.x + now.size.x * 0.5f;
    ui.paperRect({ track.bounds.position, { middle - track.bounds.position.x, track.bounds.size.y } },
        uiTheme::accent, UiPaper::Inset, scale);
    const float knob = 6.0f * scale;
    ui.rect({ { middle - knob * 0.5f, track.bounds.position.y - 3.0f * scale },
              { knob, track.bounds.size.y + 6.0f * scale } },
        uiTheme::brass, 2.0f * scale);
}

} // namespace

TimelineButtons timelineButtons(const MakerLayout& layout, const MakerTimeline& timeline)
{
    const bool atStart = timeline.made == 0;
    const bool atEnd = timeline.made == timeline.moves.size();
    TimelineButtons buttons { {
        { MakerCommand::ShowSolutionStart, "playback-start", {}, !atStart || timeline.playing },
        { MakerCommand::StepSolutionBack, "playback-back", {}, !atStart },
        { MakerCommand::PlayOrPauseSolution, timeline.playing ? "playback-pause" : "playback-play", {}, true },
        { MakerCommand::StepSolutionForward, "playback-forward", {}, !atEnd },
        { MakerCommand::ShowSolutionEnd, "playback-end", {}, !atEnd || timeline.playing },
    } };
    const float scale = layout.scale;
    const float width = static_cast<float>(buttons.size()) * (buttonWidth + buttonGap) - buttonGap;
    float left = layout.footer.position.x + (layout.footer.size.x - width * scale) * 0.5f;
    for (auto& button : buttons) {
        button.bounds = { { left, layout.footer.position.y + buttonTop * scale },
                          Vec2 { buttonWidth, buttonHeight } * scale };
        left += (buttonWidth + buttonGap) * scale;
    }
    return buttons;
}

MakerPlaytestAction drawTimeline(UiContext& ui, const MakerLayout& layout, const MakerTimeline& timeline,
    const TimelineButtons& buttons, const UiInteraction& interaction)
{
    const float scale = layout.scale;
    const UiRect bar = layout.footer;
    MakerPlaytestAction action;
    ui.paperRect(bar, chrome, UiPaper::Strip, scale);
    ui.pushClip(bar);
    ui.divider({ bar.position, { bar.size.x, scale } });

    const Track track = trackOf(layout, timeline);
    if (track.cellWidth() >= narrowestCell * scale) drawCells(ui, track, timeline, scale);
    else drawLine(ui, track, timeline, scale);
    if (const auto pointer = ui.dragPosition("Solution Timeline", track.bounds)) {
        const std::size_t made = track.at(pointer->x);
        if (made != timeline.made || timeline.playing) action = { MakerCommand::ShowSolutionMove, made };
    }

    for (const auto& button : buttons) {
        const auto id = commandId(button.command);
        const auto face = uiControls::drawButtonSurface(ui, interaction, id, button.bounds, {
            .tone = button.command == MakerCommand::PlayOrPauseSolution
                ? uiControls::ButtonTone::Accent : uiControls::ButtonTone::Normal,
            .enabled = button.enabled,
        }, scale);
        const Vec2 size = Vec2 { 16.0f, 16.0f } * scale;
        ui.svgIcon({ button.bounds.position + (button.bounds.size - size) * 0.5f, size }, button.icon, face.ink);
        if (button.enabled && interaction.activated == id) action = { button.command };
    }

    const UiRect first = buttons.front().bounds;
    const float labelLeft = bar.position.x + margin * scale;
    const UiRect label { { labelLeft, first.position.y },
                         { std::max(0.0f, first.position.x - 10.0f * scale - labelLeft), first.size.y } };
    const float textSize = 16.0f * scale;
    ui.pushClip(label);
    ui.text({ label.position.x, label.position.y + (label.size.y - textSize * 1.2f) * 0.5f },
        trf(ui.frameArena(), MakerText::MoveOfSolution,
            { { "number", static_cast<int>(timeline.made) },
              { "total", static_cast<int>(timeline.moves.size()) } }),
        ink, textSize);
    ui.popClip();
    ui.popClip();
    return action;
}

} // namespace sokoban::makerView
