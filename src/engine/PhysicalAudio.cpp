#include "engine/PhysicalAudio.hpp"

#include "engine/Lookup.hpp"
#include "engine/MotionTracks.hpp"
#include "engine/SoundCues.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {
namespace {

GameplaySound impactSound(SoundMaterial material)
{
    switch (material) {
    case SoundMaterial::Metal: return GameplaySound::MetalImpact;
    case SoundMaterial::Wood: return GameplaySound::WoodImpact;
    case SoundMaterial::Ice: return GameplaySound::IceImpact;
    default: return GameplaySound::StoneImpact;
    }
}

bool overWater(const Puzzle& puzzle, const GameState& state, GridPosition3 cell)
{
    return tileTypeIsWater(rules::supportingTileAt(puzzle, state, cell).value_or(TileType::Air));
}

bool onGround(const Puzzle& puzzle, Vec3 position)
{
    const auto support = puzzle.supportingTileAt(nearestCell(position));
    return std::abs(position.z - std::round(position.z)) < trackEpsilon &&
        support && tileTypeIsGround(*support);
}

float horizontalDistance(Vec3 travel) { return std::abs(travel.x) + std::abs(travel.y); }

template <rules::Unit T>
bool isSunk(const T& unit)
{
    if constexpr (requires { unit.drowned; }) return unit.drowned;
    else return unit.fallen;
}

// When, during `leg`, a unit that ends up under the water of `cell` reaches
// its surface, and how far above that cell it came from.
struct Plunge {
    float seconds = 0.0f;
    float drop = 0.0f;
};

Plunge plungeInto(GridPosition3 cell, float surface, EntityTarget target,
    const ActionLeg& leg, std::span<const ActionMotionTrack> motions)
{
    const auto feet = toVec3(cell);
    Plunge plunge { .seconds = leg.endSeconds };
    for (const ActionMotionTrack& track : motions) {
        if (track.teleport || track.target != target ||
            track.startSeconds + trackEpsilon < leg.startSeconds ||
            endOf(track) > leg.endSeconds + trackEpsilon ||
            horizontalDistance(track.to - feet) > trackEpsilon ||
            track.to.z > surface + trackEpsilon) {
            continue;
        }
        // Grid motion crosses the horizontal distance before descending. A
        // block disturbs water as its leading half enters the cell; a drop
        // waits until it reaches the surface's actual height.
        const float across = horizontalDistance(track.to - track.from);
        const bool slidesIn = target.kind == EntityKind::Movable &&
            across > trackEpsilon && track.from.z <= feet.z + trackEpsilon;
        const float reached = slidesIn
            ? std::max(across - 0.5f, 0.0f)
            : across + std::max(track.from.z - surface, 0.0f);
        const float distance = gridDistance(track.from, track.to);
        plunge.seconds = track.startSeconds + track.durationSeconds *
            (distance > trackEpsilon ? std::clamp(reached / distance, 0.0f, 1.0f) : 0.0f);
        plunge.drop = std::max(track.from.z - feet.z, 0.0f);
    }
    return plunge;
}

} // namespace

std::vector<WaterContact> waterEntryContacts(
    const Puzzle& puzzle, const ActionPlan& action, std::span<const ActionLeg> legs)
{
    std::vector<WaterContact> contacts;
    if (action.reversed) return contacts;
    for (const ActionLeg& leg : legs) {
        const auto addEntries = [&](const auto& before, const auto& after) {
            for (std::size_t index = 0; index < after.size(); ++index) {
                const auto& unit = after[index];
                if (!isSunk(unit) || !overWater(puzzle, leg.after, unit.cell)) continue;
                const EntityTarget target = rules::targetAt(after, index);
                const auto* previous = rules::findUnit(before, target.id, index);
                if (previous && isSunk(*previous)) continue;
                const float surface = static_cast<float>(unit.cell.z) - config::waterDepthBelowGround;
                const Plunge plunge =
                    plungeInto(unit.cell, surface, target, leg, action.presentation.motions);
                float weight = 0.75f;
                bool heavy = false;
                if constexpr (requires { unit.type; }) {
                    heavy = unit.type != TileType::LilyPad;
                    weight = heavy ? 1.0f : 0.5f;
                }
                contacts.push_back({
                    .position = { static_cast<float>(unit.cell.x) + 0.5f,
                        static_cast<float>(unit.cell.y) + 0.5f, surface },
                    .target = target,
                    .triggerSeconds = plunge.seconds,
                    .heavy = heavy,
                    .intensity = weight * std::clamp(0.8f + 0.1f * plunge.drop, 0.0f, 1.0f),
                });
            }
        };
        addEntries(leg.before.players, leg.after.players);
        addEntries(leg.before.movables, leg.after.movables);
        addEntries(leg.before.enemies, leg.after.enemies);
    }
    return contacts;
}

std::vector<WaterContact> waterSkipContacts(const Puzzle& puzzle, const ActionPlan& action)
{
    std::vector<WaterContact> contacts;
    if (action.reversed) return contacts;
    for (const auto& track : action.presentation.motions) {
        // A stone skips in an arc, or in a jump where light takes it further.
        const bool leaps = track.teleport && (track.teleportBeam == BeamColor::Orange ||
            track.teleportBeam == BeamColor::Pink);
        if ((!leaps && (track.teleport || track.arcHeight <= 0.0f)) || track.durationSeconds <= 0.0f ||
            track.target.kind != EntityKind::Movable) {
            continue;
        }
        const auto* rock = rules::findUnit(action.before.movables, track.target.id);
        if (!rock || !tileTypeIsSkippingStone(rock->type)) continue;
        const GridPosition3 cell = nearestCell(track.to);
        // Portal mouths and mounted landings do not strike exposed water.
        if (std::abs(track.to.x - static_cast<float>(cell.x)) > 0.001f ||
            std::abs(track.to.y - static_cast<float>(cell.y)) > 0.001f ||
            !overWater(puzzle, action.before, cell) || rules::lilyPadAt(action.before, cell)) {
            continue;
        }
        contacts.push_back({
            .position = { track.to.x + 0.5f, track.to.y + 0.5f,
                static_cast<float>(cell.z) - config::waterDepthBelowGround },
            .target = track.target,
            .triggerSeconds = leaps
                ? track.startSeconds + track.durationSeconds * 0.5f : endOf(track),
            .skip = true,
            .intensity = 0.75f,
        });
    }
    return contacts;
}

std::vector<GameplayFeedbackCue> physicalFeedbackCues(const Puzzle& puzzle, const ActionPlan& action)
{
    std::vector<GameplayFeedbackCue> cues;
    if (action.reversed) return cues;
    const std::span<const ActionMotionTrack> motions = action.presentation.motions;
    for (std::size_t index = 0; index < motions.size(); ++index) {
        const ActionMotionTrack& track = motions[index];
        const EntityKind kind = track.target.kind;
        if (track.teleport || track.durationSeconds <= trackEpsilon ||
            (kind != EntityKind::Player && kind != EntityKind::Movable && kind != EntityKind::Enemy)) {
            continue;
        }
        const auto* movable = kind == EntityKind::Movable
            ? rules::findUnit(action.before.movables, track.target.id) : nullptr;
        if (kind == EntityKind::Movable && (!movable || movable->dead)) continue;
        const bool stone = movable && tileTypeIsStone(movable->type);
        const Vec3 travel = track.to - track.from;
        const float along = horizontalDistance(travel);
        const Vec2 heading = along > trackEpsilon
            ? Vec2 { travel.x / along, travel.y / along } : Vec2 {};

        // A stone a hero shoves or drags grinds the ground it leaves. Only
        // where it sets off: the scratches follow it the rest of the way.
        const bool alongOneAxis =
            (std::abs(travel.x) > trackEpsilon) != (std::abs(travel.y) > trackEpsilon);
        if ((action.playerPushing || action.playerPulling) && stone && !movable->fallen &&
            alongOneAxis && travel.z <= trackEpsilon && onGround(puzzle, track.from) &&
            !contains(motions.first(index), track.target, &ActionMotionTrack::target)) {
            cues.push_back({
                .kind = GameplayFeedback::PushOff,
                .position = track.from + tileCentre,
                .direction = heading,
                .triggerSeconds = track.startSeconds,
                .entity = track.target,
            });
        }

        // Motion runs along the ground and then down, so a track that ends
        // lower than it began ends with the unit coming down. One that ends
        // sunk in water or below the board came down on no ground, and a
        // hero who ends on a ladder climbed down it.
        const float drop = -travel.z;
        if (drop > 0.5f && track.to.z > -trackEpsilon && onGround(puzzle, track.to) &&
            puzzle.tileAt(nearestCell(track.to)) != TileType::Ladder && !carried(track, motions)) {
            const float weight = !movable ? 0.55f : stone ? 1.0f : 0.8f;
            cues.push_back({
                .kind = GameplayFeedback::Landing,
                .position = track.to + tileCentre,
                .direction = heading,
                .strength = weight * std::clamp(0.55f + 0.225f * drop, 0.0f, 1.0f),
                .triggerSeconds = endOf(track),
                .entity = track.target,
            });
        }
    }
    return cues;
}

void appendPhysicalSoundCues(std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle, const ActionPlan& action, std::span<const ActionLeg> legs)
{
    if (action.reversed) return;
    const auto appendWater = [&](const WaterContact& contact) {
        cues.push_back({
            .sound = contact.skip ? GameplaySound::WaterSkip
                : contact.heavy ? GameplaySound::WaterSplashHeavy : GameplaySound::WaterSplashLight,
            .triggerSeconds = contact.triggerSeconds,
            .source = {
                .position = contact.position - tileCentre,
                .entity = contact.target,
                .material = SoundMaterial::Water,
                .intensity = contact.intensity,
            },
        });
    };
    std::ranges::for_each(waterEntryContacts(puzzle, action, legs), appendWater);
    std::ranges::for_each(waterSkipContacts(puzzle, action), appendWater);
    for (const auto& contact : physicalFeedbackCues(puzzle, action)) {
        if (contact.kind != GameplayFeedback::Landing) continue;
        const auto* movable = contact.entity->kind == EntityKind::Movable
            ? rules::findUnit(action.before.movables, contact.entity->id) : nullptr;
        const SoundMaterial material = movable ? soundMaterialOf(movable->type) : SoundMaterial::Stone;
        cues.push_back({
            .sound = movable ? impactSound(material) : GameplaySound::HeroLanding,
            .triggerSeconds = contact.triggerSeconds,
            .source = {
                .position = contact.position - tileCentre,
                .entity = contact.entity,
                .material = material,
                .intensity = contact.strength,
            },
        });
    }
}

} // namespace sokoban
