#include "engine/MakerSession.hpp"

#include "engine/EditorParts.hpp"
#include "engine/LinkColors.hpp"
#include "engine/TileTypes.hpp"
#include "engine/text/MakerText.hpp"

#include <algorithm>
#include <array>
#include <utility>

// Links by color: between signal sources and devices, movable objects, and
// portals. An overworld's portals can be linked across its screens.
namespace sokoban {
namespace {

using LinkEndpoint = PuzzleEditor::LinkEndpoint;
using Kind = PuzzleEditor::LinkEndpointKind;

// What an endpoint of that kind is linked to.
Kind counterpart(Kind kind)
{
    switch (kind) {
    case Kind::Source: return Kind::Device;
    case Kind::Device: return Kind::Source;
    case Kind::GateColor: return Kind::Device;
    case Kind::Portal:
    case Kind::Object: break;
    }
    return kind;
}

bool canConnect(Kind first, Kind second)
{
    return second == counterpart(first) || (first == Kind::Device && second == Kind::GateColor);
}

} // namespace

bool MakerSession::isOverworldPortal(LinkEndpoint endpoint) const
{
    return overworld() && endpoint.kind == Kind::Portal;
}

bool MakerSession::hasLinkEndpoint(LinkEndpoint endpoint) const
{
    return isOverworldPortal(endpoint) ? hasOverworldPortal(endpoint.cell)
                                       : editor_.hasLinkEndpoint(endpoint);
}

std::optional<LinkEndpoint> MakerSession::selectedLinkEndpoint() const
{
    return selectedLinkEndpoint_ && hasLinkEndpoint(*selectedLinkEndpoint_)
        ? selectedLinkEndpoint_ : std::nullopt;
}

bool MakerSession::selectLinkEndpoint(LinkEndpoint endpoint)
{
    if (!hasLinkEndpoint(endpoint)) return false;
    endStroke();
    status_.clear();
    selectedLinkEndpoint_ = endpoint;
    return true;
}

void MakerSession::clearLinkSelection()
{
    selectedLinkEndpoint_.reset();
}

void MakerSession::toggleLinkLayer()
{
    linkLayerIsolated_ = !linkLayerIsolated_;
}

std::optional<LinkEndpoint> MakerSession::linkTargetAt(GridPosition3 cell) const
{
    const auto selected = selectedLinkEndpoint();
    if (overworld()) {
        const auto address = screenCell(cell);
        if (!address) return std::nullopt;
        // Of the screens around the current one, only the portals can be linked.
        const bool onNeighbor = address->screen != currentScreen_;
        if ((onNeighbor || (selected && selected->kind == Kind::Portal)) && hasOverworldPortal(cell))
            return LinkEndpoint { cell, Kind::Portal };
        if (onNeighbor) return std::nullopt;
    }
    if (selected) {
        const LinkEndpoint gateColor { cell, Kind::GateColor };
        if (selected->kind == Kind::Device && editor_.hasLinkEndpoint(gateColor)) return gateColor;
        const LinkEndpoint target { cell, counterpart(selected->kind) };
        if (editor_.hasLinkEndpoint(target)) return target;
    }
    return editor_.linkEndpointAt(cell);
}

bool MakerSession::alreadyWired(LinkEndpoint first, LinkEndpoint second) const
{
    if (first.kind == Kind::Device) std::swap(first, second);
    return first.kind == Kind::Source && second.kind == Kind::Device &&
        contains(editor_.linkSourcesForDevice(second.cell), first.cell);
}

bool MakerSession::connectCell(GridPosition3 cell)
{
    if (tool_ != Tool::Connect) return false;
    const auto clicked = linkTargetAt(cell);
    if (!clicked) {
        clearLinkSelection();
        return refuse(MakerText::SelectASourceDevicePortalMovable);
    }
    const auto selected = selectedLinkEndpoint();
    if (clicked == selected) return true;
    // An existing wire is a way to inspect its other endpoint. Otherwise
    // clicking a connected button can leave a different device selected
    // when the user chooses Disconnect.
    if (!selected || !canConnect(selected->kind, clicked->kind) || alreadyWired(*selected, *clicked))
        return selectLinkEndpoint(*clicked);
    if (isOverworldPortal(*clicked)) {
        connectOverworldPortals(selected->cell, clicked->cell);
    } else {
        // Keep the starting endpoint selected: a source can drive several
        // devices, and a device can receive several sources.
        editBoard([&] { return editor_.connectLinkEndpoints(*selected, *clicked); });
    }
    return true;
}

bool MakerSession::assignSelectedLinkGroup(Vec3 color)
{
    const auto endpoint = selectedLinkEndpoint();
    return endpoint && editBoard([&] { return editor_.assignLinkEndpoint(*endpoint, color); });
}

bool MakerSession::disconnectSelectedLink()
{
    const auto endpoint = selectedLinkEndpoint();
    if (!endpoint) return false;
    if (isOverworldPortal(*endpoint)) return disconnectOverworldPortal(endpoint->cell);
    return editBoard([&] { return editor_.disconnectLinkEndpoint(*endpoint); });
}

bool MakerSession::createSelectedLinkGroup(std::string name)
{
    const auto endpoint = selectedLinkEndpoint();
    return endpoint && editBoard([&] { return editor_.createLinkGroup(*endpoint, std::move(name)); });
}

bool MakerSession::renameLinkGroup(Puzzle::LinkGroupKind kind, Vec3 color, std::string name)
{
    return editBoard([&] { return editor_.setLinkGroupName(kind, color, std::move(name)); });
}

bool MakerSession::recolorSelectedLinkGroup(Vec3 color)
{
    const auto endpoint = selectedLinkEndpoint();
    if (!endpoint) return false;
    if (isOverworldPortal(*endpoint)) return recolorOverworldPortals(endpoint->cell, color);
    return editBoard([&] { return editor_.recolorLinkGroup(*endpoint, color); });
}

// The portals of an overworld.

const Puzzle::Portal* MakerSession::overworldPortalAt(GridPosition3 cell) const
{
    return overworldRecordAt(&Puzzle::Definition::portals, cell, false);
}

// Whether there is a portal, linked or not, uncovered or beneath something.
bool MakerSession::hasOverworldPortal(GridPosition3 cell) const
{
    const auto address = screenCell(cell, false);
    if (!address) return false;
    const auto& definition = *overworldDefinition(address->screen);
    if (tileTypeIsPortal(Puzzle::authoredTile(definition.layers, address->local))) return true;
    const auto* plate = editorParts::recordAt(definition.plates, address->local);
    return plate && tileTypeIsPortal(plate->tile);
}

std::vector<GridPosition3> MakerSession::overworldPortalPeers(GridPosition3 cell) const
{
    std::vector<GridPosition3> peers;
    collectOverworldPortalPeers(cell, peers);
    return peers;
}

void MakerSession::appendOverworldPortalPeers(GridPosition3 cell, ArenaVector<GridPosition3>& peers) const
{
    collectOverworldPortalPeers(cell, peers);
}

void MakerSession::collectOverworldPortalPeers(GridPosition3 cell, auto& peers) const
{
    const auto* portal = overworldPortalAt(cell);
    if (!portal) return;
    // Without a number for its pair, a portal's color links it on its screen.
    const bool byColor = portal->overworldPair == 0;
    const auto isPeer = [&](const Puzzle::Portal& other) {
        return &other != portal && other.overworldPair == portal->overworldPair &&
            (!byColor || (other.scope == portal->scope && linkColors::same(other.color, portal->color)));
    };
    const OverworldScreenId own = screenCell(cell, false)->screen;
    const OverworldSlot current = currentScreenSlot();
    for (const auto& screen : overworld_->layout.screens) {
        if (byColor && screen.id != own) continue;
        const GridPosition origin = overworld_->layout.screenOrigin(screen.slot, current);
        for (const auto& other : overworldDefinition(screen.id)->portals) {
            if (isPeer(other)) peers.push_back(other.cell + origin);
        }
    }
}

linkColors::PortalColors MakerSession::overworldPortalColors() const
{
    linkColors::PortalColors colors;
    for (const auto& component : overworld_->components) colors.avoid(*component.definition);
    return colors;
}

// The lowest number that no pair across screens has, the archived ones included.
uint32_t MakerSession::unusedPortalPair() const
{
    std::set<uint32_t> used;
    const auto use = [&](const std::vector<OverworldComponent>& components) {
        for (const auto& component : components) {
            for (const auto& portal : component.definition->portals) used.insert(portal.overworldPair);
        }
    };
    use(overworld_->components);
    use(*overworld_->archivedScreens);
    uint32_t pair = 1;
    while (used.contains(pair)) ++pair;
    return pair;
}

bool MakerSession::connectOverworldPortals(GridPosition3 first, GridPosition3 second)
{
    if (!overworldPortalPeers(first).empty() || !overworldPortalPeers(second).empty())
        return refuse(MakerText::DisconnectAnAssignedPortalBeforeMaking);
    const auto firstAddress = screenCell(first, false);
    const auto secondAddress = screenCell(second, false);
    if (!firstAddress || !secondAddress) return false;
    const uint32_t pair = firstAddress->screen == secondAddress->screen ? 0 : unusedPortalPair();
    const Vec3 color = overworldPortalColors().take();
    return updateOverworldPortals(
        std::array {
            Puzzle::Portal { .cell = first, .color = color, .overworldPair = pair },
            Puzzle::Portal { .cell = second, .color = color, .overworldPair = pair },
        },
        MakerText::PairedPortals);
}

bool MakerSession::disconnectOverworldPortal(GridPosition3 cell)
{
    const auto peers = overworldPortalPeers(cell);
    if (peers.empty()) return false;
    auto colors = overworldPortalColors();
    std::vector<Puzzle::Portal> updates { { .cell = cell, .color = colors.take() } };
    // The other of a pair across screens would keep the number of the pair.
    if (overworldPortalAt(cell)->overworldPair != 0 && peers.size() == 1)
        updates.push_back({ .cell = peers.front(), .color = colors.take() });
    return updateOverworldPortals(updates, MakerText::UnpairedPortal);
}

bool MakerSession::recolorOverworldPortals(GridPosition3 cell, Vec3 color)
{
    endStroke();
    const auto* portal = overworldPortalAt(cell);
    if (!portal || !linkColors::valid(color) || linkColors::same(portal->color, color)) return false;
    auto members = overworldPortalPeers(cell);
    members.push_back(cell);
    std::vector<Puzzle::Portal> updates;
    for (const auto member : members) {
        const auto address = *screenCell(member, false);
        for (const auto& other : overworldDefinition(address.screen)->portals) {
            if (other.scope == portal->scope && linkColors::same(other.color, color) &&
                !contains(members, other.cell + (member - address.local)))
                return refuse(MakerText::ThatColorIsAlreadyUsedBy);
        }
        updates.push_back(*overworldPortalAt(member));
        updates.back().cell = member;
        updates.back().color = color;
    }
    return updateOverworldPortals(updates, MakerText::UpdatedPortalColor);
}

bool MakerSession::updateOverworldPortals(std::span<const Puzzle::Portal> updates, const Text& done)
{
    endStroke();
    auto edited = *overworld_;
    bool refreshCurrent = false;
    for (Puzzle::Portal portal : updates) {
        const auto address = screenCell(portal.cell, false);
        if (!address) return false;
        portal.cell = address->local;
        auto& component = *findIn(edited.components, address->screen, &OverworldComponent::screen);
        auto definition = *component.definition;
        if (auto* existing = editorParts::recordAt(definition.portals, portal.cell)) *existing = portal;
        else editorParts::insertByCell(definition.portals, portal);
        component.replace(std::move(definition));
        refreshCurrent |= address->screen == currentScreen_;
    }
    auto before = std::exchange(*overworld_, std::move(edited));
    if (refreshCurrent) {
        const auto selection = selectedLinkEndpoint_;
        restoreCurrentOverworldScreen();
        selectedLinkEndpoint_ = selection;
    }
    recordOverworldChange(std::move(before));
    status_ = done;
    return true;
}

} // namespace sokoban
