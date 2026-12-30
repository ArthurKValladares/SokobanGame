#include "engine/PuzzleEditor.hpp"

#include "engine/BeamConfig.hpp"
#include "engine/EditorParts.hpp"
#include "engine/ElevatorRoute.hpp"
#include "engine/LinkColors.hpp"
#include "engine/Lookup.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

// What drives what: link colors and groups, the wires that the Maker draws
// between endpoints, and the settings of linked devices.
namespace sokoban {
namespace {

using linkColors::same;
using Endpoint = PuzzleEditor::LinkEndpoint;
using Kind = PuzzleEditor::LinkEndpointKind;
using GroupKind = Puzzle::LinkGroupKind;

// Portals only have pairs, and red emitters nothing but their color.
bool canHaveGroup(Endpoint endpoint)
{
    return endpoint.kind != Kind::Portal && endpoint.kind != Kind::GateColor;
}

constexpr std::string_view heroesStayApart =
    "Only heroes of one kind can move as one, and not together with objects.";

GroupKind groupKind(Endpoint endpoint)
{
    return endpoint.kind == Kind::Object ? GroupKind::Object : GroupKind::Device;
}

void addSource(auto& device, GridPosition3 source)
{
    device.pressurePlates.push_back(source);
    std::ranges::sort(device.pressurePlates, {}, gridOrder);
}

} // namespace

// Colors.

void PuzzleEditor::setActiveLinkColor(Vec3 color)
{
    activeLinkColor_ = { std::clamp(color.x, 0.0f, 1.0f),
        std::clamp(color.y, 0.0f, 1.0f), std::clamp(color.z, 0.0f, 1.0f) };
}

Vec3 PuzzleEditor::unusedLinkColor() const
{
    return linkColors::unused(linkColors::used(document_));
}

std::optional<Vec3> PuzzleEditor::objectLinkColorAt(GridPosition3 cell) const
{
    const auto* object = editorParts::recordAt(document_.objectLinks, cell);
    return object ? std::optional(object->color) : std::nullopt;
}

bool PuzzleEditor::canSyncWith(GridPosition3 cell, Vec3 color) const
{
    return std::ranges::all_of(document_.objectLinks, [&](const Puzzle::ObjectLink& link) {
        return link.cell == cell || !same(link.color, color) ||
            heroStartingAt(link.cell) == heroStartingAt(cell);
    });
}

std::optional<CharacterType> PuzzleEditor::heroStartingAt(GridPosition3 cell) const
{
    const TileType tile = authoredTileAt(cell);
    if (!tileTypeIsPlayerStart(tile)) return std::nullopt;
    return characterForStartTile(tile, document_.character.value_or(CharacterType::Rogue));
}

std::optional<Vec3> PuzzleEditor::linkColorAt(GridPosition3 cell) const
{
    std::optional<Vec3> color = objectLinkColorAt(cell);
    linkColors::forEachWired(document_, [&](const auto& record) {
        if (!color && record.cell == cell) color = record.color;
    });
    return color;
}

std::vector<GridPosition3> PuzzleEditor::linkedPressurePlates(Vec3 color) const
{
    std::vector<GridPosition3> plates;
    for (const Puzzle::LinkColor& plate : document_.linkColors) {
        if (same(plate.color, color)) plates.push_back(plate.cell);
    }
    return plates;
}

bool PuzzleEditor::setLinkColor(GridPosition3 cell, Vec3 color)
{
    if (!linkColors::valid(color)) return refuse("Link colors must be between zero and one.");
    // A movable can stand on a linkable plate at the same cell. The brush
    // targets the visible object, so do not silently recolor what is
    // underneath it.
    const TileType tile = authoredTileAt(cell);
    const bool movable = tileTypeCanSyncMoves(tile);
    const auto current = movable ? objectLinkColorAt(cell) : linkColorAt(cell);
    if (!current && !movable && !tileTypeIsPortal(tile)) {
        return refuse("Only signal sources, devices, movable objects and heroes have link colors.");
    }
    if (movable && !canSyncWith(cell, color)) return refuse(heroesStayApart);
    if (current && same(*current, color)) return false;
    return edit([&] {
        const auto recolor = [&](auto& record) {
            if (record.cell == cell) record.color = color;
        };
        if (!current && movable) {
            editorParts::insertByCell(document_.objectLinks, Puzzle::ObjectLink { .cell = cell, .color = color });
        } else if (!current) {
            editorParts::insertByCell(document_.portals, Puzzle::Portal { .cell = cell, .color = color });
        } else if (movable) {
            std::ranges::for_each(document_.objectLinks, recolor);
        } else {
            linkColors::forEachWired(document_, recolor);
        }
        const auto count = [&](const auto& records, std::string_view name) {
            const auto members = std::ranges::count_if(
                records, [&](const auto& record) { return same(record.color, color); });
            return std::to_string(members) + " " + std::string(name) + (members == 1 ? "" : "s");
        };
        document_.status = "Recolored; that color now groups " + count(document_.linkColors, "signal source") +
            " and " + count(document_.objectLinks, "movable object") + ".";
    });
}

bool PuzzleEditor::paintLinkColorAt(GridPosition3 pickedCell)
{
    if (!overBoard({ pickedCell.x, pickedCell.y, 0 })) return false;
    const auto target = topCell(pickedCell);
    if (!target || (!linkColorAt(*target) && !tileTypeCanSyncMoves(authoredTileAt(*target)) &&
            !tileTypeIsPortal(documentPlateAt(*target).value_or(TileType::Air)))) {
        return refuse(
            "The link-color brush paints pressure plates, buttons, levers, gates, rotators, lock plates, pistons, "
            "minecarts, portals, movable objects and heroes.");
    }
    return setLinkColor(*target, activeLinkColor_);
}

// Groups.

const std::vector<PuzzleEditor::LinkGroup>& PuzzleEditor::linkGroupsView() const
{
    const auto forEachInput = [&](const auto& visit) {
        const auto add = [&](const auto& records, std::vector<GridPosition3> LinkGroup::* members) {
            for (const auto& record : records) {
                if (linkColors::isLinked(record)) visit(LinkInput { record.cell, record.color, members });
            }
        };
        add(document_.linkColors, &LinkGroup::pressurePlates);
        add(document_.gates, &LinkGroup::gates);
        add(document_.rotators, &LinkGroup::rotators);
        add(document_.lockPlates, &LinkGroup::lockPlates);
        add(document_.minecarts, &LinkGroup::minecarts);
        add(document_.pistons, &LinkGroup::pistons);
        add(document_.portals, &LinkGroup::portals);
        add(document_.objectLinks, &LinkGroup::objects);
    };
    std::size_t count = 0;
    bool changed = false;
    forEachInput([&](const LinkInput& input) {
        changed |= count >= cachedLinkInputs_.size() || cachedLinkInputs_[count] != input;
        ++count;
    });
    if (!changed && count == cachedLinkInputs_.size()) return cachedLinkGroups_;

    cachedLinkInputs_.clear();
    cachedLinkGroups_.clear();
    forEachInput([&](const LinkInput& input) {
        cachedLinkInputs_.push_back(input);
        auto group = std::ranges::find_if(cachedLinkGroups_,
            [&](const LinkGroup& candidate) { return same(candidate.color, input.color); });
        if (group == cachedLinkGroups_.end()) {
            group = cachedLinkGroups_.insert(group, LinkGroup { .color = input.color });
        }
        ((*group).*input.members).push_back(input.cell);
    });
    return cachedLinkGroups_;
}

bool PuzzleEditor::hasLinkGroup(GroupKind kind, Vec3 color) const
{
    return !linkGroupName(kind, color).empty() ||
        std::ranges::any_of(linkGroupsView(), [&](const LinkGroup& group) {
            return same(group.color, color) && (kind == GroupKind::Object
                ? !group.objects.empty() : group.hasDevice() || !group.pressurePlates.empty());
        });
}

bool PuzzleEditor::recolorLinkGroup(Vec3 from, Vec3 to)
{
    const auto exists = [&](Vec3 color) {
        return std::ranges::any_of(linkGroupsView(),
            [&](const LinkGroup& group) { return same(group.color, color); });
    };
    if (same(from, to) || !exists(from)) return false;
    return edit(exists(to) ? "Merged two link groups." : "Recolored a link group.", [&] {
        const auto recolor = [&](auto& record) {
            if (same(record.color, from)) record.color = to;
        };
        linkColors::forEachWired(document_, recolor);
        std::ranges::for_each(document_.objectLinks, recolor);
        if (same(activeLinkColor_, from)) activeLinkColor_ = to;
    });
}

std::string_view PuzzleEditor::linkGroupName(GroupKind kind, Vec3 color) const
{
    for (const Puzzle::LinkGroupName& group : document_.linkGroupNames) {
        if (group.kind == kind && same(group.color, color)) return group.name;
    }
    return {};
}

bool PuzzleEditor::setLinkGroupName(GroupKind kind, Vec3 color, std::string name)
{
    if (!linkColors::valid(color) || !hasLinkGroup(kind, color)) return false;
    auto& names = document_.linkGroupNames;
    const auto own = std::ranges::find_if(names,
        [&](const auto& group) { return group.kind == kind && same(group.color, color); });
    if (!name.empty()) {
        if (!Puzzle::isValidLinkGroupName(name)) return refuse("Enter a valid group name.");
        if (linkColors::nameTaken(names, kind, name, own == names.end() ? nullptr : &*own)) {
            return refuse("A group with that name already exists.");
        }
    }
    if (linkGroupName(kind, color) == name) return false;
    return edit("Updated link group name.", [&] {
        if (own == names.end()) names.push_back({ .kind = kind, .color = color, .name = std::move(name) });
        else if (name.empty()) names.erase(own);
        else own->name = std::move(name);
    });
}

void PuzzleEditor::nameNewLinkGroup(GroupKind kind, Vec3 color)
{
    if (!linkGroupName(kind, color).empty()) return;
    const std::string prefix = kind == GroupKind::Object ? "Sync group " : "Device group ";
    std::size_t number = 1;
    while (linkColors::nameTaken(document_.linkGroupNames, kind, prefix + std::to_string(number))) ++number;
    document_.linkGroupNames.push_back({ .kind = kind, .color = color, .name = prefix + std::to_string(number) });
}

// Endpoints, which are what the Maker connects.

void PuzzleEditor::enableExplicitLinkEditing()
{
    if (!document_.layers.empty()) {
        throw std::logic_error("Enable explicit links before opening a document.");
    }
    explicitLinkEditing_ = true;
}

std::optional<Endpoint> PuzzleEditor::linkEndpointAt(GridPosition3 cell) const
{
    if (tileTypeIsMinecart(authoredTileAt(cell))) return LinkEndpoint { cell, Kind::Device };
    for (const auto kind : { Kind::GateColor, Kind::Object, Kind::Source, Kind::Device, Kind::Portal }) {
        // The plate under a hero is linked more often than the hero is.
        if (kind == Kind::Object && tileTypeIsPlayerStart(authoredTileAt(cell))) continue;
        if (hasLinkEndpoint({ cell, kind })) return LinkEndpoint { cell, kind };
    }
    if (hasLinkEndpoint({ cell, Kind::Object })) return LinkEndpoint { cell, Kind::Object };
    return std::nullopt;
}

bool PuzzleEditor::hasLinkEndpoint(LinkEndpoint endpoint) const
{
    const auto top = authoredTileAt(endpoint.cell);
    const auto plate = documentPlateAt(endpoint.cell).value_or(TileType::Air);
    switch (endpoint.kind) {
    case Kind::Source: return tileTypeIsSignalSource(plate);
    case Kind::Device:
        return top == TileType::Gate || tileTypeIsPiston(top) || tileTypeIsMinecart(top) ||
            tileTypeIsRotator(plate) || tileTypeIsLockPlate(plate);
    case Kind::Portal: return tileTypeIsPortal(plate);
    case Kind::Object: return tileTypeCanSyncMoves(top);
    case Kind::GateColor: return tileTypeIsBeamEmitter(top) && beamColorForTile(top) == BeamColor::Red;
    }
    return false;
}

std::optional<Vec3> PuzzleEditor::linkEndpointColor(LinkEndpoint endpoint) const
{
    const auto colorIn = [&](const auto& records) {
        const auto* record = editorParts::recordAt(records, endpoint.cell);
        return record ? std::optional(record->color) : std::nullopt;
    };
    switch (endpoint.kind) {
    case Kind::Source: return colorIn(document_.linkColors);
    case Kind::Portal: return colorIn(document_.portals);
    case Kind::Object: return colorIn(document_.objectLinks);
    case Kind::Device: {
        std::optional<Vec3> color;
        linkColors::forEachDevice(document_, [&](const auto& device) {
            if (!color && device.cell == endpoint.cell) color = device.color;
        });
        return color;
    }
    case Kind::GateColor:
        if (hasLinkEndpoint(endpoint)) return config::beamLightColor(BeamColor::Red);
        break;
    }
    return std::nullopt;
}

void PuzzleEditor::collectLinkSources(GridPosition3 cell, auto& sources) const
{
    if (explicitLinkEditing_) {
        linkColors::forEachDevice(document_, [&](const auto& device) {
            if (device.cell != cell) return;
            sources.clear();
            for (const GridPosition3 plate : device.pressurePlates) sources.push_back(plate);
        });
    } else if (const auto color = linkEndpointColor({ cell, Kind::Device })) {
        for (const Puzzle::LinkColor& plate : document_.linkColors) {
            if (same(plate.color, *color)) sources.push_back(plate.cell);
        }
    }
}

std::vector<GridPosition3> PuzzleEditor::linkSourcesForDevice(GridPosition3 cell) const
{
    std::vector<GridPosition3> sources;
    collectLinkSources(cell, sources);
    return sources;
}

void PuzzleEditor::appendLinkSourcesForDevice(GridPosition3 cell, ArenaVector<GridPosition3>& sources) const
{
    collectLinkSources(cell, sources);
}

void PuzzleEditor::collectDevicesDrivenBy(GridPosition3 source, auto& devices) const
{
    const auto color = linkEndpointColor({ source, Kind::Source });
    linkColors::forEachDevice(document_, [&](const auto& device) {
        const bool driven = explicitLinkEditing_
            ? contains(device.pressurePlates, source) : color && same(device.color, *color);
        if (driven) devices.push_back(device.cell);
    });
}

std::vector<GridPosition3> PuzzleEditor::devicesDrivenBy(GridPosition3 source) const
{
    std::vector<GridPosition3> devices;
    collectDevicesDrivenBy(source, devices);
    return devices;
}

void PuzzleEditor::appendDevicesDrivenBy(GridPosition3 source, ArenaVector<GridPosition3>& devices) const
{
    collectDevicesDrivenBy(source, devices);
}

bool PuzzleEditor::isGrouped(LinkEndpoint endpoint, Vec3 color) const
{
    if (!linkGroupName(GroupKind::Device, color).empty() || linkedPressurePlates(color).size() > 1) return true;
    bool grouped = false;
    linkColors::forEachDevice(document_, [&](const auto& device) {
        const bool self = device.cell == endpoint.cell;
        grouped |= same(device.color, color) && !self;
        grouped |= endpoint.kind == Kind::Device
            ? self && !device.pressurePlates.empty() : contains(device.pressurePlates, endpoint.cell);
    });
    return grouped;
}

bool PuzzleEditor::portalIsPaired(LinkEndpoint endpoint) const
{
    const auto* portal = editorParts::recordAt(document_.portals, endpoint.cell);
    return portal && std::ranges::any_of(document_.portals, [&](const Puzzle::Portal& other) {
        return other.cell != portal->cell && other.scope == portal->scope && same(other.color, portal->color);
    });
}

// Gives an endpoint a color, and the wires of the group of that color.
void PuzzleEditor::updateLinkEndpoint(LinkEndpoint endpoint, Vec3 color)
{
    const auto top = authoredTileAt(endpoint.cell);
    const auto plate = documentPlateAt(endpoint.cell).value_or(TileType::Air);
    const auto setColor = [&](auto& records) {
        if (auto* record = editorParts::recordAt(records, endpoint.cell)) {
            record->color = color;
            return;
        }
        std::ranges::range_value_t<decltype(records)> added { .cell = endpoint.cell, .color = color };
        if constexpr (requires { added.initialDirection; }) added.initialDirection = railDirection(plate);
        editorParts::insertByCell(records, std::move(added));
    };
    switch (endpoint.kind) {
    case Kind::Source:
        setColor(document_.linkColors);
        linkColors::forEachDevice(document_, [&](auto& device) {
            std::erase(device.pressurePlates, endpoint.cell);
            if (same(device.color, color)) addSource(device, endpoint.cell);
        });
        break;
    case Kind::Device:
        if (top == TileType::Gate) setColor(document_.gates);
        else if (tileTypeIsPiston(top)) setColor(document_.pistons);
        else if (tileTypeIsMinecart(top)) setColor(document_.minecarts);
        else if (tileTypeIsRotator(plate)) setColor(document_.rotators);
        else if (tileTypeIsLockPlate(plate)) setColor(document_.lockPlates);
        linkColors::forEachDevice(document_, [&](auto& device) {
            if (device.cell == endpoint.cell) device.pressurePlates = linkedPressurePlates(color);
        });
        break;
    case Kind::Portal: setColor(document_.portals); break;
    case Kind::Object: setColor(document_.objectLinks); break;
    case Kind::GateColor: break;
    }
}

bool PuzzleEditor::connectLinkEndpoints(LinkEndpoint first, LinkEndpoint second)
{
    if (!explicitLinkEditing_ || !hasLinkEndpoint(first) || !hasLinkEndpoint(second) || first == second) {
        return false;
    }
    const auto are = [&](Kind one, Kind other) { return first.kind == one && second.kind == other; };
    if (first.kind == Kind::GateColor) return colorGateRed(second);
    if (second.kind == Kind::GateColor) return colorGateRed(first);
    if (are(Kind::Portal, Kind::Portal)) return pairPortals(first, second);
    if (are(Kind::Object, Kind::Object)) return linkObjects(first, second);
    if (are(Kind::Source, Kind::Device)) return wireDevice(first, second);
    if (are(Kind::Device, Kind::Source)) return wireDevice(second, first);
    return refuse(
        "Connect a source to a device, two portals, two movable objects, two heroes of one kind, "
        "or a red beam emitter to a gate.");
}

bool PuzzleEditor::colorGateRed(LinkEndpoint endpoint)
{
    auto* gate = editorParts::recordAt(document_.gates, endpoint.cell);
    if (endpoint.kind != Kind::Device || authoredTileAt(endpoint.cell) != TileType::Gate ||
        !gate || gate->enemyGate) {
        return refuse("Connect a red beam emitter to a regular gate to color it red.");
    }
    const Vec3 red = config::beamLightColor(BeamColor::Red);
    if (same(gate->color, red)) return refuse("This gate is already red.");
    // Color is an authored gate setting here. Keep actual signal wires
    // and other members of its existing group exactly as they are.
    return edit("Colored gate red.", [&] { gate->color = red; });
}

bool PuzzleEditor::pairPortals(LinkEndpoint first, LinkEndpoint second)
{
    if (portalIsPaired(first) || portalIsPaired(second)) {
        return refuse("Disconnect an assigned portal before making a new pair.");
    }
    const auto color = linkEndpointColor(first);
    return edit("Paired portals.", [&] {
        const Vec3 shared = color ? *color : unusedLinkColor();
        updateLinkEndpoint(first, shared);
        updateLinkEndpoint(second, shared);
    });
}

bool PuzzleEditor::linkObjects(LinkEndpoint first, LinkEndpoint second)
{
    const auto firstColor = linkEndpointColor(first);
    const auto secondColor = linkEndpointColor(second);
    if (firstColor && secondColor && same(*firstColor, *secondColor)) {
        return refuse("These objects already share a sync group.");
    }
    const auto hero = heroStartingAt(first.cell);
    const Vec3 shared = secondColor ? *secondColor : firstColor ? *firstColor : unusedLinkColor();
    if (hero != heroStartingAt(second.cell) || !canSyncWith(first.cell, shared) ||
        !canSyncWith(second.cell, shared)) {
        return refuse(heroesStayApart);
    }
    return edit(hero ? "These heroes move as one." : "Linked objects.", [&] {
        updateLinkEndpoint(first, shared);
        updateLinkEndpoint(second, shared);
        nameNewLinkGroup(GroupKind::Object, shared);
    });
}

bool PuzzleEditor::wireDevice(LinkEndpoint source, LinkEndpoint device)
{
    const auto sourceColor = linkEndpointColor(source);
    const auto deviceColor = linkEndpointColor(device);
    if (!sourceColor) return false;
    const auto sources = linkSourcesForDevice(device.cell);
    if (contains(sources, source.cell)) return refuse("This source already drives the device.");

    const bool deviceHasGroup = deviceColor && (!sources.empty() ||
        !linkGroupName(GroupKind::Device, *deviceColor).empty() || same(*sourceColor, *deviceColor));
    return edit("Connected source and device.", [&] {
        if (!deviceHasGroup) {
            updateLinkEndpoint(device, *sourceColor);
            nameNewLinkGroup(GroupKind::Device, *sourceColor);
            return;
        }
        // A source that is in no group yet joins the device's, and drives all
        // of it. Older boards can wire same-colored devices to different
        // sources: those are not regular members, and stay as they are.
        const bool joins = !isGrouped(source, *sourceColor);
        const auto groupSources = linkedPressurePlates(*deviceColor);
        if (joins) editorParts::recordAt(document_.linkColors, source.cell)->color = *deviceColor;
        linkColors::forEachDevice(document_, [&](auto& linked) {
            const bool member = same(linked.color, *deviceColor) && linked.pressurePlates == groupSources;
            if (linked.cell == device.cell || (joins && member)) addSource(linked, source.cell);
        });
        nameNewLinkGroup(GroupKind::Device, *deviceColor);
    });
}

bool PuzzleEditor::disconnectLinkEndpoint(LinkEndpoint endpoint)
{
    if (!explicitLinkEditing_ || !hasLinkEndpoint(endpoint) || endpoint.kind == Kind::GateColor) return false;
    const auto color = linkEndpointColor(endpoint);
    if (!color) return false;
    if (endpoint.kind == Kind::Object) {
        return edit("Disconnected.", [&] { editorParts::eraseAt(document_.objectLinks, endpoint.cell); });
    }
    const bool connected = endpoint.kind == Kind::Portal ? portalIsPaired(endpoint) : isGrouped(endpoint, *color);
    return connected && edit("Disconnected.", [&] { updateLinkEndpoint(endpoint, unusedLinkColor()); });
}

bool PuzzleEditor::assignLinkEndpoint(LinkEndpoint endpoint, Vec3 color)
{
    if (!explicitLinkEditing_ || !hasLinkEndpoint(endpoint) || !canHaveGroup(endpoint) ||
        !linkColors::valid(color)) return false;
    if (!hasLinkGroup(groupKind(endpoint), color)) return refuse("Choose an existing group.");
    if (endpoint.kind == Kind::Object && !canSyncWith(endpoint.cell, color)) return refuse(heroesStayApart);
    const auto current = linkEndpointColor(endpoint);
    return !(current && same(*current, color)) &&
        edit("Assigned to group.", [&] { updateLinkEndpoint(endpoint, color); });
}

bool PuzzleEditor::createLinkGroup(LinkEndpoint endpoint, std::string name)
{
    if (!explicitLinkEditing_ || !hasLinkEndpoint(endpoint) || !canHaveGroup(endpoint)) return false;
    const GroupKind kind = groupKind(endpoint);
    if (!Puzzle::isValidLinkGroupName(name)) return refuse("Enter a valid group name.");
    if (linkColors::nameTaken(document_.linkGroupNames, kind, name)) {
        return refuse("A group with that name already exists.");
    }
    return edit("Created link group.", [&] {
        const Vec3 color = unusedLinkColor();
        updateLinkEndpoint(endpoint, color);
        document_.linkGroupNames.push_back({ .kind = kind, .color = color, .name = std::move(name) });
    });
}

bool PuzzleEditor::recolorLinkGroup(LinkEndpoint endpoint, Vec3 color)
{
    if (!explicitLinkEditing_ || !hasLinkEndpoint(endpoint) || endpoint.kind == Kind::GateColor) return false;
    if (!linkColors::valid(color)) return refuse("Enter a valid group color.");
    const auto from = linkEndpointColor(endpoint);
    if (!from || same(*from, color)) return false;
    if (endpoint.kind == Kind::Portal) return recolorPortals(endpoint, color);

    const GroupKind kind = groupKind(endpoint);
    if (hasLinkGroup(kind, color)) return refuse("That color is already used by another group of this type.");
    return edit("Updated link group color.", [&] {
        const auto recolor = [&](auto& record) {
            if (same(record.color, *from)) record.color = color;
        };
        for (auto& group : document_.linkGroupNames) {
            if (group.kind == kind) recolor(group);
        }
        if (kind == GroupKind::Object) {
            std::ranges::for_each(document_.objectLinks, recolor);
        } else {
            // RGB identifies the group in the editor. The existing source lists
            // express the actual connections, including cross-group wires.
            std::ranges::for_each(document_.linkColors, recolor);
            linkColors::forEachDevice(document_, recolor);
        }
    });
}

bool PuzzleEditor::recolorPortals(LinkEndpoint endpoint, Vec3 color)
{
    const Puzzle::Portal selected = *editorParts::recordAt(document_.portals, endpoint.cell);
    const auto hasColor = [&](const Puzzle::Portal& portal, Vec3 wanted) {
        return portal.scope == selected.scope && same(portal.color, wanted);
    };
    if (std::ranges::any_of(document_.portals, [&](const auto& portal) { return hasColor(portal, color); })) {
        return refuse("That color is already used by other portals.");
    }
    return edit("Updated portal color.", [&] {
        for (auto& portal : document_.portals) {
            if (hasColor(portal, selected.color)) portal.color = color;
        }
    });
}

// The settings of devices.

const std::vector<std::optional<Puzzle::MinecartRoute>>& PuzzleEditor::minecartRoutesView() const
{
    if (document_.minecarts.empty()) {
        cachedRouteMinecarts_.clear();
        cachedMinecartRoutes_.clear();
        return cachedMinecartRoutes_;
    }
    if (cachedRouteLayers_ == document_.layers && cachedRoutePlates_ == document_.plates &&
        cachedRouteMinecarts_ == document_.minecarts) return cachedMinecartRoutes_;
    cachedRouteLayers_ = document_.layers;
    cachedRoutePlates_ = document_.plates;
    cachedRouteMinecarts_ = document_.minecarts;
    cachedMinecartRoutes_.clear();
    const auto railAt = [this](GridPosition3 cell) {
        return documentPlateAt(cell).value_or(authoredTileAt(cell));
    };
    for (const auto& cart : document_.minecarts) {
        auto& route = cachedMinecartRoutes_.emplace_back();
        try {
            route = Puzzle::buildMinecartRoute(cart, railAt);
        } catch (const std::runtime_error&) {
            // An unfinished track has no route until another edit changes it.
            route.reset();
        }
    }
    return cachedMinecartRoutes_;
}

bool PuzzleEditor::setElevatorLevels(std::size_t index, std::vector<int> levels)
{
    if (index >= document_.elevators.size()) return false;
    Puzzle::Elevator& elevator = document_.elevators[index];
    if (const auto error = elevatorRouteError(levels, elevator.cell.z, 0, documentDepth()); !error.empty()) {
        return refuse(error);
    }
    return levels != elevator.levels &&
        edit("Updated elevator stops.", [&] { elevator.levels = std::move(levels); });
}

bool PuzzleEditor::setGateStartOpen(std::size_t index, bool startOpen)
{
    if (index >= document_.gates.size() || document_.gates[index].startOpen == startOpen) return false;
    Puzzle::Gate& gate = document_.gates[index];
    const std::string_view status = gate.enemyGate
        ? (startOpen ? "Enemy gate opens while enemies remain and closes when all are defeated."
                     : "Enemy gate closes while enemies remain and opens when all are defeated.")
        : (startOpen ? "Gate now starts open and closes when its plates are pressed."
                     : "Gate now starts closed and opens when its plates are pressed.");
    return edit(status, [&] { gate.startOpen = startOpen; });
}

bool PuzzleEditor::setGateLifts(std::size_t index, bool lifts)
{
    if (index >= document_.gates.size() || document_.gates[index].lifts == lifts) return false;
    return edit(lifts ? "Gate now lifts what stands in it when it closes."
                      : "Gate now destroys what stands in it when it closes.",
        [&] { document_.gates[index].lifts = lifts; });
}

bool PuzzleEditor::setEnemyGateArea(std::size_t index, std::optional<Puzzle::Gate::Area> area)
{
    if (index >= document_.gates.size() || !document_.gates[index].enemyGate ||
        document_.gates[index].enemyArea == area) return false;
    if (area && (area->from.x > area->to.x || area->from.y > area->to.y)) {
        return refuse("The area must go from its left and top edges to its right and bottom ones.");
    }
    return edit(area ? "Enemy gate now reacts to the enemies and turrets in its area."
                     : "Enemy gate now reacts to every enemy and turret.",
        [&] { document_.gates[index].enemyArea = area; });
}

bool PuzzleEditor::setLockPlateStartEnabled(std::size_t index, bool startEnabled)
{
    if (index >= document_.lockPlates.size() ||
        document_.lockPlates[index].startEnabled == startEnabled) return false;
    return edit(startEnabled ? "Lock Plate starts enabled and releases units when its plates are pressed."
                             : "Lock Plate starts disabled and locks units when its plates are pressed.",
        [&] { document_.lockPlates[index].startEnabled = startEnabled; });
}

bool PuzzleEditor::setMinecartInitialDirection(std::size_t index, uint8_t direction)
{
    if (index >= document_.minecarts.size() || direction > 3) return false;
    Puzzle::Minecart& minecart = document_.minecarts[index];
    const TileType stop = documentPlateAt(minecart.cell).value_or(TileType::Air);
    if (!tileTypeIsRailStop(stop) || railDirection(stop, direction) != direction) {
        return refuse("The minecart direction must follow one of its stop rail's two exits.");
    }
    return minecart.initialDirection != direction &&
        edit("Updated minecart route direction.", [&] { minecart.initialDirection = direction; });
}

Puzzle::Definition PuzzleEditor::linkedDefinition(const Puzzle::Definition& authored) const
{
    Puzzle::Definition definition = authored;
    if (!explicitLinkEditing_) linkColors::listSources(definition);
    return definition;
}

} // namespace sokoban
