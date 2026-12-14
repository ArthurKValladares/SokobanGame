#pragma once

#include "engine/EditorTilePalette.hpp"
#include "engine/ui/UiTextEdit.hpp"

#include <array>
#include <string_view>

namespace sokoban::makerTileGuide {

struct Entry {
    std::string_view description;
    std::string_view placementHint;
    std::string_view aliases;
};

inline constexpr std::string_view puzzleSelectorName = "Puzzle Selector";
inline constexpr Entry puzzleSelector {
    "A flag that opens a saved Maker puzzle.",
    "Place on a supported path. Click the flag to attach a puzzle.",
    "overworld flag puzzle destination link entrance unlock"
};

[[nodiscard]] inline std::string_view name(
    TileType tile,
    bool overworld = false)
{
    if (overworld && tile == TileType::Player) return characterDefinition(CharacterType::Lorekeeper).displayName;
    if (tile == TileType::PressurePlate) return "Pressure Plate";
    if (const auto* group = editorTilePalette::groupFor(tile);
        group && group->rotationOnly) {
        return group->name;
    }
    return tileTypeDisplayName(tile);
}

[[nodiscard]] inline Entry forTile(TileType tile, bool overworld = false)
{
    if (overworld && tile == TileType::Player) {
        return { "The starting character for the overworld.",
                 "The whole overworld has one Lorekeeper start.",
                 "player hero spawn entrance" };
    }
    if (const auto* group = editorTilePalette::groupFor(tile);
        group && group->rotationOnly) {
        tile = group->variants().front();
    }
    if (tileTypeIsGround(tile)) {
        return { "A solid floor that supports tiles above it.",
                 "Paint on the floor layer to build a walking surface.",
                 "terrain base platform" };
    }
    if (tileTypeIsCliffWall(tile)) {
        return { "A solid cliff with a walkable top.",
                 "Place next to other cliffs to form a raised ledge.",
                 "terrain ledge cliffside elevation" };
    }
    if (tileTypeIsWall(tile)) {
        return { "A solid barrier that blocks movement and sight.",
                 "Paint above the floor to block a path.",
                 "obstacle barrier stone" };
    }
    if (tileTypeIsWardrobe(tile)) {
        return { "Changes a hero to the character shown on the wardrobe.",
                 "Place on a supported path a hero can walk through.",
                 "costume class transform switch hero" };
    }

    constexpr std::string_view heroStart =
        "Place on a supported tile where a hero should start.";
    switch (tile) {
    case TileType::Air:
        return { "Empty space.",
                 "Erase a tile to remove it from the cell.",
                 "erase remove void" };
    case TileType::End:
        return {
            "Finish by putting every hero on a goal and filling every goal.",
            "Place on a supported cell the hero can reach.",
            "exit finish win target objective"
        };
    case TileType::Player:
    case TileType::Rogue:
        return { "A hero who can push one obstacle at a time.",
                 heroStart,
                 "paladin player rogue start spawn" };
    case TileType::Knight:
        return { "A hero who can push a whole chain of obstacles.",
                 "Leave room at the far end of the chain.",
                 "heavy strength shove player start spawn" };
    case TileType::Thief:
        return {
            "A hero who pulls the object directly behind them as they move.",
            "Leave room for the Thief to walk past the object and pull it.",
            "drag player start spawn"
        };
    case TileType::Witch:
        return { "A hero who swaps with the nearest visible movable unit when "
                 "moving toward it.",
                 "Leave a straight, unobstructed path to a swap target.",
                 "teleport spell exchange player start spawn" };
    case TileType::Bard:
        return { "When the Bard moves, nearby objects and enemies try to move "
                 "with them.",
                 "Place near movable units to use the Bard's aura.",
                 "music aura player start spawn" };
    case TileType::Cleric:
        return { "A hero immune to attacks who also protects adjacent allies.",
                 "Keep allies beside the Cleric on the same layer.",
                 "healer shield immunity protection aura player start spawn" };
    case TileType::Ranger:
        return { "A hero who pushes one obstacle and becomes a skipping "
                 "crystal when crystallized.",
                 heroStart,
                 "player start spawn" };
    case TileType::Druid:
        return { "Bumps heroes and enemies into crystal form, and bumps "
                 "crystals to restore them.",
                 "Leave space for the Druid to approach a hero or enemy.",
                 "crystallize transform petrify player start spawn" };
    case TileType::Engineer:
        return { "Walks through gems and carries several at once, but cannot "
                 "push or turn without walking.",
                 "Use Pick up / place gem while standing on a gem or an "
                 "empty gem receiver.",
                 "carry collect pickup gemstone jewel player start spawn" };
    case TileType::Rock:
        return { "A pushable block that can hold a pressure plate down.",
                 "Leave room for a push. Use Connect to make two stones move "
                 "together.",
                 "box crate boulder weight sokoban synchronized" };
    case TileType::RoundRock:
        return { "A pushable stone that skips across water and can become a "
                 "stepping stone.",
                 "Place on shore with open water in the direction of the push.",
                 "boulder rolling skipping stone" };
    case TileType::Crystal:
        return { "A pushable crystal block.",
                 "Place above a solid surface with room for a push.",
                 "crystal rock block" };
    case TileType::Gem:
        return { "A pushable blue gem that fills a gem receiver.",
                 "Push or carry one onto every gem receiver to power all beams. Gems "
                 "are non-organic, so turrets do not target them.",
                 "jewel gemstone sapphire blue receiver socket slot power" };
    case TileType::PowerupForcePush:
        return { "Grants Force Push when a hero walks over it, for this puzzle.",
                 "Use Activate while facing an adjacent movable object to "
                 "launch it to the first cell where it can land, even over walls.",
                 "powerup pickup collect sword force push launch shove upgrade" };
    case TileType::PowerupRotator:
        return { "Grants Rotator when a hero walks over it, for this puzzle.",
                 "Stand in a beam and press Activate. Every emitter lighting "
                 "you turns to face your direction. Anything stacked on it "
                 "turns with it.",
                 "powerup pickup collect beam emitter rotate aim turn light upgrade" };
    case TileType::SkippingCrystal:
        return { "A pushable crystal that skips across water.",
                 "Place on shore and leave a straight path across the water.",
                 "crystal round rock stepping stone" };
    case TileType::Water:
        return { "A hazard that can drown heroes. Floating pads and sunken "
                 "rocks can provide a crossing.",
                 "Paint on the floor layer to make a water gap.",
                 "pool river lake hazard drown" };
    case TileType::StreamUp:
        return { "A current that carries lily pads and their riders.",
                 "Paint on existing water. Rotate to set the flow direction.",
                 "current river drift flow" };
    case TileType::LilyPad:
        return { "A pushable floating platform that carries riders.",
                 "Paint in an empty cell one layer above water.",
                 "leaf raft float ferry platform" };
    case TileType::Ladder:
        return { "Lets heroes climb between layers.",
                 "Paint next to ground on the same layer.",
                 "stairs vertical ramp climb" };
    case TileType::Decorative:
        return { "A visual prop that characters can walk through.",
                 "Place where it will dress up the board without hiding puzzle "
                 "pieces.",
                 "decoration scenery prop art" };
    case TileType::Ice:
        return { "A pushable block that makes units slide across its top.",
                 "Leave a clear run for sliding and room to push the block.",
                 "slippery frozen momentum" };
    case TileType::PlainMirrorNorthWest:
        return { "A pushable mirror that turns a beam of light a quarter "
                 "turn between its two faces. Its back stops the beam.",
                 "Rotate to aim both faces. It reflects light only: Activate "
                 "does nothing to it.",
                 "reflection reflect light ray beam bounce turn glass" };
    case TileType::MagicMirrorNorthWest:
        return { "Use Activate to reflect organic units between the "
                 "mirror's two rays. It turns beams of light as a mirror "
                 "does.",
                 "Rotate to aim both rays and leave the reflected cell clear.",
                 "reflection clone copy duplicate swap enchanted beam light" };
    case TileType::RobotNorth:
        return {
            "A pushable platform that patrols and reverses when blocked.",
            "Rotate to set its starting direction and leave a straight lane.",
            "patrol rover moving platform rider"
        };
    case TileType::Enemy:
        return {
            "Faces nearby heroes and attacks adjacent heroes.",
            "Place on a supported cell near the route you want it to guard.",
            "guard monster hazard combat"
        };
    case TileType::PressurePlate:
        return { "Sends a signal while a unit or movable object stands on it.",
                 "Place where a hero or object can stand. Use Connect to wire "
                 "it to a device.",
                 "weight switch trigger sensor pressure" };
    case TileType::GemReceiver:
        return { "A socket activated only by a gem. All receivers must be "
                 "filled for the puzzle's beams to shine.",
                 "Place on a supported path, then push a gem onto it. Gems "
                 "and receivers stack in either painting order. No wiring "
                 "is needed. Puzzles without receivers keep beams on.",
                 "gem slot socket jewel receptacle beam power activator" };
    case TileType::Gate:
        return { "A solid barrier that normally opens when all linked sources "
                 "are active.",
                 "Place in a passage. Use Connect to choose a plate, button, "
                 "or lever. Painting it red also allows a hero in red light "
                 "to unlock it.",
                 "door bridge trapdoor switch barrier" };
    case TileType::EnemyGate:
        return { "A barrier that normally opens once all enemies and turrets "
                 "are defeated.",
                 "Place in a passage you want to lock until the hazards are "
                 "cleared. Opens automatically.",
                 "door barrier combat clear defeat" };
    case TileType::LockPlate:
        return { "Holds any unit standing on it in place while enabled.",
                 "Place on the route of a unit you want to hold. A linked "
                 "signal controls the lock.",
                 "freeze trap stop hold immobilize" };
    case TileType::ButtonNorth:
        return {
            "Sends a brief signal when a hero stands on it and uses Activate.",
            "Rotate to choose its edge. Use Connect to wire it to a device.",
            "switch pulse trigger interact"
        };
    case TileType::LeverNorth:
        return {
            "Toggles a persistent signal when a hero stands on it and uses "
            "Activate.",
            "Rotate to choose its edge. Use Connect to wire it to a device.",
            "switch toggle trigger interact"
        };
    case TileType::ConveyorUp:
        return {
            "Automatically carries heroes and movable units in one direction.",
            "Place above the floor and rotate to aim the belt.",
            "belt automatic motion transport"
        };
    case TileType::RotatorClockwise:
        return {
            "Turns the unit on it clockwise when its linked sources activate.",
            "Place where a unit can stand. Use Connect to choose its signal "
            "sources.",
            "rotate turn spin pivot cog"
        };
    case TileType::RotatorCounterClockwise:
        return { "Turns the unit on it counter-clockwise when its linked "
                 "sources activate.",
                 "Place where a unit can stand. Use Connect to choose its "
                 "signal sources.",
                 "rotate turn spin pivot cog" };
    case TileType::Elevator:
        return { "Carries riders between configured layers when its linked "
                 "sources activate.",
                 "Leave the shaft clear. In Connect, choose another layer and "
                 "add a stop.",
                 "lift platform moving vertical stops" };
    case TileType::PortalNorth:
        return { "Teleports a unit crossing its edge to its paired portal.",
                 "Rotate to choose its edge. Use Connect to pair it with "
                 "another portal.",
                 "warp teleport doorway transport pair" };
    case TileType::TurretNorth:
        return { "A pushable turret that targets organic units: characters, "
                 "crystals and other turrets.",
                 "Rotate to aim along a clear row or column. Obstacles "
                 "block its sight without drawing fire.",
                 "laser hazard gun shoot cannon" };
    case TileType::BeamEmitterGreenNorth:
        return { "A pushable caster of a green beam. A hero standing in the "
                 "beam can pass through whatever terrain the beam passes "
                 "through.",
                 "Rotate to aim it. Mirrors turn the beam; rocks and "
                 "emitters stop it.",
                 "light ray beamcaster lantern phase ghost" };
    case TileType::BeamEmitterOrangeNorth:
        return { "A pushable caster of an orange beam. Each orange beam "
                 "lighting a hero doubles that hero's step distance.",
                 "Moves use only the origin and destination. Rotate to aim; "
                 "mirrors turn the beam and rocks stop it.",
                 "light ray beamcaster lantern orange distance stride teleport" };
    case TileType::BeamEmitterPinkNorth:
        return { "Walking along its pink-purple beam teleports a hero to "
                 "its endpoint through every mirror turn and portal.",
                 "An invalid or occupied endpoint blocks movement; teleporting "
                 "never pushes another unit. An open end into the "
                 "void kills the hero. Step sideways to leave the beam; "
                 "walking backward returns toward the emitter.",
                 "light ray beamcaster lantern pink purple magenta endpoint teleport" };
    case TileType::BeamEmitterBlueNorth:
        return { "A pushable caster of a cyan-blue beam. Each blue beam "
                 "lighting a hero adds one point of pushing power.",
                 "Overlapping beams add together while the hero stands in "
                 "them. Rotate to aim; mirrors turn the beam and rocks "
                 "stop it.",
                 "light ray beamcaster lantern blue cyan aqua push strength power" };
    case TileType::BeamEmitterYellowNorth:
        return { "A pushable caster of a yellow beam. A hero in its light "
                 "breaks a rock or crystal when a normal push cannot move it.",
                 "Pushing takes priority. When it fails, the targeted stone "
                 "shatters while the hero stays in place. Rotate to aim.",
                 "light ray beamcaster lantern yellow gold break smash shatter stone" };
    case TileType::BeamEmitterRedNorth:
        return { "A pushable caster of a red beam. A hero in its light can "
                 "unlock a closed regular gate painted red.",
                 "Walk toward the gate to unlock it while staying in place. "
                 "Another input enters it. It stays open until undo or restart; "
                 "enemy gates cannot be unlocked this way.",
                 "light ray beamcaster lantern red crimson unlock gate key open" };
    case TileType::RailStraightNorthSouth:
        return { "A straight piece of minecart track.",
                 "Rotate to connect its ends to neighboring track.",
                 "train railway rails track straight" };
    case TileType::RailCornerNorthEast:
        return { "A curved piece of minecart track.",
                 "Rotate the bend so both ends meet neighboring track.",
                 "train railway rails track bend curve" };
    case TileType::RailStopNorthSouth:
        return { "A track section where a minecart can start and stop.",
                 "Connect it to track and paint the cart in the same cell.",
                 "train railway rails track station" };
    case TileType::Minecart:
        return {
            "Carries riders along connected track when its linked sources "
            "activate.",
            "Paint on an existing Rail Stop and connect it to another stop.",
            "train wagon railway rails track cart"
        };
    case TileType::MinecartGate:
        return { "A rail barrier that lets empty carts and carts carrying "
                 "characters pass.",
                 "Paint over a rail. The barrier lifts automatically as a cart "
                 "passes.",
                 "train railway rails track barrier crossing" };
    case TileType::LecternNorth:
        return {
            "A stand that opens its authored text when a hero walks into it.",
            "Rotate to choose its facing. Right-click to edit the text.",
            "book sign text message instructions"
        };
    default:
        return {};
    }
}

[[nodiscard]] inline bool matches(
    TileType tile,
    std::string_view group,
    std::string_view query,
    bool overworld = false)
{
    const Entry entry = forTile(tile, overworld);
    const std::array fields { name(tile, overworld),
                              group,
                              entry.description,
                              entry.placementHint,
                              entry.aliases };
    return matchesSearchTerms(fields, query);
}

} // namespace sokoban::makerTileGuide
