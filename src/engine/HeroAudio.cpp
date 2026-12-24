#include "engine/HeroAudio.hpp"

#include "engine/StateUnits.hpp"

#include <algorithm>

namespace sokoban {
namespace {

// The unit that is a crystal in one state and itself in the other.
struct Origin {
    EntityKind kind = EntityKind::Player;
    GridPosition3 cell {};
};

std::optional<Origin> originalUnit(const GameState& state, EntityId id)
{
    if (const auto* hero = rules::findUnit(state.players, id)) return Origin { EntityKind::Player, hero->cell };
    if (const auto* enemy = rules::findUnit(state.enemies, id)) return Origin { EntityKind::Enemy, enemy->cell };
    return std::nullopt;
}

// Calls `visit(target, crystal)` for the crystals of `state` that `other` does
// not have.
template <typename Visitor>
void forEachCrystalMissingFrom(const GameState& other, const GameState& state, Visitor visit)
{
    for (std::size_t index = 0; index < state.movables.size(); ++index) {
        const auto& crystal = state.movables[index];
        if (!crystal.crystalOrigin) continue;
        const EntityTarget target = rules::targetAt(state.movables, index);
        const auto* counterpart = rules::findUnit(other.movables, target.id, index);
        if (!counterpart || !counterpart->crystalOrigin) visit(target, crystal);
    }
}

} // namespace

void appendHeroSoundCues(std::vector<GameplaySoundCue>& cues,
    const Puzzle& puzzle, const ActionPlan& action, std::span<const ActionLeg> legs)
{
    if (action.reversed) return;
    const float seconds = std::max(action.durationSeconds, action.presentation.durationSeconds);
    const auto add = [&](GameplaySound sound, EntityTarget entity, GridPosition3 cell,
                         SoundMaterial material, float intensity = 1.0f) {
        cues.push_back({
            .sound = sound,
            .triggerSeconds = seconds,
            .source = { .position = toVec3(cell), .entity = entity,
                .material = material, .intensity = intensity },
        });
    };
    for (const ActionLeg& leg : legs) {
        forEachCrystalMissingFrom(leg.before, leg.after, [&](EntityTarget target, const auto& crystal) {
            const auto origin = originalUnit(leg.before, target.id);
            add(GameplaySound::CrystalForm, target, origin ? origin->cell : crystal.cell, SoundMaterial::Crystal);
        });
        forEachCrystalMissingFrom(leg.after, leg.before, [&](EntityTarget target, const auto& crystal) {
            if (const auto released = originalUnit(leg.after, target.id)) {
                add(GameplaySound::CrystalRelease, { released->kind, target.id }, crystal.cell,
                    SoundMaterial::Crystal);
            }
        });
    }

    // One sound for all the heroes a Cleric's protection comes to cover, and
    // one for all that lose it. A protected hero can also leave the list
    // through crystallization.
    const auto& before = action.before.players;
    const auto& after = action.after.players;
    const auto wasProtected = rules::clericGravityProtection(puzzle, action.before);
    const auto isProtected = rules::clericGravityProtection(puzzle, action.after);
    bool activated = false;
    bool released = false;
    const auto addProtection = [&](bool on, EntityTarget hero, GridPosition3 cell) {
        if (std::exchange(on ? activated : released, true)) return;
        add(on ? GameplaySound::ProtectionOn : GameplaySound::ProtectionOff, hero, cell,
            SoundMaterial::Unknown, 0.8f);
    };
    for (std::size_t index = 0; index < after.size(); ++index) {
        const auto& player = after[index];
        const EntityTarget target = rules::targetAt(after, index);
        const auto previous = rules::indexOfUnit(before, target.id, index);
        if (previous && before[*previous].character != player.character &&
            !before[*previous].dead && !player.dead) {
            add(GameplaySound::WardrobeChange, target, player.cell, SoundMaterial::Wood);
        }
        const bool was = previous && wasProtected[*previous];
        const bool is = isProtected[index] != 0;
        if (was != is) addProtection(is, target, player.cell);
    }
    for (std::size_t index = 0; index < before.size(); ++index) {
        const EntityTarget target = rules::targetAt(before, index);
        if (wasProtected[index] && !rules::findUnit(after, target.id, index)) {
            addProtection(false, target, before[index].cell);
        }
    }
}

} // namespace sokoban
