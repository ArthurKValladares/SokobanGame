#include "engine/LinkColors.hpp"

#include "engine/AuthoredRecords.hpp"
#include "engine/Lookup.hpp"
#include "engine/TileTypes.hpp"

#include <cmath>
#include <optional>
#include <stdexcept>
#include <utility>

namespace sokoban::linkColors {
namespace {

// Unlinked pressure plates from boards authored before color grouping get
// this, unless a device already uses it.
constexpr Vec3 unlinkedPlateColor { 0.55f, 0.55f, 0.55f };

// Every signal source, uncovered or beneath an occupant, in the order of the
// board's cells.
std::vector<GridPosition3> sourceCells(const Puzzle::Definition& definition)
{
    std::vector<GridPosition3> cells;
    authored::forEachCell(definition.layers, [&](GridPosition3 cell, char symbol) {
        if (tileTypeIsSignalSource(charToTileType(symbol).value_or(TileType::Air))) cells.push_back(cell);
    });
    for (const Puzzle::Plate& plate : definition.plates) {
        if (tileTypeIsSignalSource(plate.tile)) cells.push_back(plate.cell);
    }
    std::ranges::sort(cells, {}, gridOrder);
    return cells;
}

// A linked device, seen only as a color and an explicit list of plates.
struct Device {
    Vec3* color = nullptr;
    std::vector<GridPosition3> plates;
};

const Device* firstDrivenBy(const std::vector<Device>& devices, GridPosition3 cell)
{
    const auto found = std::ranges::find_if(devices, [&](const Device& device) {
        return contains(device.plates, cell);
    });
    return found == devices.end() ? nullptr : &*found;
}

std::vector<Puzzle::LinkColor> sourceColors(const std::vector<GridPosition3>& cells,
    const std::vector<Device>& devices, const std::vector<Puzzle::LinkColor>& stored)
{
    std::vector<Puzzle::LinkColor> colors;
    colors.reserve(cells.size());
    for (const GridPosition3 cell : cells) {
        const Device* driven = firstDrivenBy(devices, cell);
        const auto* own = findIn(stored, cell, &Puzzle::LinkColor::cell);
        colors.push_back({ .cell = cell,
            .color = driven ? *driven->color : own ? own->color : unlinkedPlateColor });
    }
    return colors;
}

bool groupsMatchLinks(const std::vector<Device>& devices, const std::vector<Puzzle::LinkColor>& sources)
{
    return std::ranges::all_of(devices, [&](const Device& device) {
        std::vector<GridPosition3> grouped;
        for (const Puzzle::LinkColor& source : sources) {
            if (same(source.color, *device.color)) grouped.push_back(source.cell);
        }
        return grouped == device.plates;
    });
}

// Devices with the same plate list share one color. Every other device gets one
// of its own, and a plate that drives nothing one that no device has.
void separateGroups(const std::vector<GridPosition3>& cells, std::vector<Device>& devices,
    std::vector<Puzzle::LinkColor>& stored)
{
    Keys taken;
    std::vector<const Device*> groups;
    for (Device& device : devices) {
        const auto group = std::ranges::find_if(groups, [&](const Device* other) {
            return !device.plates.empty() && other->plates == device.plates;
        });
        if (group != groups.end()) {
            *device.color = *(*group)->color;
            continue;
        }
        if (taken.contains(key(*device.color))) *device.color = unused(taken);
        taken.insert(key(*device.color));
        groups.push_back(&device);
    }
    for (const GridPosition3 cell : cells) {
        if (firstDrivenBy(devices, cell)) continue;
        auto* own = findIn(stored, cell, &Puzzle::LinkColor::cell);
        if (!taken.contains(key(own ? own->color : unlinkedPlateColor))) continue;
        const Vec3 replacement = unused(taken);
        if (own) own->color = replacement;
        else stored.push_back({ .cell = cell, .color = replacement });
    }
}

} // namespace

Key key(Vec3 color)
{
    const auto channel = [](float value) {
        return std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f);
    };
    return { channel(color.x), channel(color.y), channel(color.z) };
}

bool same(Vec3 left, Vec3 right)
{
    return key(left) == key(right);
}

bool valid(Vec3 color)
{
    return std::ranges::all_of(std::array { color.x, color.y, color.z },
        [](float channel) { return std::isfinite(channel) && channel >= 0.0f && channel <= 1.0f; });
}

Keys used(const Puzzle::Definition& definition)
{
    Keys keys;
    const auto add = [&](const auto& record) { keys.insert(key(record.color)); };
    forEachWired(definition, add);
    std::ranges::for_each(definition.objectLinks, add);
    std::ranges::for_each(definition.linkGroupNames, add);
    return keys;
}

Vec3 unused(const Keys& taken)
{
    // Spread early picks around the hue circle.
    for (int attempt = 0; attempt < 1024; ++attempt) {
        const float hue = std::fmod(
            0.11f + static_cast<float>(attempt) * 0.6180339887f, 1.0f);
        const float sector = hue * 6.0f;
        const float fraction = sector - std::floor(sector);
        const float value = 0.95f;
        const float low = value * (1.0f - 0.7f);
        const float falling = value * (1.0f - 0.7f * fraction);
        const float rising = value * (1.0f - 0.7f * (1.0f - fraction));
        Vec3 color {};
        switch (static_cast<int>(sector) % 6) {
        case 0: color = { value, rising, low }; break;
        case 1: color = { falling, value, low }; break;
        case 2: color = { low, value, rising }; break;
        case 3: color = { low, falling, value }; break;
        case 4: color = { rising, low, value }; break;
        default: color = { value, low, falling }; break;
        }
        if (!taken.contains(key(color))) return color;
    }
    // A large board can have them all. Go on through the rest of RGB.
    for (long rgb = 0; rgb < 0x1000000; ++rgb) {
        const Key next { rgb >> 16, (rgb >> 8) & 255, rgb & 255 };
        if (!taken.contains(next)) {
            return { static_cast<float>(next[0]) / 255.0f,
                static_cast<float>(next[1]) / 255.0f, static_cast<float>(next[2]) / 255.0f };
        }
    }
    throw std::runtime_error("No unused link colors remain.");
}

Vec3 unusedFrom(uint32_t rgb, const Keys& taken)
{
    const auto channel = [&rgb](int shift) { return static_cast<float>((rgb >> shift) & 0xff) / 255.0f; };
    while (true) {
        const Vec3 color { channel(16), channel(8), channel(0) };
        if (!taken.contains(key(color))) return color;
        rgb = (rgb + 0x9e3779) & 0xffffff;
    }
}

void PortalColors::avoid(const Puzzle::Definition& definition)
{
    for (const auto& portal : definition.portals) taken_.insert(key(portal.color));
}

Vec3 PortalColors::take()
{
    const Vec3 color = unusedFrom(0x53b6d1, taken_);
    taken_.insert(key(color));
    return color;
}

bool nameTaken(std::span<const Puzzle::LinkGroupName> groups,
    Puzzle::LinkGroupKind kind, std::string_view name, const Puzzle::LinkGroupName* except)
{
    const auto lower = [](char value) {
        return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
    };
    return std::ranges::any_of(groups, [&](const Puzzle::LinkGroupName& group) {
        return &group != except && group.kind == kind &&
            std::ranges::equal(group.name, name, {}, lower, lower);
    });
}

void addSourceColors(Puzzle::Definition& definition)
{
    Keys taken = used(definition);
    for (const GridPosition3 cell : sourceCells(definition)) {
        if (contains(definition.linkColors, cell, &Puzzle::LinkColor::cell)) continue;
        std::optional<Vec3> color;
        forEachDevice(definition, [&](const auto& device) {
            if (!color && contains(device.pressurePlates, cell)) color = device.color;
        });
        if (!color) {
            color = unused(taken);
            taken.insert(key(*color));
        }
        definition.linkColors.push_back({ .cell = cell, .color = *color });
    }
    std::ranges::sort(definition.linkColors, {},
        [](const Puzzle::LinkColor& source) { return gridOrder(source.cell); });
}

Grouping groupByColor(Puzzle::Definition& definition)
{
    std::vector<Device> devices;
    forEachDevice(definition, [&](auto& record) {
        // From here on the colors are the links.
        auto plates = std::exchange(record.pressurePlates, {});
        std::ranges::sort(plates, {}, gridOrder);
        devices.push_back({ .color = &record.color, .plates = std::move(plates) });
    });
    const std::vector<GridPosition3> cells = sourceCells(definition);
    Grouping result;
    auto sources = sourceColors(cells, devices, definition.linkColors);
    if (!groupsMatchLinks(devices, sources)) {
        separateGroups(cells, devices, definition.linkColors);
        sources = sourceColors(cells, devices, definition.linkColors);
        result = { .recolored = true, .regrouped = !groupsMatchLinks(devices, sources) };
    }
    definition.linkColors = std::move(sources);
    return result;
}

void listSources(Puzzle::Definition& definition)
{
    std::vector<Puzzle::LinkColor> idle;
    for (const Puzzle::LinkColor& source : definition.linkColors) {
        bool linked = false;
        forEachDevice(definition, [&](auto& device) {
            if (!same(source.color, device.color)) return;
            device.pressurePlates.push_back(source.cell);
            linked = true;
        });
        if (!linked) idle.push_back(source);
    }
    definition.linkColors = std::move(idle);
}

} // namespace sokoban::linkColors
