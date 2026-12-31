#include "engine/ui/MakerHelp.hpp"
#include "engine/ui/MakerViewParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/EditorTilePalette.hpp"
#include "engine/Lookup.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/text/CommonText.hpp"
#include "engine/ui/MakerPaletteVariants.hpp"
#include "engine/ui/MakerTileGuide.hpp"
#include "engine/ui/UiPropertyInspector.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sokoban::makerView {
namespace {

using Control = UiPropertyInspector::Action;
using Tone = uiControls::ButtonTone;

constexpr Tone selectedTone(bool selected)
{
    return selected ? Tone::Accent : Tone::Normal;
}

struct ControlLook {
    bool enabled = true;
    Tone tone = Tone::Normal;
    std::optional<Vec3> swatch {};
    RenderTexture thumbnail = noTexture;
};

// A panel being put together: its rows, and what each control does when it is
// activated. A section numbers its controls from an id of its own, so that
// the keyboard focus stays where it is while another section changes.
struct PanelBuilder {
    PanelBuilder(UiContext& ui, UiRect viewport, float scale, UiScroll& scroll)
        : rows(ui, viewport, scale, scroll)
        , actions(ui.frameArena())
    {
    }

    [[nodiscard]] FrameArena& arena() { return rows.frameArena(); }

    [[nodiscard]] Control control(
        UiControlId id,
        std::string_view label,
        const MakerViewAction& action,
        const ControlLook& look = {})
    {
        actions.emplace_back(id, action);
        return { id, label, look.tone, look.enabled, look.swatch, look.thumbnail };
    }
    [[nodiscard]] Control control(
        std::string_view label,
        const MakerViewAction& action,
        const ControlLook& look = {})
    {
        return control(nextId++, label, action, look);
    }

    // A name and its value, such as "Hardness  0.50".
    template <std::size_t Size>
    [[nodiscard]] std::string_view valueText(
        const char (&format)[Size],
        std::string_view name,
        float value)
    {
        char text[32];
        std::snprintf(text, sizeof(text), format, static_cast<double>(value));
        return joinText(arena(), { name, text });
    }

    UiPropertyInspector rows;
    ArenaVector<std::pair<UiControlId, MakerViewAction>> actions;
    UiControlId nextId = 0;
};

// The sliders write here while the panel is drawn.
struct SliderValues {
    SplatBrush brush;
    BoardLighting lighting;
    BoardWater water;
    BoardWeather weather;
};

std::string_view variantLabel(TileType tile)
{
    if (const auto character = wardrobeCharacterForTile(tile))
        return characterLocalizedName(*character);
    if (tileTypeIsPlayerStart(tile))
        return characterLocalizedName(characterForStartTile(tile));
    switch (tile) {
    case TileType::RailStraightNorthSouth:
    case TileType::RailStopNorthSouth: return tr(MakerText::NorthSouth);
    case TileType::RailStraightEastWest:
    case TileType::RailStopEastWest: return tr(MakerText::EastWest);
    case TileType::MagicMirrorNorthWest:
    case TileType::CrystalMagicMirrorNorthWest:
    case TileType::PlainMirrorNorthWest:
    case TileType::RailCornerNorthWest: return tr(MakerText::NorthWest);
    case TileType::MagicMirrorNorthEast:
    case TileType::CrystalMagicMirrorNorthEast:
    case TileType::PlainMirrorNorthEast:
    case TileType::RailCornerNorthEast: return tr(MakerText::NorthEast);
    case TileType::MagicMirrorSouthWest:
    case TileType::CrystalMagicMirrorSouthWest:
    case TileType::PlainMirrorSouthWest:
    case TileType::RailCornerSouthWest: return tr(MakerText::SouthWest);
    case TileType::MagicMirrorSouthEast:
    case TileType::CrystalMagicMirrorSouthEast:
    case TileType::PlainMirrorSouthEast:
    case TileType::RailCornerSouthEast: return tr(MakerText::SouthEast);
    default: break;
    }
    // All cardinal families are ordered clockwise from north. A fence's
    // available variants can omit occupied edges, so use its full family.
    const auto* group = editorTilePalette::groupFor(tile);
    if (group && group->rotationOnly && group->count == 4) {
        constexpr std::array labels {
            MakerText::North, MakerText::East, MakerText::South, MakerText::West };
        const auto variants = group->variants();
        return tr(labels[static_cast<std::size_t>(
            std::ranges::find(variants, tile) - variants.begin())]);
    }
    return tileTypeLocalizedName(tile);
}

// The other controls of a tile depend on what it is.
void appendTileState(
    PanelBuilder& panel,
    const MakerViewState& state)
{
    const auto& properties = state.tilePanel;
    auto& rows = panel.rows;
    if (properties.selector) {
        rows.action(panel.control(tr(MakerText::ChoosePuzzle), { .command = MakerCommand::EditSelectorTarget }));
        rows.note(properties.selectorTarget.empty() ? tr(MakerText::UnassignedPuzzleSelector)
                                                    : properties.selectorTarget);
    } else if (properties.lectern) {
        rows.action(panel.control(tr(MakerText::EditText), { .command = MakerCommand::EditLecternText }));
        // Limit the preview to one short paragraph without cutting UTF-8.
        const auto text = properties.lecternText;
        auto end = std::min<std::size_t>(text.find_first_of("\r\n"), 64);
        if (end < text.size()) {
            while (end > 0 && (text[end] & 0xc0) == 0x80) --end;
            rows.note(joinText(panel.arena(), { text.substr(0, end), "..." }));
        } else if (!text.empty()) {
            rows.note(text);
        }
    } else if (properties.gateStartOpen) {
        const bool open = *properties.gateStartOpen;
        rows.heading(tr(MakerText::InitialState));
        rows.action(panel.control(open ? tr(MakerText::StartsOpen) : tr(MakerText::StartsClosed),
            { .command = MakerCommand::ToggleGateStartOpen }, { .tone = selectedTone(open) }));
        if (properties.gateLifts) {
            const bool lifts = *properties.gateLifts;
            rows.heading(tr(MakerText::WhenTheGateCloses));
            rows.action(panel.control(lifts ? tr(MakerText::LiftsWhatIsInIt) : tr(MakerText::DestroysWhatIsInIt),
                { .command = MakerCommand::ToggleGateLifts }, { .tone = selectedTone(lifts) }));
        }
    } else if (properties.lockPlateStartEnabled) {
        const bool enabled = *properties.lockPlateStartEnabled;
        rows.heading(tr(MakerText::InitialState));
        rows.action(panel.control(enabled ? tr(MakerText::StartsEnabled) : tr(MakerText::StartsDisabled),
            { .command = MakerCommand::ToggleLockPlateStartEnabled }, { .tone = selectedTone(enabled) }));
    } else if (properties.minecartDirection) {
        rows.heading(tr(MakerText::LaunchDirection));
        constexpr std::array names { MakerText::North, MakerText::East, MakerText::South, MakerText::West };
        std::array<Control, names.size()> directions;
        for (std::size_t index = 0; index < names.size(); ++index) {
            const auto direction = static_cast<uint8_t>(index);
            directions[index] = panel.control(tr(names[index]),
                { .command = MakerCommand::SetMinecartDirection, .minecartDirection = direction },
                { .enabled = contains(properties.minecartDirections, direction),
                  .tone = selectedTone(properties.minecartDirection == direction) });
        }
        rows.actionRow(std::span(directions).first(2));
        rows.actionRow(std::span(directions).last(2));
        rows.note(properties.minecartRoute.empty() ? tr(MakerText::ConnectRailsToThisStopTo)
                                                   : properties.minecartRoute);
    } else if (properties.elevatorOtherLayer) {
        rows.heading(tr(MakerText::OtherStop));
        const int destination = *properties.elevatorOtherLayer;
        const auto step = [&](int delta) {
            int to = destination + delta;
            if (to == properties.cell->z) to += delta;
            const bool valid = to >= 0 && std::cmp_less(to, state.layerCount);
            return panel.control(delta < 0 ? "-" : "+",
                { .command = MakerCommand::SetElevatorLayer, .layer = static_cast<uint32_t>(valid ? to : destination) },
                { .enabled = valid });
        };
        const auto lower = step(-1);
        const auto stop = panel.control(
            trf(panel.arena(), MakerText::LayerNumber, { { "number", destination + 1 } }),
            { .command = MakerCommand::SetElevatorStop }, { .tone = Tone::Accent });
        rows.stepperRow(lower, stop, step(1));
        rows.action(panel.control(tr(MakerText::SetOtherStop), { .command = MakerCommand::SetElevatorStop }));
    } else if (properties.variants.size() < 2 && !properties.rotationQuarterTurns &&
               !properties.canEditConnections && properties.connections.empty()) {
        rows.note(tr(MakerText::ThisTileHasNoAdjustableProperties));
    }
}

void appendBeamColors(PanelBuilder& panel, TileType tile)
{
    panel.rows.heading(tr(MakerText::Color));
    constexpr std::array labels { MakerText::Green, MakerText::Orange, MakerText::Pink,
                                  MakerText::Blue, MakerText::Yellow, MakerText::Red };
    const auto swatches = makerPaletteVariants::beamSwatches(tile);
    static_assert(labels.size() == swatches.size());
    std::array<Control, labels.size()> colors;
    for (std::size_t i = 0; i < colors.size(); ++i) {
        colors[i] = panel.control(tr(labels[i]),
            { .tile = swatches[i], .command = MakerCommand::SetTileVariant },
            { .tone = selectedTone(swatches[i] == tile), .swatch = xyz(tileColor(swatches[i])) });
    }
    panel.rows.actionRow(colors);
}

void appendTileVariants(
    PanelBuilder& panel,
    const MakerTilePropertyPanel& properties,
    const MakerViewInput& input)
{
    const TileType tile = *properties.tile;
    const auto color = beamColorForTile(tile);
    if (color) appendBeamColors(panel, tile);
    const bool models = tileTypeIsGround(tile) || tileTypeIsWall(tile);
    const auto* family = editorTilePalette::groupFor(tile);
    const bool direction = (family && family->rotationOnly) || tileTypeIsWater(tile) || tileTypeIsRotator(tile);
    panel.rows.heading(tr(models ? MakerText::Model : direction ? MakerText::Direction
        : tileTypeIsPlayerStart(tile) || tileTypeIsWardrobe(tile) ? MakerText::Characters : MakerText::Variant));
    ArenaVector<Control> choices(panel.arena(), properties.variants.size());
    for (const TileType type : properties.variants) {
        if (color && beamColorForTile(type) != color) continue;
        choices.push_back(panel.control(
            models ? joinText(panel.arena(), { choices.size() + 1 }) : variantLabel(type),
            { .tile = type, .command = MakerCommand::SetTileVariant },
            { .tone = selectedTone(type == tile),
              .thumbnail = input.tileThumbnail && type != TileType::Air
                  ? input.tileThumbnail(type) : noTexture }));
    }
    panel.rows.actionRow(choices, models ? 53.0f : 76.0f);
}

void appendTileProperties(
    PanelBuilder& panel,
    const MakerViewState& state,
    const MakerViewInput& input)
{
    const auto& properties = state.tilePanel;
    auto& rows = panel.rows;
    if (!properties.cell || !properties.tile) {
        rows.note(tr(MakerText::ClickAPlacedTileToInspect));
        return;
    }
    const TileType tile = *properties.tile;
    const auto cell = *properties.cell;
    panel.nextId = firstPropertyControlId;

    rows.heading(properties.selector ? makerTileGuide::puzzleSelectorName()
                                     : makerTileGuide::brushName(tile, state.overworld));
    rows.note(trf(panel.arena(), properties.elevatorOtherLayer ? MakerText::ElevatorLocation : MakerText::CellLocation,
        { { "layer", cell.z + 1 }, { "x", cell.x }, { "y", cell.y } }));
    if (properties.stack.size() > 1) {
        ArenaVector<Control> stack(panel.arena(), properties.stack.size());
        for (const TileType item : properties.stack) {
            const auto name = item == TileType::Air ? makerTileGuide::puzzleSelectorName()
                : makerTileGuide::brushName(item, state.overworld);
            stack.push_back(panel.control(name,
                { .command = MakerCommand::SetInspectionFocus, .inspectionFocus = stack.size() },
                { .tone = selectedTone(properties.focus == stack.size()) }));
        }
        rows.actionRow(stack);
    }
    appendTileState(panel, state);
    if (properties.variants.size() > 1) appendTileVariants(panel, properties, input);
    if (properties.rotationQuarterTurns) {
        // A wardrobe leads from side to side or from top to bottom.
        const bool wardrobe = tileTypeIsWardrobe(tile);
        rows.heading(tr(wardrobe ? MakerText::Direction : MakerText::Rotation));
        const std::array<std::string_view, 4> names { wardrobe ? tr(MakerText::Horizontal) : "0\xc2\xb0",
            wardrobe ? tr(MakerText::Vertical) : "90\xc2\xb0", "180\xc2\xb0", "270\xc2\xb0" };
        std::array<Control, names.size()> turns;
        const uint32_t choices = wardrobe ? 2 : 4;
        for (uint32_t i = 0; i < choices; ++i)
            turns[i] = panel.control(names[i], { .command = MakerCommand::SetTileRotation, .quarterTurns = i },
                { .tone = selectedTone(*properties.rotationQuarterTurns % choices == i) });
        rows.actionRow(std::span(turns).first(choices), wardrobe ? 76.0f : 43.0f);
    }
    if (tileTypeHasSplatTop(tile))
        rows.action(panel.control(tr(MakerText::GroundPaint), { .command = MakerCommand::ShowGroundPaint }));
    if (properties.canEditConnections || !properties.connections.empty()) {
        rows.heading(tr(MakerHelpText::Connections));
        if (properties.canEditConnections)
            rows.action(panel.control(tr(MakerText::EditConnections), { .command = MakerCommand::EditConnections }));
        if (properties.connections.empty()) rows.note(tr(MakerText::NoConnections));
        for (const auto& connection : properties.connections)
            rows.note(connection);
    }
}

void appendLevelType(PanelBuilder& panel, LevelType current)
{
    panel.nextId = 198;
    panel.rows.heading(tr(MakerText::LevelType));
    const auto choice = [&](LevelType type, MakerText label) {
        return panel.control(tr(label),
            { .command = MakerCommand::SetLevelType, .levelType = type },
            { .tone = selectedTone(current == type) });
    };
    const auto floating = choice(LevelType::Floating, MakerText::LevelTypeFloating);
    const auto grounded = choice(LevelType::Grounded, MakerText::LevelTypeGrounded);
    panel.rows.actionRow(std::array { floating, grounded });
    if (current == LevelType::Grounded)
        panel.rows.note(tr(MakerText::LevelTypeGroundedNote));
}

std::string_view islandBiomeLabel(IslandBiome biome)
{
    switch (biome) {
    case IslandBiome::Woodland: return tr(MakerText::IslandsWoodland);
    case IslandBiome::Meadow: return tr(MakerText::IslandsMeadow);
    case IslandBiome::Autumn: return tr(MakerText::IslandsAutumn);
    case IslandBiome::Highland: return tr(MakerText::IslandsHighland);
    case IslandBiome::Snow: return tr(MakerText::IslandsSnow);
    case IslandBiome::Frozen: return tr(MakerText::IslandsFrozen);
    case IslandBiome::Desert: return tr(MakerText::IslandsDesert);
    case IslandBiome::Canyon: return tr(MakerText::IslandsCanyon);
    case IslandBiome::Volcanic: return tr(MakerText::IslandsVolcanic);
    case IslandBiome::Beach: return tr(MakerText::IslandsBeach);
    case IslandBiome::Jungle: return tr(MakerText::IslandsJungle);
    case IslandBiome::Bog: return tr(MakerText::IslandsBog);
    case IslandBiome::Marble: return tr(MakerText::IslandsMarble);
    }
    return {};
}

// What the islands of a Floating level look like, one biome at a time: the
// level behind the panel shows each as it is stepped to, and after the last
// comes the first again.
void appendIslandBiome(PanelBuilder& panel, IslandBiome current)
{
    panel.nextId = 195;
    const auto choice = [&](std::string_view label, std::size_t step, Tone tone = Tone::Normal) {
        const auto biome = (static_cast<std::size_t>(current) + step) % islandBiomeNames.size();
        return panel.control(label,
            { .command = MakerCommand::SetIslandBiome, .islandBiome = islandBiomeNames[biome].biome },
            { .tone = tone });
    };
    panel.rows.heading(tr(MakerText::Islands));
    const auto previous = choice("<", islandBiomeNames.size() - 1);
    const auto shown = choice(islandBiomeLabel(current), 1, Tone::Accent);
    panel.rows.stepperRow(previous, shown, choice(">", 1));
}

// A dragged value lands between the steps its row shows, so it is rounded to
// them. The end of the slider stays reachable where it is no whole step.
float roundedToStep(float value, float step, float minimum, float maximum)
{
    return std::clamp(std::round(value / step) * step, minimum, maximum);
}

// The two angles of a board's sun. The slider sweeps and the buttons place the
// last degree.
struct SunAngle {
    MakerText name;
    std::string_view dragKey;
    float BoardLighting::* value;
    float minimum;
    float maximum;
};
constexpr float sunAngleStep = 1.0f;
constexpr std::array sunAngles {
    SunAngle { MakerText::SunAzimuth, "maker.level.azimuth", &BoardLighting::sunAzimuthDegrees,
               config::minimumSunAzimuthDegrees, config::maximumSunAzimuthDegrees },
    SunAngle { MakerText::SunTilt, "maker.level.tilt", &BoardLighting::sunTiltDegrees,
               config::minimumSunTiltDegrees, config::maximumSunTiltDegrees },
};

void appendBoardLighting(
    PanelBuilder& panel,
    const MakerLevelPropertyPanel& properties,
    BoardLighting& slider)
{
    auto& rows = panel.rows;
    const auto& lighting = properties.lighting;
    panel.nextId = 200;
    const auto choice = [&](std::string_view label, std::optional<BoardLighting> value,
                            const ControlLook& look = {}) {
        return panel.control(label, { .command = MakerCommand::SetLighting, .lighting = value }, look);
    };

    rows.heading(tr(MakerText::Lighting));
    if (lighting.customMood) {
        const auto& mood = properties.linkedMood ? *properties.linkedMood : *lighting.customMood;
        rows.note(trf(panel.arena(), MakerText::MoodNamed, { { "name", mood.name } }));
    } else {
        rows.note(properties.hasBoardLighting ? tr(MakerText::Mood) : tr(MakerText::MoodDefault));
    }
    std::array<Control, lightingMoods.size()> moods;
    for (std::size_t i = 0; i < moods.size(); ++i) {
        auto mood = lighting;
        mood.mood = lightingMoods[i];
        mood.customMood.reset();
        moods[i] = choice(lightingMoodName(mood.mood), mood,
            { .tone = selectedTone(properties.hasBoardLighting && !lighting.customMood &&
                  lighting.mood == mood.mood) });
    }
    rows.actionRow(moods);

    for (const auto& angle : sunAngles) {
        const float current = lighting.*angle.value;
        rows.note(panel.valueText(" %.1f\xc2\xb0", tr(angle.name), current));
        auto lower = lighting;
        auto higher = lighting;
        lower.*angle.value = std::max(angle.minimum, current - sunAngleStep);
        higher.*angle.value = std::min(angle.maximum, current + sunAngleStep);
        const auto decrease = choice("-", lower, { .enabled = current > angle.minimum });
        const auto increase = choice("+", higher, { .enabled = current < angle.maximum });
        rows.sliderRow(decrease, angle.dragKey, slider.*angle.value, angle.minimum, angle.maximum, increase);
    }
    rows.action(choice(tr(MakerText::UseDefaultLighting), std::nullopt,
        { .enabled = properties.hasBoardLighting }));
    rows.action(panel.control(commandId(MakerCommand::EditLightingMood),
        tr(MakerText::EditMood), { .command = MakerCommand::EditLightingMood }));
    if (properties.savedMoods.empty()) return;
    rows.heading(tr(MakerText::SavedMoods));
    for (const auto& mood : properties.savedMoods) {
        auto value = lighting;
        const bool selected = properties.linkedMood == &mood;
        if (!selected) value.customMood = mood;
        rows.action(choice(mood.name, value, { .tone = selectedTone(selected) }));
    }
}

std::string_view weatherLabel(const std::optional<BoardWeather>& weather)
{
    constexpr std::array names {
        MakerText::WeatherRain, MakerText::WeatherStorm, MakerText::WeatherSunShower,
        MakerText::WeatherSnow, MakerText::WeatherBlizzard, MakerText::WeatherAurora,
        MakerText::WeatherLeaves, MakerText::WeatherPetals, MakerText::WeatherGusts,
        MakerText::WeatherSandstorm, MakerText::WeatherHeat, MakerText::WeatherAsh,
        MakerText::WeatherFog, MakerText::WeatherFireflies, MakerText::WeatherSunBreaks,
    };
    static_assert(names.size() == weatherKinds.size());
    return tr(weather ? names[static_cast<std::size_t>(weather->kind)] : MakerText::WeatherNone);
}

// The weather some steps past this one. Every kind has its turn, and none at
// all. A kind comes at its own strength, and keeps the way the last one blew
// and how clear the board was kept.
std::optional<BoardWeather> steppedWeather(const std::optional<BoardWeather>& current, std::size_t steps)
{
    const std::size_t place = current ? static_cast<std::size_t>(current->kind) + 1 : 0;
    const std::size_t next = (place + steps) % (weatherKinds.size() + 1);
    if (next == 0) return std::nullopt;
    auto weather = BoardWeather::standard(weatherKinds[next - 1].kind);
    if (current) {
        weather.directionDegrees = current->directionDegrees;
        weather.clear = current->clear;
    }
    return weather;
}

struct WeatherField {
    MakerText name;
    std::string_view dragKey;
    float BoardWeather::* value;
    float minimum;
    float maximum;
    float step;
    bool degrees = false;
};
constexpr std::array weatherFields {
    WeatherField { MakerText::WeatherIntensity, "maker.level.weather.intensity",
                   &BoardWeather::intensity, BoardWeather::minimumIntensity, 1.0f, 0.05f },
    WeatherField { MakerText::WeatherWind, "maker.level.weather.wind",
                   &BoardWeather::wind, 0.0f, 1.0f, 0.05f },
    WeatherField { MakerText::WeatherDirection, "maker.level.weather.direction",
                   &BoardWeather::directionDegrees, 0.0f, BoardWeather::maximumDirectionDegrees, 5.0f, true },
    WeatherField { MakerText::WeatherClear, "maker.level.weather.clear",
                   &BoardWeather::clear, 0.0f, 1.0f, 0.05f },
};

void appendBoardWeather(
    PanelBuilder& panel,
    const std::optional<BoardWeather>& current,
    BoardWeather& slider)
{
    panel.nextId = 160;
    const auto choice = [&](std::string_view label, std::optional<BoardWeather> value,
                            const ControlLook& look = {}) {
        return panel.control(label, { .command = MakerCommand::SetWeather, .weather = value }, look);
    };
    panel.rows.heading(tr(MakerText::Weather));
    const auto previous = choice("<", steppedWeather(current, weatherKinds.size()));
    const auto shown = choice(weatherLabel(current), steppedWeather(current, 1), { .tone = Tone::Accent });
    panel.rows.stepperRow(previous, shown, choice(">", steppedWeather(current, 1)));
    if (!current) return;
    for (const auto& field : weatherFields) {
        const float value = *current.*field.value;
        panel.rows.note(field.degrees ? panel.valueText(" %.0f\xc2\xb0", tr(field.name), value)
                                    : panel.valueText(" %.2f", tr(field.name), value));
        const auto stepped = [&](float to) {
            auto weather = *current;
            weather.*field.value = roundedToStep(to, field.step, field.minimum, field.maximum);
            return weather;
        };
        const auto decrease = choice("-", stepped(value - field.step), { .enabled = value > field.minimum });
        const auto increase = choice("+", stepped(value + field.step), { .enabled = value < field.maximum });
        panel.rows.sliderRow(decrease, field.dragKey, slider.*field.value, field.minimum, field.maximum, increase);
    }
}

// The clarity, depth and color of a board's water.
struct WaterField {
    MakerText name;
    std::string_view dragKey;
    float minimum;
    float maximum;
};
constexpr float waterStep = 0.01f;
constexpr std::array waterFields {
    WaterField { MakerText::WaterClarity, "maker.level.water.clarity",
                 BoardWater::minimumClarity, BoardWater::maximumClarity },
    WaterField { MakerText::WaterDepth, "maker.level.water.depth", 0.0f, 1.0f },
    WaterField { MakerText::Red, "maker.level.water.red", 0.0f, 1.0f },
    WaterField { MakerText::Green, "maker.level.water.green", 0.0f, 1.0f },
    WaterField { MakerText::Blue, "maker.level.water.blue", 0.0f, 1.0f },
};

std::array<float*, waterFields.size()> waterValues(BoardWater& water)
{
    return { &water.clarity, &water.depth, &water.color.x, &water.color.y, &water.color.z };
}

void appendBoardWater(
    PanelBuilder& panel,
    const MakerLevelPropertyPanel& properties,
    BoardWater& slider)
{
    // Under the level type's, clear of the saved moods', which have no upper
    // limit.
    panel.nextId = 180;
    const auto choice = [&](std::string_view label, std::optional<BoardWater> value, bool enabled) {
        return panel.control(label, { .command = MakerCommand::SetWaterLook, .water = value },
            { .enabled = enabled });
    };
    panel.rows.heading(tr(MakerText::Water));
    for (std::size_t i = 0; i < waterFields.size(); ++i) {
        const auto& field = waterFields[i];
        auto lower = *properties.water;
        auto higher = *properties.water;
        const float current = *waterValues(lower)[i];
        const auto stepped = [&](float value) {
            return roundedToStep(value, waterStep, field.minimum, field.maximum);
        };
        *waterValues(lower)[i] = stepped(current - waterStep);
        *waterValues(higher)[i] = stepped(current + waterStep);
        panel.rows.note(panel.valueText(" %.2f", tr(field.name), current));
        const auto decrease = choice("-", lower, current > field.minimum);
        const auto increase = choice("+", higher, current < field.maximum);
        panel.rows.sliderRow(decrease, field.dragKey, *waterValues(slider)[i],
            field.minimum, field.maximum, increase);
    }
    panel.rows.action(choice(tr(MakerText::UseDefaultWater), std::nullopt, properties.hasBoardWater));
}

constexpr std::array splatChannels { "R", "G", "B", "A" };
using SplatTextures = std::array<std::string_view, splatChannels.size()>;

std::string_view splatLabel(PanelBuilder& panel, const SplatTextures& textures, std::size_t channel)
{
    return joinText(panel.arena(), { splatChannels[channel], "   ", textures[channel] });
}

constexpr UiControlId firstMaskBrushId = 1000;
constexpr UiControlId firstMapSettingId = 1200;

Control groundControl(
    PanelBuilder& panel,
    std::string_view label,
    const MakerGroundPaintAction& action,
    const ControlLook& look = {})
{
    return panel.control(label, { .command = MakerCommand::GroundPaint, .ground = action }, look);
}

// The names of splatBrushPresets.
constexpr std::array brushPresetNames {
    MakerText::BrushSoftRound, MakerText::BrushHardRound, MakerText::BrushSquare,
    MakerText::BrushRough, MakerText::BrushSplatter, MakerText::BrushDry,
};
static_assert(brushPresetNames.size() == splatBrushPresets.size());

constexpr std::array<std::string_view, splatBrushFields.size()> brushSliderKeys {
    "maker.ground.radius", "maker.ground.hardness", "maker.ground.opacity", "maker.ground.flow",
    "maker.ground.spacing", "maker.ground.scatter", "maker.ground.sizeJitter", "maker.ground.angle",
    "maker.ground.angleJitter", "maker.ground.grain", "maker.ground.grainSize", "maker.ground.smoothing",
};

void appendMaskBrush(
    PanelBuilder& panel,
    const MakerViewState& state,
    const MakerViewInput& input,
    const SplatTextures& textures,
    SplatBrush& slider)
{
    using Command = MakerGroundPaintAction::Command;
    using Tool = SplatBrush::Tool;
    using enum SplatBrushField;
    const auto& current = state.groundPaint.brush;
    auto& rows = panel.rows;
    panel.nextId = firstMaskBrushId;
    const auto setBrush = [&](std::string_view label, const SplatBrush& brush, const ControlLook& look) {
        return groundControl(panel, label, { .command = Command::SetBrush, .brush = brush }, look);
    };
    const auto swatch = [&](std::size_t texture) {
        return input.groundTexture ? input.groundTexture(textures[texture]) : noTexture;
    };
    const auto sliders = [&](std::initializer_list<SplatBrushField> fields) {
        for (const auto id : fields) {
            const auto& field = splatBrushField(id);
            const auto index = static_cast<std::size_t>(id);
            const float value = current.*field.value;
            auto lower = current;
            auto higher = current;
            lower.*field.value = std::max(field.minimum, value - field.step);
            higher.*field.value = std::min(field.maximum, value + field.step);
            const auto name = splatBrushFieldName(id);
            rows.action(groundControl(panel,
                id == Angle ? panel.valueText("  %.0f\xc2\xb0", name, value) : panel.valueText("  %.2f", name, value),
                { Command::EditBrushValue, index }));
            const auto decrease = setBrush("-", lower, { .enabled = value > field.minimum });
            const auto increase = setBrush("+", higher, { .enabled = value < field.maximum });
            rows.sliderRow(decrease, brushSliderKeys[index], slider.*field.value,
                field.minimum, field.sliderMaximum, increase);
        }
    };

    constexpr std::array tools { std::pair { Tool::Paint, MakerText::BrushTool },
        std::pair { Tool::Smooth, MakerText::SmoothTool }, std::pair { Tool::Fill, MakerText::Fill } };
    std::array<Control, tools.size()> toolRow;
    for (std::size_t i = 0; i < tools.size(); ++i) {
        auto brush = current;
        brush.tool = tools[i].first;
        toolRow[i] = setBrush(tr(tools[i].second), brush, { .tone = selectedTone(current.tool == brush.tool) });
    }
    rows.actionRow(toolRow, 53.0f);

    if (current.tool != Tool::Smooth) {
        // Numbered as the keys that choose them.
        std::array<Control, textures.size()> swatches;
        for (std::size_t i = 0; i < swatches.size(); ++i) {
            auto brush = current;
            brush.color = static_cast<SplatBrush::Color>(i);
            swatches[i] = setBrush(joinText(panel.arena(), { i + 1 }), brush,
                { .tone = selectedTone(current.color == brush.color), .thumbnail = swatch(i) });
        }
        rows.actionRow(swatches, 43.0f);
        rows.note(textures[static_cast<std::size_t>(current.color)]);
    }

    if (current.tool != Tool::Fill) {
        std::array<Control, splatBrushPresets.size()> presets;
        for (std::size_t i = 0; i < presets.size(); ++i) {
            const auto brush = withSplatPreset(current, splatBrushPresets[i]);
            presets[i] = setBrush(tr(brushPresetNames[i]), brush, { .tone = selectedTone(brush == current) });
        }
        rows.actionRow(presets, 70.0f);
        rows.previewRow(state.groundPaint.stroke, SplatBrushPreview::columns);
        sliders({ Radius, Hardness, Opacity, Flow });
    } else {
        sliders({ Opacity });
    }

    const bool open = state.groundPaint.showBrushOptions;
    rows.action(groundControl(panel, tr(MakerText::BrushOptions),
        { Command::ToggleBrushOptions }, { .tone = selectedTone(open) }));
    if (open) {
        if (current.tool != Tool::Fill) {
            sliders({ Spacing, Scatter, SizeJitter, Angle, AngleJitter });
            auto follow = current;
            follow.followStroke = !current.followStroke;
            rows.action(setBrush(tr(MakerText::BrushFollowStroke), follow,
                { .tone = selectedTone(current.followStroke) }));
        }
        sliders({ Grain, GrainSize });
        if (current.tool != Tool::Fill) sliders({ Smoothing });
        rows.heading(tr(MakerText::ProtectTextures));
        std::array<Control, textures.size()> layers;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            auto brush = current;
            brush.protectedLayers = static_cast<uint8_t>(current.protectedLayers ^ 1u << i);
            layers[i] = setBrush(joinText(panel.arena(), { i + 1 }), brush,
                { .tone = selectedTone(current.protects(static_cast<uint32_t>(i))), .thumbnail = swatch(i) });
        }
        rows.actionRow(layers, 43.0f);
        rows.note(tr(MakerText::ProtectedTexturesKeepTheirPlace));
    }

    const auto undo = groundControl(panel, tr(MakerText::Undo),
        { Command::UndoStroke }, { .enabled = state.canUndo });
    const auto save = groundControl(panel, tr(MakerText::SaveDraft),
        { Command::SaveMask }, { .enabled = state.unsavedChanges });
    rows.actionRow(std::array { undo, save });
}

void appendGroundPaint(
    PanelBuilder& panel,
    const MakerViewState& state,
    const MakerViewInput& input,
    SplatBrush& slider)
{
    using Command = MakerGroundPaintAction::Command;
    const auto& paint = state.groundPaint;
    auto& rows = panel.rows;
    panel.nextId = 200;
    const auto add = [&](std::string_view label, const MakerGroundPaintAction& action, const ControlLook& look = {}) {
        rows.action(groundControl(panel, label, action, look));
    };

    add(tr(MakerText::AddSplatMap), { Command::AddMap });
    for (std::size_t i = 0; i < paint.maps.size(); ++i) {
        const auto& map = paint.maps[i];
        const auto name = i == 0
            ? trf(panel.arena(), MakerText::NameDefault, { { "name", map.name } })
            : std::string_view(map.name);
        add(name, { Command::SelectMap, i },
            { .tone = selectedTone(paint.selected == i), .swatch = map.color });
    }
    const auto* map = paint.selected < paint.maps.size() ? &paint.maps[paint.selected] : nullptr;
    if (map) {
        add(tr(MakerText::PaintTileAssignments), { Command::ToggleAssignments },
            { .tone = selectedTone(paint.assigning) });
        add(tr(MakerText::ShowAssignmentColors), { Command::ToggleColors },
            { .tone = selectedTone(paint.showColors) });
    }
    add(paint.paintingMask ? tr(MakerText::StopPaintingMask) : tr(MakerText::PaintBlendMask),
        { Command::ToggleMask }, { .tone = selectedTone(paint.paintingMask) });

    SplatTextures textures { groundSplatBaseTextureName, groundSplatDetailTextureName,
                             groundSplatTexture2Name, groundSplatTexture3Name };
    if (map) {
        textures[0] = map->base;
        textures[1] = map->detail;
        if (!map->texture2.empty()) textures[2] = map->texture2;
        if (!map->texture3.empty()) textures[3] = map->texture3;
    }
    if (paint.paintingMask) appendMaskBrush(panel, state, input, textures, slider);
    // Past the controls of the brush, of which there are not always as many.
    panel.nextId = firstMapSettingId;

    if (!map) {
        rows.note(tr(MakerText::AddASplatMapToChoose));
        return;
    }
    rows.heading(tr(MakerText::MapSettings));
    const auto rename = groundControl(panel, tr(CommonText::Rename), { Command::RenameMap });
    const auto color = groundControl(panel, tr(MakerText::Color), { Command::EditColor }, { .swatch = map->color });
    rows.actionRow(std::array { rename, color });
    for (std::size_t i = 0; i < textures.size(); ++i)
        add(splatLabel(panel, textures, i), { Command::ChooseTexture, i });
    add(tr(MakerText::ChooseBlendMask), { Command::ChooseTexture, textures.size() });
    add(tr(MakerText::NewBlendMask), { Command::NewMask });
    if (paint.selected > 0)
        add(tr(MakerText::RemoveSplatMap), { Command::RemoveMap }, { .tone = Tone::Danger });
}

using MeshCommand = MakerMeshDecorationAction::Command;

Control meshControl(
    PanelBuilder& panel,
    std::string_view label,
    const MakerMeshDecorationAction& action,
    const ControlLook& look = {})
{
    return panel.control(label, { .command = MakerCommand::MeshDecoration, .mesh = action }, look);
}

// The name of a decoration that this panel can edit: the tile pieces have a
// panel of their own, and a locked layer hides what is not on it.
std::optional<std::string_view> editableName(
    const MakerViewState& state,
    const Puzzle::Decoration& decoration)
{
    const float layer = static_cast<float>(state.layer);
    if (state.layerLocked && (decoration.position.z < layer || decoration.position.z >= layer + 1.0f))
        return std::nullopt;
    const auto brush = TileDecorations::brushForModel(decoration.model);
    if (brush.has_value() != (state.panel == MakerPanel::TileDecorations)) return std::nullopt;
    if (!brush) return decoration.model;
    if (TileDecorations::isFencePost(decoration.model)) return tr(MakerText::FencePost);
    if (brush->style == TileDecorations::Style::Fence) return tr(MakerText::FenceSlats);
    return TileDecorations::styleLabel(brush->style);
}

struct MeshFieldRow {
    std::variant<std::string_view, MakerText> label;
    MakerMeshField field;
    float step;
};
using MeshField = MakerMeshField;
constexpr std::array positionRows {
    MeshFieldRow { "X", MeshField::PositionX, 0.1f },
    MeshFieldRow { "Y", MeshField::PositionY, 0.1f },
    MeshFieldRow { "Z", MeshField::PositionZ, 0.1f },
};
constexpr std::array rotationRows {
    MeshFieldRow { MakerText::XDeg, MeshField::RotationX, 5.0f },
    MeshFieldRow { MakerText::YDeg, MeshField::RotationY, 5.0f },
    MeshFieldRow { MakerText::ZDeg, MeshField::RotationZ, 5.0f },
};
constexpr std::array scaleRows {
    MeshFieldRow { "X", MeshField::ScaleX, 0.05f },
    MeshFieldRow { "Y", MeshField::ScaleY, 0.05f },
    MeshFieldRow { "Z", MeshField::ScaleZ, 0.05f },
};
constexpr std::array lightRows {
    MeshFieldRow { MakerText::Intensity, MeshField::Intensity, 0.1f },
    MeshFieldRow { MakerText::Range, MeshField::Range, 0.25f },
};
constexpr std::array lightOffsetRows {
    MeshFieldRow { "X", MeshField::OffsetX, 0.1f },
    MeshFieldRow { "Y", MeshField::OffsetY, 0.1f },
    MeshFieldRow { "Z", MeshField::OffsetZ, 0.1f },
};
constexpr std::array lightShadowRows {
    MeshFieldRow { MakerText::ShadowBias, MeshField::ShadowBias, 0.001f },
    MeshFieldRow { MakerText::Opacity, MeshField::ShadowOpacity, 0.05f },
};

void appendMeshFields(
    PanelBuilder& panel,
    const Puzzle::Decoration& decoration,
    std::span<const MeshFieldRow> fields)
{
    for (const auto& [label, field, step] : fields) {
        const auto& info = makerMeshFieldInfo(field);
        const float value = makerMeshFieldValue(decoration, field);
        const auto stepTo = [&](std::string_view sign, float to, bool enabled) {
            return meshControl(panel, sign,
                { .command = MeshCommand::SetValue, .field = field,
                  .value = std::clamp(to, info.minimum, info.maximum) },
                { .enabled = enabled });
        };
        const auto* name = std::get_if<MakerText>(&label);
        const auto decrease = stepTo("-", value - step, value > info.minimum);
        const auto edit = meshControl(panel,
            panel.valueText("  %.5g", name ? tr(*name) : std::get<std::string_view>(label), value),
            { .command = MeshCommand::EditValue, .field = field });
        panel.rows.stepperRow(decrease, edit, stepTo("+", value + step, value < info.maximum));
    }
}

void appendPointLight(PanelBuilder& panel, const Puzzle::Decoration& decoration)
{
    auto& rows = panel.rows;
    rows.heading(tr(MakerText::PointLight));
    const auto& light = decoration.pointLight;
    rows.action(meshControl(panel,
        light ? tr(MakerText::DetachLight) : tr(MakerText::AttachPointLight), { MeshCommand::ToggleLight }));
    if (!light) return;
    rows.action(meshControl(panel, tr(MakerText::LightColor),
        { MeshCommand::EditLightColor }, { .swatch = light->color }));
    appendMeshFields(panel, decoration, lightRows);
    rows.heading(tr(MakerText::LocalOffset));
    appendMeshFields(panel, decoration, lightOffsetRows);
    rows.action(meshControl(panel,
        light->castsShadows ? tr(MakerText::DisableShadows) : tr(MakerText::CastShadows),
        { MeshCommand::ToggleShadows }, { .tone = selectedTone(light->castsShadows) }));
    if (light->castsShadows) appendMeshFields(panel, decoration, lightShadowRows);
    rows.note(trf(panel.arena(), MakerText::PointLightLimit,
        { { "count", RenderFrameData::pointLightCapacity } }));
}

void appendSelectedDecoration(
    PanelBuilder& panel,
    const MakerMeshDecorationPanel& meshes,
    const Puzzle::Decoration& decoration)
{
    using Mode = DecorationGizmo::Mode;
    auto& rows = panel.rows;
    const auto modeButton = [&](MakerText label, Mode mode) {
        return meshControl(panel, tr(label), { .command = MeshCommand::SetGizmo, .gizmo = mode },
            { .tone = selectedTone(meshes.gizmo == mode) });
    };
    const auto move = modeButton(MakerText::Move, Mode::Translate);
    const auto rotate = modeButton(MakerText::Rotate, Mode::Rotate);
    const auto scale = modeButton(MakerText::Scale, Mode::Scale);
    rows.actionRow(std::array { move, rotate, scale });
    if (meshes.gizmo == Mode::Scale) {
        rows.action(meshControl(panel,
            meshes.lockScale ? tr(MakerText::UnlockScaleAxes) : tr(MakerText::LockScaleAxes),
            { MeshCommand::ToggleScaleLock }, { .tone = selectedTone(meshes.lockScale) }));
        appendMeshFields(panel, decoration, scaleRows);
    } else if (meshes.gizmo == Mode::Rotate) {
        appendMeshFields(panel, decoration, rotationRows);
    } else {
        appendMeshFields(panel, decoration, positionRows);
    }
    rows.action(meshControl(panel, tr(MakerText::ResetTransform), { MeshCommand::ResetTransform }));
    const auto duplicate = meshControl(panel, tr(MakerText::Duplicate), { MeshCommand::Duplicate });
    const auto remove = meshControl(panel, tr(CommonText::Delete),
        { MeshCommand::Delete }, { .tone = Tone::Danger });
    rows.actionRow(std::array { duplicate, remove });
    appendPointLight(panel, decoration);
}

// Every decoration of the board has the id of its place in the list.
constexpr UiControlId firstPlacedDecorationId = 512;

void appendDecorations(PanelBuilder& panel, const MakerViewState& state)
{
    const auto& meshes = state.meshDecorations;
    const bool tilePieces = state.panel == MakerPanel::TileDecorations;
    auto& rows = panel.rows;
    panel.nextId = firstDecorationControlId;
    if (!tilePieces) {
        rows.action(meshControl(panel, tr(MakerText::BrowseMeshes), { MeshCommand::BrowseModels }));
        if (!meshes.model.empty()) {
            const auto label = meshes.placing
                ? tr(MakerText::StopPlacing)
                : trf(panel.arena(), MakerText::PlaceModel, { { "name", meshes.model } });
            rows.action(meshControl(panel, label, { MeshCommand::TogglePlacement },
                { .tone = selectedTone(meshes.placing) }));
            if (meshes.placing) rows.note(meshes.model);
        }
    }
    if (meshes.selected && *meshes.selected < meshes.decorations.size()) {
        const auto& decoration = meshes.decorations[*meshes.selected];
        if (const auto name = editableName(state, decoration)) {
            rows.heading(*name);
            appendSelectedDecoration(panel, meshes, decoration);
        }
    }

    rows.heading(tilePieces ? tr(MakerText::PlacedPieces) : tr(MakerText::PlacedMeshes));
    bool hasEntries = false;
    for (std::size_t i = 0; i < meshes.decorations.size(); ++i) {
        const auto& decoration = meshes.decorations[i];
        const auto name = editableName(state, decoration);
        if (!name) continue;
        hasEntries = true;
        char position[64] = "";
        if (tilePieces) {
            const auto& at = decoration.position;
            std::snprintf(position, sizeof(position), "  (%.4g, %.4g, %.4g)",
                static_cast<double>(at.x), static_cast<double>(at.y), static_cast<double>(at.z));
        }
        const auto& light = decoration.pointLight;
        rows.action(panel.control(firstPlacedDecorationId + i,
            joinText(panel.arena(), { i + 1, ". ", *name, position }),
            { .command = MakerCommand::MeshDecoration, .mesh = { MeshCommand::Select, i } },
            { .tone = selectedTone(meshes.selected == i),
              .swatch = light ? std::optional { light->color } : std::nullopt }));
    }
    if (hasEntries) return;
    if (tilePieces)
        rows.note(tr(state.layerLocked ? MakerText::NoTileDecorationsOnLayer : MakerText::NoTileDecorationsOnBoard));
    else
        rows.note(tr(state.layerLocked ? MakerText::NoMeshesOnLayer : MakerText::NoMeshesOnBoard));
}

void appendLayers(PanelBuilder& panel, const MakerViewState& state)
{
    constexpr UiControlId firstLayerId = 100;
    const auto& layers = state.layerPanel;
    auto& rows = panel.rows;
    const auto command = [&](MakerCommand id, std::string_view label, const ControlLook& look = {}) {
        return panel.control(commandId(id), label, { .command = id }, look);
    };
    if (state.overworld) rows.note(tr(MakerText::LayerChangesApplyToTheWhole));
    rows.actionRow(std::array {
        command(MakerCommand::AddLayerAbove, tr(MakerText::AddAbove), { .enabled = layers.canAdd }),
        command(MakerCommand::AddLayerBelow, tr(MakerText::AddBelow), { .enabled = layers.canAdd }),
    });
    const bool waterHere = layers.waterLayer == state.layer;
    rows.action(command(MakerCommand::ToggleWaterLayer,
        waterHere               ? tr(MakerText::ClearWaterLayer)
            : layers.waterLayer ? tr(MakerText::MoveWaterHere)
                                : tr(MakerText::SetWaterLayer),
        { .enabled = layers.canSetWater, .tone = selectedTone(waterHere) }));
    rows.action(command(MakerCommand::ToggleLayerLock,
        state.layerLocked ? tr(MakerText::ShowAllLayers) : tr(MakerText::ShowOnlyThisLayer),
        { .tone = selectedTone(state.layerLocked) }));
    rows.action(command(MakerCommand::ToggleDebugView,
        state.showDebugView ? tr(MakerText::HideDebugView) : tr(MakerText::ShowDebugView),
        { .tone = selectedTone(state.showDebugView) }));
    rows.action(command(MakerCommand::DeleteLayer, tr(MakerText::DeleteLayerTitle),
        { .enabled = layers.canDelete, .tone = Tone::Danger }));
    for (uint32_t layer = state.layerCount; layer-- > 0;) {
        const auto label = trf(panel.arena(),
            layers.waterLayer == layer ? MakerText::LayerNumberWater : MakerText::LayerNumber,
            { { "number", layer + 1 } });
        rows.action(panel.control(firstLayerId + layer, label,
            { .command = MakerCommand::SelectLayer, .layer = layer },
            { .tone = selectedTone(state.layer == layer) }));
    }
}

void appendLevelProperties(
    PanelBuilder& panel,
    const MakerLevelPropertyPanel& properties,
    SliderValues& sliders)
{
    appendLevelType(panel, properties.levelType);
    if (properties.levelType == LevelType::Floating) appendIslandBiome(panel, properties.islandBiome);
    appendBoardLighting(panel, properties, sliders.lighting);
    appendBoardWeather(panel, properties.weather, sliders.weather);
    if (properties.water) appendBoardWater(panel, properties, sliders.water);
}

// What a slider of the panel was dragged to, if one was. A setting of the
// level lands on the steps that its buttons take.
std::optional<MakerViewAction> sliderAction(
    const MakerViewState& state,
    SliderValues sliders,
    bool sliding)
{
    const auto& properties = state.levelPanel;
    if (sliders.lighting != properties.lighting) {
        for (const auto& angle : sunAngles) {
            float& value = sliders.lighting.*angle.value;
            if (value != properties.lighting.*angle.value)
                value = roundedToStep(value, sunAngleStep, angle.minimum, angle.maximum);
        }
        return MakerViewAction { .command = MakerCommand::SetLighting,
                                 .lighting = sliders.lighting, .sliding = sliding };
    }
    if (properties.water && sliders.water != *properties.water) {
        auto previous = *properties.water;
        const auto before = waterValues(previous);
        const auto after = waterValues(sliders.water);
        for (std::size_t i = 0; i < waterFields.size(); ++i) {
            if (*after[i] != *before[i])
                *after[i] = roundedToStep(*after[i], waterStep, waterFields[i].minimum, waterFields[i].maximum);
        }
        return MakerViewAction { .command = MakerCommand::SetWaterLook,
                                 .water = sliders.water, .sliding = sliding };
    }
    if (properties.weather && sliders.weather != *properties.weather) {
        for (const auto& field : weatherFields) {
            float& value = sliders.weather.*field.value;
            if (value != *properties.weather.*field.value)
                value = roundedToStep(value, field.step, field.minimum, field.maximum);
        }
        return MakerViewAction { .command = MakerCommand::SetWeather,
                                 .weather = sliders.weather, .sliding = sliding };
    }
    if (sliders.brush != state.groundPaint.brush) {
        return MakerViewAction { .command = MakerCommand::GroundPaint,
            .ground = { .command = MakerGroundPaintAction::Command::SetBrush, .brush = sliders.brush } };
    }
    return std::nullopt;
}

struct PanelIdentity {
    MakerPanel panel;
    MakerText title;
    std::string_view scope;
    std::string_view scrollbar;
};
constexpr std::array panelIdentities {
    PanelIdentity { MakerPanel::Layers, MakerText::Layers, "Maker Layers", "maker.layers.scroll" },
    PanelIdentity { MakerPanel::GroundPaint, MakerText::GroundPaint, "Maker Ground Paint", "maker.ground.scroll" },
    PanelIdentity { MakerPanel::MeshDecorations, MakerText::MeshDecorations,
                    "Maker Mesh Decorations", "maker.meshes.scroll" },
    PanelIdentity { MakerPanel::TileDecorations, MakerText::TileDecorations,
                    "Maker Tile Decorations", "maker.tileDecorations.scroll" },
    PanelIdentity { MakerPanel::LevelProperties, MakerText::LevelProperties,
                    "Maker Level Properties", "maker.levelProperties.scroll" },
    PanelIdentity { MakerPanel::TileProperties, MakerText::TileProperties,
                    "Maker Tile Properties", "maker.tileProperties.scroll" },
};

void drawPanelTitle(const PanelFrame& frame, std::string_view title)
{
    auto& ui = frame.ui;
    const auto& palette = frame.layout.palette;
    const float scale = frame.layout.scale;
    const Vec2 start = palette.position + Vec2 { 10.0f, 10.0f } * scale;
    ui.pushClip(palette);
    drawFittedHeading(ui, start, title, ink, 22.0f * scale,
        std::max(0.0f, frame.toolbar[MakerCommand::ToggleOverworldMode].bounds.position.x - start.x - 6.0f * scale));
    ui.divider({ palette.position + Vec2 { 10.0f, 32.0f } * scale,
                 { std::max(0.0f, palette.size.x - 20.0f * scale), scale } });
    ui.popClip();
}

// Under the title, with room for a scrollbar at the right.
UiRect panelContent(const MakerLayout& layout)
{
    const auto& palette = layout.palette;
    return { palette.position + Vec2 { 10.0f, 40.0f } * layout.scale,
             { std::max(0.0f, palette.size.x - 29.0f * layout.scale),
               std::max(0.0f, palette.size.y - 43.0f * layout.scale) } };
}

constexpr UiControlId firstProblemId = 100;
constexpr float problemHeight = 64.0f;
constexpr float problemStride = problemHeight + 5.0f;

// Tab enters the list after the last toolbar control, and Shift Tab before
// the first. The rows out of sight have no region, so the way through the
// list is worked out here.
std::optional<std::size_t> steppedProblem(
    const PanelFrame& frame,
    bool forward,
    std::size_t count)
{
    const auto usable = [](const ToolbarControl& control) {
        return control.enabled && control.bounds.size.x > 0.0f && control.bounds.size.y > 0.0f;
    };
    if (frame.focus >= firstProblemId && frame.focus - firstProblemId < count) {
        const auto row = static_cast<std::size_t>(frame.focus - firstProblemId);
        if (forward) return row + 1 < count ? std::optional { row + 1 } : std::nullopt;
        return row > 0 ? std::optional { row - 1 } : std::nullopt;
    }
    auto entrance = std::optional<MakerCommand> {};
    for (const auto& control : frame.toolbar) {
        if (!usable(control)) continue;
        entrance = control.command;
        if (!forward) break;
    }
    if (!entrance || frame.focus != commandId(*entrance)) return std::nullopt;
    return forward ? 0 : count - 1;
}

void drawProblem(
    UiContext& ui,
    UiRect row,
    const MakerSession::Problem& problem,
    bool focused,
    float scale)
{
    constexpr std::size_t shownLines = 2;
    const float textWidth = row.size.x - 16.0f * scale;
    const float textSize = 14.0f * scale;
    const auto textInk = [&](Vec4 color) {
        return focused ? uiControls::buttonInk(Tone::Normal, true) : color;
    };
    ui.pushClip(row);
    const auto& lines = ui.wrapText(problem.message, textWidth, textSize);
    for (std::size_t line = 0; line < std::min(shownLines, lines.size()); ++line) {
        const bool cut = line + 1 == shownLines && lines.size() > shownLines;
        const std::string_view label =
            cut ? joinText(ui.frameArena(), { lines[line], "\xe2\x80\xa6" }) : std::string_view(lines[line]);
        ui.text(row.position + Vec2 { 8.0f, 7.0f + static_cast<float>(line) * 17.0f } * scale,
            label, textInk(errorInk), fitLabel(ui, label, textSize, textWidth));
    }
    std::string_view location = problem.screen
        ? trf(ui.frameArena(), MakerText::ScreenNumber, { { "number", *problem.screen } })
        : tr(MakerText::Board);
    if (const auto& cell = problem.cell) {
        location = trf(ui.frameArena(), MakerText::ProblemLocation,
            { { "place", location }, { "x", cell->x }, { "y", cell->y }, { "layer", cell->z + 1 } });
    }
    ui.text(row.position + Vec2 { 8.0f, 44.0f } * scale, location,
        textInk(mutedInk), fitLabel(ui, location, 13.0f * scale, textWidth));
    ui.popClip();
}

} // namespace

std::string_view splatBrushFieldName(SplatBrushField field)
{
    constexpr std::array names {
        MakerText::RadiusTiles, MakerText::Hardness, MakerText::Opacity, MakerText::BrushFlow,
        MakerText::BrushSpacing, MakerText::BrushScatter, MakerText::BrushSizeJitter, MakerText::BrushAngle,
        MakerText::BrushAngleJitter, MakerText::BrushGrain, MakerText::BrushGrainSize, MakerText::BrushSmoothing,
    };
    static_assert(names.size() == splatBrushFields.size());
    return tr(names[static_cast<std::size_t>(field)]);
}

MakerViewAction drawDetailsPanel(const PanelFrame& frame)
{
    auto& ui = frame.ui;
    const auto& layout = frame.layout;
    const auto& state = frame.state;
    const auto& input = frame.input;
    const auto& identity = *std::ranges::find(panelIdentities, state.panel, &PanelIdentity::panel);
    drawPanelTitle(frame, tr(identity.title));

    PanelBuilder panel(ui, panelContent(layout), layout.scale, frame.scroll);
    SliderValues sliders { .brush = state.groundPaint.brush,
                           .lighting = state.levelPanel.lighting,
                           .water = state.levelPanel.water.value_or(BoardWater {}),
                           .weather = state.levelPanel.weather.value_or(BoardWeather {}) };
    switch (state.panel) {
    case MakerPanel::Layers:
        appendLayers(panel, state);
        break;
    case MakerPanel::GroundPaint:
        appendGroundPaint(panel, state, input, sliders.brush);
        break;
    case MakerPanel::MeshDecorations:
    case MakerPanel::TileDecorations:
        appendDecorations(panel, state);
        break;
    case MakerPanel::LevelProperties:
        appendLevelProperties(panel, state.levelPanel, sliders);
        break;
    default:
        appendTileProperties(panel, state, input);
        break;
    }

    ArenaArray<UiControlRegion> regions(ui.frameArena(), frame.toolbar.size());
    for (const auto& control : frame.toolbar)
        regions.push_back({ commandId(control.command), control.bounds, control.enabled });
    const auto interaction = panel.rows.resolve(identity.scope, identity.scrollbar, regions, frame.focus,
        { .navigation = input.navigation,
          .wheelY = input.wheelY,
          .wheelPosition = input.wheelPosition,
          .interactive = input.interactive });
    MakerViewAction result {
        .command = drawToolbar(ui, layout, state, frame.toolbar, interaction, true)
    };
    if (const auto activated = panel.rows.draw(interaction)) {
        const auto action = std::ranges::find(
            panel.actions, activated, &std::pair<UiControlId, MakerViewAction>::first);
        if (action != panel.actions.end()) result = action->second;
    }
    if (const auto dragged = sliderAction(state, sliders, ui.mouseDown())) result = *dragged;
    if (input.interactive && state.panel == MakerPanel::TileProperties && !state.linkMarkers.empty())
        drawLinkOverlay(ui, state.linkViewport.value_or(layout.board), layout.scale,
            state.linkLines, state.linkMarkers);
    return result;
}

MakerViewAction drawProblemsPanel(const PanelFrame& frame)
{
    auto& ui = frame.ui;
    auto& scroll = frame.scroll;
    const auto& input = frame.input;
    const auto& problems = frame.state.problems;
    const float scale = frame.layout.scale;
    const auto count = problems.size();
    drawPanelTitle(frame, count == 0
        ? tr(MakerText::Problems)
        : trf(ui.frameArena(), MakerText::ProblemsCount, { { "count", count } }));

    const UiRect list = panelContent(frame.layout);
    const float listHeight = list.size.y / scale;
    scroll.setExtents(listHeight,
        std::max(0.0f, static_cast<float>(count) * problemStride - (problemStride - problemHeight)));
    UiNavigation navigation = input.navigation;
    if (input.interactive) {
        scroll.scrollWheel(ui, list, input.wheelY, input.wheelPosition);
        if (count != 0 && list.size.x > 0.0f && list.size.y > 0.0f && movesFocus(ui, navigation)) {
            if (const auto problem = steppedProblem(frame, navigation.next, count)) {
                frame.focus = firstProblemId + *problem;
                const float top = static_cast<float>(*problem) * problemStride;
                scroll.reveal(top, top + problemHeight);
                navigation.previous = navigation.next = false;
            }
        }
        scroll.drawScrollbar(ui, "maker.problems.scroll",
            { { list.position.x + list.size.x + 5.0f * scale, list.position.y },
              { 6.0f * scale, list.size.y } });
    }
    const auto first = std::min(count, static_cast<std::size_t>(scroll.offset() / problemStride));
    const auto end = std::min(count,
        static_cast<std::size_t>(std::ceil((scroll.offset() + listHeight) / problemStride)));
    const auto rowBounds = [&](std::size_t index) -> UiRect {
        const float top = static_cast<float>(index) * problemStride - scroll.offset();
        return { list.position + Vec2 { 0.0f, top * scale }, { list.size.x, problemHeight * scale } };
    };
    UiInteraction interaction;
    if (input.interactive) {
        ArenaArray<UiControlRegion> regions(ui.frameArena(), frame.toolbar.size() + end - first);
        for (const auto& control : frame.toolbar)
            regions.push_back({ commandId(control.command), control.bounds, control.enabled });
        ui.pushClip(list);
        for (std::size_t i = first; i < end; ++i)
            regions.push_back({ firstProblemId + i, ui.visibleRect(rowBounds(i)) });
        ui.popClip();
        interaction = ui.resolveControls("Maker Problems", regions, frame.focus, navigation);
        frame.focus = interaction.focused;
    }

    MakerViewAction result {
        .command = drawToolbar(ui, frame.layout, frame.state, frame.toolbar, interaction, true)
    };
    ui.pushClip(list);
    if (count == 0) ui.text(list.position, tr(MakerText::NoProblemsFound), mutedInk, 14.0f * scale);
    for (std::size_t i = first; i < end; ++i) {
        const UiRect row = rowBounds(i);
        if (row.size.x <= 16.0f * scale || ui.visibleRect(row).size.y <= 0.0f) continue;
        const UiControlId id = firstProblemId + i;
        if (uiControls::button(ui, interaction, id, row, "", Tone::Normal, scale))
            result = { .command = MakerCommand::JumpToProblem, .problem = i };
        drawProblem(ui, row, problems[i], interaction.focused == id, scale);
    }
    ui.popClip();
    return result;
}

} // namespace sokoban::makerView
