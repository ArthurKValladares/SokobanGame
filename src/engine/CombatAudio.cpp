#include "engine/CombatAudio.hpp"

#include "engine/AnimationCatalog.hpp"
#include "engine/Lookup.hpp"
#include "engine/MotionTracks.hpp"
#include "engine/SoundCues.hpp"
#include "engine/StateUnits.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace sokoban {
namespace {

// How far into an attack the blow lands.
float attackContactOffset(const ActionAnimationSegment& segment, const AnimationCatalog* catalog)
{
    return catalog ? std::clamp(catalog->attackContactSeconds() - segment.clipStartSeconds,
                         0.0f, segment.durationSeconds)
                   : 0.0f;
}

class CombatCues {
public:
    CombatCues(std::vector<GameplaySoundCue>& cues, const Puzzle& puzzle, const ActionPlan& action,
        std::span<const ActionLeg> legs, std::span<const plans::TurretShotCue> shots)
        : cues_(cues)
        , puzzle_(puzzle)
        , action_(action)
        , motions_(action.presentation.motions)
        , legs_(legs)
        , shots_(shots)
    {
    }

    // A failed push broken by Yellow has no movable travel track. Match the
    // direct walking target so turret kills and rocks lost to the void cannot
    // masquerade as this contact.
    void addBrokenStones()
    {
        for (std::size_t index = 0; index < action_.before.players.size(); ++index) {
            if (const auto broken = plans::stoneBrokenByPlayer(puzzle_, action_, index)) {
                const auto& stone = action_.before.movables[*broken];
                add(GameplaySound::UnitDestroyed, rules::targetAt(action_.before.movables, *broken),
                    toVec3(stone.cell), plans::stoneBreakContactSeconds(action_, index, stone.cell),
                    soundMaterialOf(stone.type));
            }
        }
    }

    void addAttacks(const AnimationCatalog* catalog)
    {
        for (const auto& track : action_.presentation.animations) {
            if (track.target.kind != EntityKind::Enemy) continue;
            for (const auto& segment : track.segments) {
                if (segment.use == AnimationUse::EnemyAttack) {
                    addAttack(track.target, segment.startSeconds,
                        segment.startSeconds + attackContactOffset(segment, catalog));
                }
            }
        }
    }

    // Shots that a protected hero stands up to.
    void addStoppedShots()
    {
        for (const auto& shot : shots_) {
            if (shot.shot.target.kind != EntityKind::Player || shot.legIndex >= legs_.size()) continue;
            const ActionLeg& leg = legs_[shot.legIndex];
            const auto hero = rules::indexOfUnit(leg.after.players, shot.shot.target.id);
            if (hero && isProtected(leg.after, *hero, rules::clericAttackProtection(puzzle_, leg.after))) {
                add(GameplaySound::ProtectionHit, shot.shot.target,
                    toVec3(shot.shot.targetCell), leg.endSeconds);
            }
        }
    }

    // Everything the action destroys, except what sinks, what turns into a
    // crystal, which carries on under the same id, and a gem somebody picks up.
    void addDeaths()
    {
        const auto addDeathsOf = [&]<typename T>(const std::vector<T>& before, const std::vector<T>& after) {
            rules::forEachPair(before, after, [&](std::size_t index, const T& unit, const T& remains) {
                bool present = rules::isLive(unit);
                bool elsewhere = false;
                if constexpr (std::same_as<T, GameState::Movable>) {
                    // A gate also closes on what had sunk into its water.
                    present = !unit.dead;
                    elsewhere = remains.fallen != unit.fallen ||
                        std::ranges::any_of(action_.after.players, [&](const auto& hero) {
                            return contains(hero.carriedGems, unit.id);
                        });
                } else {
                    if constexpr (requires { remains.drowned; }) elsewhere = remains.drowned;
                    else elsewhere = remains.fallen;
                    const auto* crystal = rules::findUnit(action_.after.movables, unit.id);
                    elsewhere = elsewhere || (crystal && crystal->crystalOrigin);
                }
                if (present && remains.dead && !elsewhere) {
                    addDeath(rules::targetAt(before, index), unit, remains.cell);
                }
            });
        };
        addDeathsOf(action_.before.players, action_.after.players);
        addDeathsOf(action_.before.enemies, action_.after.enemies);
        addDeathsOf(action_.before.movables, action_.after.movables);
    }

private:
    void add(GameplaySound sound, EntityTarget target, Vec3 position, float time,
        SoundMaterial material = SoundMaterial::Unknown)
    {
        appendUnique(cues_, {
            .sound = sound,
            .triggerSeconds = time,
            .source = { .position = position, .entity = target, .material = material },
        });
    }

    [[nodiscard]] Vec3 positionAt(EntityTarget target, float time, GridPosition3 fallback) const
    {
        const auto* track = trackAt(motions_, time,
            [&](const auto& candidate) { return candidate.target == target; });
        return track ? positionOnTrack(*track, time) : toVec3(fallback);
    }

    [[nodiscard]] bool isProtected(const GameState& state, std::size_t hero,
        const std::vector<char>& clericProtection) const
    {
        const auto& player = state.players[hero];
        return !player.dead && (clericProtection[hero] ||
            player.abilities(puzzle_.character()).has(CharacterAbility::AttackImmunity));
    }

    // The board as an attack that starts at `time` finds it.
    [[nodiscard]] const GameState& stateAt(float time) const
    {
        const auto leg = std::ranges::find_if(legs_,
            [&](const ActionLeg& candidate) { return time < candidate.endSeconds - trackEpsilon; });
        return leg == legs_.end() ? action_.after : leg->after;
    }

    void addAttack(EntityTarget attacker, float startSeconds, float contactSeconds)
    {
        const GameState& state = stateAt(startSeconds);
        blows_.push_back({ attacker, startSeconds, contactSeconds });
        const auto* enemy = rules::findUnit(state.enemies, attacker.id);
        if (!enemy) enemy = rules::findUnit(action_.before.enemies, attacker.id);
        if (!enemy) return;
        add(GameplaySound::EnemyAttack, attacker,
            positionAt(attacker, contactSeconds, enemy->cell), contactSeconds);
        const auto clericProtection = rules::clericAttackProtection(puzzle_, state);
        for (std::size_t index = 0; index < state.players.size(); ++index) {
            const GridPosition3 cell = state.players[index].cell;
            if (cell.z == enemy->cell.z && gridDistance(cell, enemy->cell) == 1 &&
                isProtected(state, index, clericProtection)) {
                const EntityTarget hero = rules::targetAt(state.players, index);
                add(GameplaySound::ProtectionHit, hero, positionAt(hero, contactSeconds, cell), contactSeconds);
            }
        }
    }

    template <rules::Unit T>
    void addDeath(EntityTarget target, const T& unit, GridPosition3 cell)
    {
        constexpr bool hero = std::same_as<T, GameState::Player>;
        const GameplaySound sound = hero ? GameplaySound::HeroDeath : GameplaySound::UnitDestroyed;
        SoundMaterial material = SoundMaterial::Unknown;
        if constexpr (std::same_as<T, GameState::Movable>) {
            material = soundMaterialOf(unit.type);
            // A stone that yellow light broke has been heard already.
            if (std::ranges::any_of(cues_, [&](const GameplaySoundCue& cue) {
                    return cue.sound == sound && cue.source.entity == target;
                })) {
                return;
            }
        }
        if constexpr (!hero) {
            // Both sides of a fight go at once, also those that were shot.
            if (const auto contact = fatalBlow(target)) {
                add(sound, target, toVec3(cell), *contact, material);
                return;
            }
        }
        if (const auto hit = fatalShot(target)) {
            add(sound, target, toVec3(hit->cell), hit->seconds, material);
            return;
        }
        if (addVoidFall(target, material)) return;
        const float time = (hero ? deathAnimationStart(target) : std::nullopt)
            .value_or(destructionSeconds(target, cell));
        add(sound, target, positionAt(target, time, cell), time, material);
    }

    // When an enemy's blow lands in the fight that kills this enemy or turret.
    [[nodiscard]] std::optional<float> fatalBlow(EntityTarget target) const
    {
        for (const ActionLeg& leg : legs_) {
            for (const Blow& blow : blows_) {
                if (blow.startSeconds < leg.startSeconds - trackEpsilon ||
                    blow.startSeconds >= leg.endSeconds - trackEpsilon) {
                    continue;
                }
                const auto foe = rules::foeKilledBeside(leg.before, leg.after, blow.attacker.id);
                const auto* attacker = rules::findUnit(leg.after.enemies, blow.attacker.id);
                if (foe == target || (foe && blow.attacker == target && attacker && attacker->dead)) {
                    return blow.contactSeconds;
                }
            }
        }
        return std::nullopt;
    }

    struct ShotImpact {
        float seconds = 0.0f;
        GridPosition3 cell {};
    };

    // The shot that kills the target. One it survived in an earlier leg, being
    // protected then, must not be mistaken for it.
    [[nodiscard]] std::optional<ShotImpact> fatalShot(EntityTarget target) const
    {
        const auto deadIn = [&](const GameState& state) -> std::optional<bool> {
            const auto look = [&](const auto& units) -> std::optional<bool> {
                const auto* unit = rules::findUnit(units, target.id);
                return unit ? std::optional(unit->dead) : std::nullopt;
            };
            switch (target.kind) {
            case EntityKind::Player: return look(state.players);
            case EntityKind::Enemy: return look(state.enemies);
            default: return look(state.movables);
            }
        };
        std::optional<ShotImpact> impact;
        for (const auto& shot : shots_) {
            if (shot.shot.target != target || shot.legIndex >= legs_.size()) continue;
            const ActionLeg& leg = legs_[shot.legIndex];
            if (deadIn(leg.before) == false && deadIn(leg.after) == true &&
                (!impact || leg.endSeconds < impact->seconds)) {
                impact = ShotImpact { leg.endSeconds, shot.shot.targetCell };
            }
        }
        return impact;
    }

    // A unit that falls off the board is heard as it leaves the edge.
    bool addVoidFall(EntityTarget target, SoundMaterial material)
    {
        const ActionMotionTrack* fall = nullptr;
        for (const auto& track : motions_) {
            if (track.target == target && track.to.z < -trackEpsilon && track.to.z < track.from.z &&
                (!fall || track.startSeconds > fall->startSeconds)) {
                fall = &track;
            }
        }
        if (!fall) return false;
        const float across = std::abs(fall->to.x - fall->from.x) + std::abs(fall->to.y - fall->from.y);
        const float time = fall->startSeconds + fall->durationSeconds *
            across / std::max(gridDistance(fall->from, fall->to), trackEpsilon);
        add(GameplaySound::VoidFall, target, { fall->to.x, fall->to.y, fall->from.z }, time, material);
        return true;
    }

    [[nodiscard]] std::optional<float> deathAnimationStart(EntityTarget target) const
    {
        const auto* track = findIn(action_.presentation.animations, target, &ActionAnimationTrack::target);
        const auto* death = track
            ? findIn(track->segments, AnimationUse::PlayerDeath, &ActionAnimationSegment::use) : nullptr;
        return death ? std::optional(death->startSeconds) : std::nullopt;
    }

    // A moving victim can only be destroyed after it reaches its last pose. An
    // incoming block supplies a more precise crush contact for one that stayed
    // still. No shot metadata lives in ActionPlan, so a stationary ranged kill
    // falls back to the mechanical action boundary.
    [[nodiscard]] float destructionSeconds(EntityTarget target, GridPosition3 cell) const
    {
        std::optional<float> arrival;
        for (const auto& track : motions_) {
            if (track.target == target) arrival = std::max(arrival.value_or(0.0f), endOf(track));
        }
        std::optional<float> impact;
        for (const auto& track : motions_) {
            if (track.target == target || length(track.to - toVec3(cell)) > trackEpsilon ||
                length(track.to - track.from) <= trackEpsilon ||
                endOf(track) + trackEpsilon < arrival.value_or(0.0f)) {
                continue;
            }
            impact = std::min(impact.value_or(endOf(track)), endOf(track));
        }
        return impact ? *impact : arrival.value_or(std::max(action_.durationSeconds, 0.0f));
    }

    std::vector<GameplaySoundCue>& cues_;
    const Puzzle& puzzle_;
    const ActionPlan& action_;
    const std::vector<ActionMotionTrack>& motions_;
    std::span<const ActionLeg> legs_;
    std::span<const plans::TurretShotCue> shots_;
    struct Blow {
        EntityTarget attacker;
        float startSeconds = 0.0f;
        float contactSeconds = 0.0f;
    };
    std::vector<Blow> blows_;
};

} // namespace

void appendCombatSoundCues(std::vector<GameplaySoundCue>& into,
    const Puzzle& puzzle, const ActionPlan& action, std::span<const ActionLeg> legs,
    const AnimationCatalog* catalog, std::span<const plans::TurretShotCue> shots)
{
    if (action.reversed) return;
    CombatCues combat(into, puzzle, action, legs, shots);
    combat.addBrokenStones();
    combat.addAttacks(catalog);
    combat.addStoppedShots();
    combat.addDeaths();
}

} // namespace sokoban
