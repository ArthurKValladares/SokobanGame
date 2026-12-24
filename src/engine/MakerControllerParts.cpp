#include "engine/MakerControllerParts.hpp"

#include "engine/render/CameraConfig.hpp"
#include "engine/text/MakerText.hpp"

#include <charconv>
#include <cmath>

namespace sokoban::makerController {

std::optional<Plane> nearPlane(MakerHost& host, const DetachedCamera& detached)
{
    if (!detached.active()) return std::nullopt;
    const auto camera = host.sceneCamera();
    if (!camera || !camera->valid) return std::nullopt;
    return planeFromPointNormal(
        camera->position + camera->forward * config::freeCameraNearDistance,
        camera->forward);
}

MakerSession::StrokeMode strokeModeFor(const InputRouter::EditorInput& input)
{
    if (input.deleting) return MakerSession::StrokeMode::Delete;
    if (input.replaceLayer) return MakerSession::StrokeMode::Replace;
    return MakerSession::StrokeMode::Brush;
}

bool strokeErases(const MakerSession& maker, MakerSession::StrokeMode mode)
{
    return mode == MakerSession::StrokeMode::Delete ||
        (mode == MakerSession::StrokeMode::Brush &&
         maker.tool() == MakerSession::Tool::Erase);
}

std::optional<AreaMode> areaModeFor(MakerSession::Tool tool)
{
    switch (tool) {
    case MakerSession::Tool::SelectArea:
        return AreaMode::Rectangle;
    case MakerSession::Tool::FloodFill:
        return AreaMode::FloodFill;
    case MakerSession::Tool::PasteArea:
        return AreaMode::Paste;
    default:
        return std::nullopt;
    }
}

bool screenContains(const PuzzleEditor& editor, GridPosition3 cell)
{
    return inRectangle(
        cell, {}, editor.documentWidth(), editor.documentHeight());
}

std::optional<OverworldCell> overworldCellAt(
    const MakerSession& maker,
    GridPosition3 cell)
{
    const auto& layout = maker.overworldLayout();
    const OverworldSlot current = maker.currentScreenSlot();
    for (const auto& screen : layout.screens) {
        const GridPosition origin = layout.screenOrigin(screen.slot, current);
        if (!inRectangle(cell, origin, layout.screenWidth, layout.screenHeight))
            continue;
        const GridPosition local = xy(cell) - origin;
        if (const auto* definition = maker.overworldDefinition(screen.id)) {
            return OverworldCell {
                *definition, { local.x, local.y, cell.z }, screen.id
            };
        }
    }
    return std::nullopt;
}

bool cellVisible(const MakerSession& maker, GridPosition3 cell)
{
    return screenContains(maker.editor(), cell) ||
        (maker.overworld() && maker.showFullOverworld() &&
         overworldCellAt(maker, cell).has_value());
}

std::optional<LinkEndpoint> otherLinkEndpoint(
    const PuzzleEditor& editor,
    LinkEndpoint current)
{
    for (const auto kind : linkKinds) {
        const LinkEndpoint endpoint { current.cell, kind };
        if (endpoint != current && editor.hasLinkEndpoint(endpoint))
            return endpoint;
    }
    return std::nullopt;
}

void addNavigationKeys(
    UiNavigation& navigation,
    const InputRouter::NavigationKeys& keys,
    ArrowKeys arrows)
{
    if (arrows != ArrowKeys::None) {
        navigation.previous |= keys.up.pressed;
        navigation.next |= keys.down.pressed;
    }
    if (arrows == ArrowKeys::All) {
        navigation.previous |= keys.left.pressed;
        navigation.next |= keys.right.pressed;
    }
    navigation.activate |= keys.activatePressed;
}

std::string numberText(float number)
{
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), number);
    return { buffer, result.ptr };
}

std::optional<float> readNumber(
    std::string_view text,
    float minimum,
    float maximum,
    std::string& error)
{
    float number = 0.0f;
    const char* const end = text.data() + text.size();
    const auto [last, failure] = std::from_chars(text.data(), end, number);
    if (failure == std::errc {} && last == end && std::isfinite(number) &&
        number >= minimum && number <= maximum) {
        return number;
    }
    error =
        trf(MakerText::EnterValueRange,
            { { "minimum", numberText(minimum) },
              { "maximum", numberText(maximum) } });
    return std::nullopt;
}

} // namespace sokoban::makerController
