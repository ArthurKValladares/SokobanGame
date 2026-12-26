#include "BeamPower.hpp"
#include "TestHarness.hpp"

#include "engine/Beams.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/PlayerProfile.hpp"
#include "engine/PuzzleEditor.hpp"
#include "engine/Solution.hpp"
#include "engine/StateDelta.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

void runPistonEdgeTests();

namespace {
using namespace sokoban;
constexpr GridPosition3 base { 3, 3, 1 };
constexpr GridPosition3 source { 0, 1, 1 };

Puzzle::Definition fixture(TileType facing = TileType::PistonEast)
{
    Puzzle::Definition definition;
    definition.layers = { std::vector<std::string>(7, "........"),
        std::vector<std::string>(7, "        ") };
    definition.layers[1][0][0] = 'C';
    definition.layers[1][0][7] = 'E';
    definition.layers[1][1][0] = 'P';
    definition.layers[1][3][3] = tileTypeToChar(facing);
    definition.pistons.push_back({ .cell = base, .pressurePlates = { source } });
    return definition;
}

void paint(Puzzle::Definition& definition, GridPosition3 cell, TileType tile)
{
    definition.layers[static_cast<std::size_t>(cell.z)]
        [static_cast<std::size_t>(cell.y)][static_cast<std::size_t>(cell.x)] = tileTypeToChar(tile);
}

GameState power(const Puzzle& puzzle)
{
    return rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Down);
}

void testDirectionsAndHolding()
{
    TEST("Pistons push one cell in all directions and hold without pushing again");
    constexpr std::array facings { TileType::PistonNorth, TileType::PistonEast,
        TileType::PistonSouth, TileType::PistonWest };
    constexpr std::array<GridPosition3, 4> heads { { { 3, 2, 1 }, { 4, 3, 1 },
        { 3, 4, 1 }, { 2, 3, 1 } } };
    for (std::size_t index = 0; index < facings.size(); ++index) {
        auto definition = fixture(facings[index]);
        paint(definition, heads[index], TileType::Rock);
        const auto puzzle = Puzzle::loadFromDefinition(definition, "piston direction");
        const auto before = rules::initialState(puzzle);
        CHECK(before.pistons.size() == 1);
        CHECK(!before.pistons.front().extended);
        CHECK(rules::pistonHeadCell(puzzle, puzzle.pistons().front()) == heads[index]);
        const auto after = rules::step(puzzle, before, MoveDirection::Down);
        const GridPosition3 destination { 2 * heads[index].x - base.x,
            2 * heads[index].y - base.y, 1 };
        CHECK(after.pistons.front().extended);
        CHECK(after.movables.front().cell == destination);
        CHECK(tileTypeIsPiston(rules::liveTileAt(puzzle, after, heads[index])));
        CHECK(!rules::cellAllowsEntity(puzzle, after, heads[index]));
        CHECK(rules::step(puzzle, after) == after);
        const auto released = rules::step(puzzle, after, MoveDirection::Up);
        CHECK(!released.pistons.front().extended);
        CHECK(released.movables.front().cell == destination);
        CHECK(rules::cellAllowsEntity(puzzle, released, heads[index]));
        CHECK(tileTypeIsSolidBlock(facings[index]));
        CHECK(rotateTileType(facings[index], 4) == facings[index]);
        CHECK(rotateTileType(facings[index], 1) == facings[(index + 1) % facings.size()]);
    }
}

void testChainsJamsAndRetry()
{
    TEST("Pistons push chains atomically and retry a powered jam after it clears");
    auto definition = fixture();
    paint(definition, { 4, 3, 1 }, TileType::Rock);
    paint(definition, { 5, 3, 1 }, TileType::Rock);
    paint(definition, { 6, 3, 1 }, TileType::Wall);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "jammed piston");
    const auto blocked = power(puzzle);
    CHECK(!blocked.pistons.front().extended);
    CHECK(blocked.movables[0].cell == (GridPosition3 { 4, 3, 1 }));
    CHECK(blocked.movables[1].cell == (GridPosition3 { 5, 3, 1 }));
    auto cleared = blocked;
    cleared.movables[1].cell = { 5, 4, 1 };
    const auto retried = rules::step(puzzle, cleared);
    CHECK(retried.pistons.front().extended);
    CHECK(retried.movables[0].cell == (GridPosition3 { 5, 3, 1 }));
    CHECK(retried.movables[1].cell == cleared.movables[1].cell);

    paint(definition, { 6, 3, 1 }, TileType::Air);
    const auto free = Puzzle::loadFromDefinition(definition, "chain piston");
    const auto pushed = power(free);
    CHECK(pushed.pistons.front().extended);
    CHECK(pushed.movables[0].cell == (GridPosition3 { 5, 3, 1 }));
    CHECK(pushed.movables[1].cell == (GridPosition3 { 6, 3, 1 }));
}

void testSourcesAndInitialPower()
{
    TEST("All linked sources are required; starting occupancy powers pistons; unlinked stays retracted");
    auto definition = fixture();
    paint(definition, { 4, 3, 1 }, TileType::Rock);
    definition.pistons.front().pressurePlates.push_back({ 1, 1, 1 });
    paint(definition, { 1, 1, 1 }, TileType::PressurePlate);
    const auto twoSources = Puzzle::loadFromDefinition(definition, "two piston sources");
    CHECK(!power(twoSources).pistons.front().extended);
    paint(definition, { 1, 1, 1 }, TileType::Rock);
    definition.plates.push_back({ .cell = { 1, 1, 1 }, .tile = TileType::PressurePlate });
    const auto both = Puzzle::loadFromDefinition(definition, "both piston sources");
    CHECK(power(both).pistons.front().extended);

    definition.layers[1][0][0] = ' ';
    definition.layers[1][1][0] = 'C';
    definition.plates.push_back({ .cell = source, .tile = TileType::PressurePlate });
    const auto occupied = Puzzle::loadFromDefinition(definition, "initial piston power");
    CHECK(rules::initialState(occupied).pistons.front().extended);
    definition.pistons.front().pressurePlates.clear();
    const auto unlinked = Puzzle::loadFromDefinition(definition, "unlinked piston");
    CHECK(!rules::initialState(unlinked).pistons.front().extended);
    CHECK(!rules::step(unlinked, rules::initialState(unlinked)).pistons.front().extended);
}

void testLeverAndButton()
{
    TEST("Levers hold pistons extended and buttons supply one pulse");
    for (const auto tile : { TileType::LeverNorth, TileType::ButtonNorth }) {
        auto definition = fixture();
        paint(definition, source, tile);
        paint(definition, { 4, 3, 1 }, TileType::Rock);
        const auto puzzle = Puzzle::loadFromDefinition(definition, "piston activate source");
        auto state = power(puzzle);
        CHECK(!state.pistons.front().extended);
        const auto activated = rules::activate(puzzle, state);
        CHECK(activated.has_value());
        if (!activated) continue;
        CHECK(activated->movables.front().cell == (GridPosition3 { 5, 3, 1 }));
        if (tileTypeIsLever(tile)) {
            CHECK(activated->pistons.front().extended);
            state = rules::step(puzzle, *activated, MoveDirection::Up);
            CHECK(state.pistons.front().extended);
            state = rules::step(puzzle, state, MoveDirection::Down);
            const auto off = rules::activate(puzzle, state);
            CHECK(off.has_value());
            if (off) CHECK(!off->pistons.front().extended);
        } else {
            CHECK(!activated->pistons.front().extended);
            CHECK(activated->activeButtons.empty());
            state = rules::step(puzzle, *activated);
            CHECK(state == *activated);
            CHECK(!state.pistons.front().extended);
        }
    }
}

void testFencesLocksAndMirrors()
{
    TEST("Pistons respect fences and locks, and push ordinary mirrors");
    auto definition = fixture();
    paint(definition, { 4, 3, 1 }, TileType::PlainMirrorNorthWest);
    definition.fences.push_back({ .cell = { 4, 3, 1 }, .tile = TileType::FenceEast });
    const auto fenced = Puzzle::loadFromDefinition(definition, "fenced piston");
    CHECK(!power(fenced).pistons.front().extended);
    definition.fences.clear();
    definition.plates.push_back({ .cell = { 4, 3, 1 }, .tile = TileType::LockPlate });
    definition.lockPlates.push_back({ .cell = { 4, 3, 1 }, .startEnabled = true });
    const auto locked = Puzzle::loadFromDefinition(definition, "locked piston");
    CHECK(!power(locked).pistons.front().extended);
    definition.lockPlates.clear();
    definition.plates.clear();
    const auto free = Puzzle::loadFromDefinition(definition, "mirror piston");
    const auto state = power(free);
    CHECK(state.pistons.front().extended);
    CHECK(state.movables.front().cell == (GridPosition3 { 5, 3, 1 }));
    CHECK(state.movables.front().type == TileType::PlainMirrorNorthWest);
}

void testSlidesPortalsAndHeadSupport()
{
    TEST("Piston pushes start ice slides, cross portals, and leave a supporting head");
    auto definition = fixture();
    paint(definition, { 4, 3, 1 }, TileType::Ice);
    const auto icy = Puzzle::loadFromDefinition(definition, "piston ice");
    auto state = power(icy);
    CHECK(state.movables.back().sliding == MoveDirection::Right);
    state = rules::step(icy, state);
    CHECK(state.movables.back().cell == (GridPosition3 { 6, 3, 1 }));

    definition = fixture();
    paint(definition, { 4, 3, 1 }, TileType::Rock);
    definition.plates.push_back({ .cell = { 4, 3, 1 }, .tile = TileType::PortalEast });
    paint(definition, { 6, 5, 1 }, TileType::PortalWest);
    definition.portals = { { .cell = { 4, 3, 1 }, .color = { 1, 0, 0 } },
        { .cell = { 6, 5, 1 }, .color = { 1, 0, 0 } } };
    const auto portal = Puzzle::loadFromDefinition(definition, "piston portal");
    const auto transited = power(portal);
    CHECK(transited.pistons.front().extended);
    CHECK(transited.movables.front().cell == (GridPosition3 { 6, 5, 1 }));

    definition = fixture();
    definition.layers.push_back(std::vector<std::string>(7, "        "));
    const auto support = Puzzle::loadFromDefinition(definition, "piston support");
    state = power(support);
    state.movables.push_back({ .id = 999, .type = TileType::Rock, .cell = { 4, 3, 2 } });
    CHECK(!rules::step(support, state).movables.back().fallen);
    const auto released = rules::step(support, state, MoveDirection::Up);
    CHECK(!released.pistons.front().extended);
    CHECK(released.movables.back().cell == (GridPosition3 { 4, 3, 1 }));
}

void testAuthoringRoundTripAndDigest()
{
    TEST("Piston metadata round-trips, rotates in Maker, and affects gameplay digest");
    auto definition = fixture();
    const auto lines = Puzzle::serializeDefinition(definition);
    CHECK(Puzzle::parseDefinition(lines, "piston round trip") == definition);
    CHECK(std::ranges::any_of(lines, [](const auto& line) { return line.starts_with("@piston "); }));
    auto disconnected = definition;
    disconnected.pistons.front().pressurePlates.clear();
    CHECK(solution::puzzleDigest(definition) != solution::puzzleDigest(disconnected));
    auto recolored = definition;
    recolored.pistons.front().color = { 0.1f, 0.2f, 0.3f };
    CHECK(solution::puzzleDigest(definition) == solution::puzzleDigest(recolored));
    PuzzleEditor editor;
    editor.loadDraft(definition);
    CHECK(editor.linkEndpointAt(base).has_value());
    CHECK(editor.linkSourcesForDevice(base) == std::vector<GridPosition3> { source });
    CHECK(editor.setTileVariant(base, TileType::PistonEast, TileType::PistonSouth));
    CHECK(editor.documentDefinition().pistons.front().pressurePlates == definition.pistons.front().pressurePlates);
    CHECK(editor.documentToPuzzle().tileAt({ 3, 3, 1 }) == TileType::PistonSouth);
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentToPuzzle().tileAt({ 3, 3, 1 }) == TileType::PistonEast);
    CHECK(editor.eraseCell(base));
    CHECK(editor.documentDefinition().pistons.empty());
    CHECK(editor.tryUndoEdit());
    CHECK(editor.documentDefinition().pistons.size() == 1);
}

void testHeadsBlockLight()
{
    TEST("A piston base and its extended head both stop beams");
    auto definition = fixture();
    paint(definition, { 7, 3, 1 }, TileType::BeamEmitterGreenWest);
    const auto puzzle = loadWithBeamPower(definition, "piston light blocker");
    const auto retracted = rules::traceBeams(puzzle, rules::initialState(puzzle));
    const auto extended = rules::traceBeams(puzzle, power(puzzle));
    CHECK(retracted.segments.size() == 1);
    CHECK(extended.segments.size() == 1);
    if (!retracted.segments.empty()) {
        CHECK(retracted.segments.front().to == base);
        CHECK(retracted.segments.front().end == rules::BeamEnd::Blocked);
    }
    if (!extended.segments.empty()) {
        CHECK(extended.segments.front().to == (GridPosition3 { 4, 3, 1 }));
        CHECK(extended.segments.front().end == rules::BeamEnd::Blocked);
    }
}

void testUndoCheckpointAndRecording()
{
    TEST("Piston state survives deltas, undo, checkpoints, save files and recordings");
    auto definition = fixture();
    paint(definition, { 4, 3, 1 }, TileType::Rock);
    const auto puzzle = Puzzle::loadFromDefinition(definition, "piston persistence");
    const auto before = rules::initialState(puzzle);
    const auto after = power(puzzle);
    const auto delta = StateDelta::between(before, after);
    auto applied = before;
    delta.applyTo(applied);
    CHECK(applied == after);
    delta.inverted().applyTo(applied);
    CHECK(applied == before);
    CHECK(solution::stateDigest(before, before.players.front().controller, false) !=
        solution::stateDigest(after, after.players.front().controller, false));
    solution::Solution recording;
    recording.puzzleDigest = solution::puzzleDigest(definition);
    recording.run.frames.push_back({ .elapsedSeconds = 0.1f });
    recording.run.finalState = after;
    recording.run.activeHeroController = after.players.front().controller;
    CHECK(solution::parse(solution::serialize(recording)) == recording);

    GameplaySession session;
    session.reset(puzzle);
    session.queueMove(MoveDirection::Down);
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(10.0f);
    session.completeActiveAction();
    CHECK(session.state().pistons.front().extended);
    const auto snapshot = session.snapshot();
    GameplaySession restored;
    CHECK(restored.restore(puzzle, snapshot));
    CHECK(restored.state() == session.state());
    auto invalid = snapshot;
    invalid.state.pistons.clear();
    CHECK(!restored.restore(puzzle, invalid));
    PlayerProfile profile;
    profile.currentPuzzle = { 1 };
    profile.worldContext = PlayerProfile::WorldContext::Puzzle;
    profile.activePuzzle = PlayerProfile::ActivePuzzle { .puzzle = { 1 }, .session = snapshot };
    CHECK(decodePlayerProfile(profile.serialize()) == profile);
    session.queueUndo();
    CHECK(session.tryStartNextAction(puzzle, {}));
    session.advanceActiveAction(10.0f);
    session.completeActiveAction();
    CHECK(session.state() == before);
}

std::vector<ActionControlTrack> controlsAt(const ActionPresentationTimeline& timeline,
    GridPosition3 cell)
{
    std::vector<ActionControlTrack> controls;
    for (const auto& track : timeline.controls) {
        if (track.cell == cell) controls.push_back(track);
    }
    std::ranges::sort(controls, {}, &ActionControlTrack::startSeconds);
    return controls;
}

void checkStroke(const ActionPresentationTimeline& timeline, GridPosition3 cell)
{
    const auto tracks = controlsAt(timeline, cell);
    CHECK(tracks.size() == 2);
    if (tracks.size() != 2) return;
    CHECK(tracks[0].from == 0.0f && tracks[0].to == 1.0f);
    CHECK(tracks[1].from == 1.0f && tracks[1].to == 0.0f);
    CHECK(tracks[0].durationSeconds > 0.0f);
    CHECK(tracks[1].durationSeconds > 0.0f);
    CHECK(tracks[1].startSeconds >= tracks[0].startSeconds + tracks[0].durationSeconds);
    CHECK(timeline.durationSeconds >= tracks[1].startSeconds + tracks[1].durationSeconds);
}

void testSelfReleasingStrokeSurvivesProductionPresentationUndoAndSave()
{
    TEST("A hero triggering the piston at its own head records extension and retraction");
    auto definition = fixture();
    const GridPosition3 head { 4, 3, 1 }, hero { 4, 2, 1 };
    paint(definition, { 0, 0, 1 }, TileType::Air);
    paint(definition, source, TileType::Air);
    paint(definition, hero, TileType::Player);
    paint(definition, head, TileType::PressurePlate);
    definition.pistons.front().pressurePlates = { head };
    const auto puzzle = Puzzle::loadFromDefinition(definition, "self-releasing visible piston");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.2f);
    const auto before = session.state();
    CHECK(!before.pistons.front().extended);
    GameplayPresentation presentation;
    presentation.resetEntities(before);
    (void)GameplayLoop::update(puzzle, session, presentation,
        { .down = { .pressed = true } }, 0.001f, true);
    CHECK(session.moving());
    if (!session.moving()) return;
    const auto action = session.activeAction();
    CHECK(action.after.players.front().cell == (GridPosition3 { 5, 3, 1 }));
    CHECK(!action.after.pistons.front().extended);
    checkStroke(action.presentation, base);
    const auto tracks = controlsAt(action.presentation, base);
    if (tracks.size() == 2) {
        const float fullExtension = tracks[0].startSeconds + tracks[0].durationSeconds;
        presentation.seekAction(action, fullExtension);
        CHECK(presentation.controlActivation(base).has_value());
        if (presentation.controlActivation(base)) {
            CHECK(std::abs(*presentation.controlActivation(base) - 1.0f) < 0.0001f);
        }
    }
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 2.0f, true);
    CHECK(!session.moving());
    const auto snapshot = session.snapshot();
    CHECK(snapshot.undoStack.size() == 1);
    if (snapshot.undoStack.empty()) return;
    CHECK(snapshot.undoStack.back().presentation == action.presentation);
    PlayerProfile profile;
    profile.currentPuzzle = { 1 };
    profile.worldContext = PlayerProfile::WorldContext::Puzzle;
    profile.activePuzzle = PlayerProfile::ActivePuzzle { .puzzle = { 1 }, .session = snapshot };
    const auto decoded = decodePlayerProfile(profile.serialize());
    CHECK(decoded == profile);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, decoded.activePuzzle->session));
    GameplayPresentation undoPresentation;
    undoPresentation.resetEntities(restored.state());
    (void)GameplayLoop::update(puzzle, restored, undoPresentation,
        { .undoPressed = true }, 0.001f, true);
    CHECK(restored.moving());
    if (!restored.moving()) return;
    const auto undo = restored.activeAction();
    CHECK(undo.reversed);
    CHECK(undo.presentation == action.presentation);
    if (tracks.size() == 2) {
        const float fullExtension = tracks[0].startSeconds + tracks[0].durationSeconds;
        undoPresentation.seekAction(undo, undo.presentation.durationSeconds - fullExtension);
        CHECK(undoPresentation.controlActivation(base).has_value());
        if (undoPresentation.controlActivation(base)) {
            CHECK(std::abs(*undoPresentation.controlActivation(base) - 1.0f) < 0.0001f);
        }
    }
    (void)GameplayLoop::update(puzzle, restored, undoPresentation, {}, 2.0f, true);
    CHECK(restored.state() == before);
    CHECK(restored.snapshot().undoStack.empty());
}

void testClosedPistonCircuitRecordsStrokesWithIdenticalWorldEndpoints()
{
    TEST("A closed piston circuit keeps actual strokes even when the whole world returns to its starting state");
    auto definition = fixture();
    constexpr GridPosition3 hero { 4, 2, 1 }, first { 4, 3, 1 },
        second { 5, 3, 1 }, third { 5, 2, 1 },
        secondBase { 5, 4, 1 }, thirdBase { 6, 2, 1 };
    paint(definition, { 0, 0, 1 }, TileType::Air);
    paint(definition, source, TileType::Air);
    for (const auto cell : { first, second, third }) paint(definition, cell, TileType::PressurePlate);
    // The authored hero starts on the last source. Initial device settlement
    // pushes it Left onto the circuit entrance, giving a reachable facing
    // without changing state or inventing checkpoint history in the test.
    paint(definition, third, TileType::Player);
    definition.plates.push_back({ .cell = third, .tile = TileType::PressurePlate });
    definition.pistons.front().pressurePlates = { first };
    paint(definition, secondBase, TileType::PistonNorth);
    paint(definition, thirdBase, TileType::PistonWest);
    definition.pistons.push_back({ .cell = secondBase, .pressurePlates = { second } });
    definition.pistons.push_back({ .cell = thirdBase, .pressurePlates = { third } });
    const auto puzzle = Puzzle::loadFromDefinition(definition, "closed piston circuit");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.2f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    const auto ready = session.state();
    CHECK(ready.players.front().cell == hero);
    CHECK(ready.players.front().facing == MoveDirection::Left);
    const auto historySize = session.snapshot().undoStack.size();
    const auto planned = plans::planPlayerStep(puzzle, ready, MoveDirection::Down, {}, 0.2f);
    CHECK(planned.has_value());
    if (planned) {
        CHECK(planned->action.before == planned->action.after);
        CHECK(planned->pistonChanges.size() == 6);
        CHECK(planned->pressurePlateActivityChanged);
    }
    (void)GameplayLoop::update(puzzle, session, presentation,
        { .down = { .pressed = true } }, 0.001f, true);
    CHECK(session.moving());
    if (!session.moving()) return;
    const auto action = session.activeAction();
    CHECK(action.before == ready && action.after == ready);
    for (const auto cell : { base, secondBase, thirdBase }) checkStroke(action.presentation, cell);
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 2.0f, true);
    CHECK(session.state() == ready);
    const auto snapshot = session.snapshot();
    CHECK(snapshot.undoStack.size() == historySize + 1);
    CHECK(snapshot.undoStack.back().presentation == action.presentation);
    GameplaySession restored;
    CHECK(restored.restore(puzzle, snapshot));
    PlayerProfile profile;
    profile.currentPuzzle = { 1 };
    profile.worldContext = PlayerProfile::WorldContext::Puzzle;
    profile.activePuzzle = PlayerProfile::ActivePuzzle { .puzzle = { 1 }, .session = snapshot };
    const auto decoded = decodePlayerProfile(profile.serialize());
    CHECK(decoded == profile);
    CHECK(restored.restore(puzzle, decoded.activePuzzle->session));
    GameplayPresentation undoPresentation;
    undoPresentation.resetEntities(restored.state());
    (void)GameplayLoop::update(puzzle, restored, undoPresentation,
        { .undoPressed = true }, 0.001f, true);
    CHECK(restored.moving());
    if (!restored.moving()) return;
    CHECK(restored.activeAction().reversed);
    CHECK(restored.activeAction().presentation == action.presentation);
    (void)GameplayLoop::update(puzzle, restored, undoPresentation, {}, 2.0f, true);
    CHECK(restored.state() == ready);
    CHECK(restored.snapshot().undoStack.size() == historySize);
}

void testFastPistonWaitsBeforeItsDeferredSlideRetractsIt()
{
    TEST("A fast deferred ice slide waits for the visible piston extension without jumping its pose");
    auto definition = fixture();
    constexpr GridPosition3 iceSource { 0, 2, 1 };
    paint(definition, source, TileType::Ice);
    paint(definition, iceSource, TileType::PressurePlate);
    definition.pistons.front().pressurePlates = { iceSource };
    const auto puzzle = Puzzle::loadFromDefinition(definition, "fast piston and deferred ice");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.05f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    (void)GameplayLoop::update(puzzle, session, presentation,
        { .down = { .pressed = true } }, 0.001f, true);
    CHECK(session.inFlight().size() == 2);
    if (session.inFlight().size() != 2) return;
    const auto cause = session.inFlight()[0];
    const auto follower = session.inFlight()[1];
    CHECK(cause.causalGroup != 0 && cause.causalGroup == follower.causalGroup);
    const auto extension = controlsAt(cause.plan.presentation, base);
    const auto retraction = controlsAt(follower.plan.presentation, base);
    CHECK(extension.size() == 1 && retraction.size() == 1);
    if (extension.size() != 1 || retraction.size() != 1) return;
    CHECK(extension[0].from == 0.0f && extension[0].to == 1.0f);
    CHECK(retraction[0].from == 1.0f && retraction[0].to == 0.0f);
    const float followerStart = cause.elapsedSeconds - follower.elapsedSeconds;
    CHECK(followerStart + retraction[0].startSeconds + 0.00001f >=
        extension[0].startSeconds + extension[0].durationSeconds);
    CHECK(follower.elapsedSeconds < -0.05f);
    session.setActionPresentation(cause.id, cause.plan.presentation);
    session.setActionPresentation(cause.id, cause.plan.presentation);
    CHECK(std::abs(session.findInFlight(follower.id)->elapsedSeconds - follower.elapsedSeconds) < 0.000001f);

    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.05f, true);
    CHECK(session.findInFlight(follower.id)->elapsedSeconds < 0.0f);
    CHECK(presentation.controlActivation(base).has_value());
    if (const auto amount = presentation.controlActivation(base)) CHECK(*amount > 0.1f && *amount < 0.9f);
    const float untilStart = -session.findInFlight(follower.id)->elapsedSeconds;
    (void)GameplayLoop::update(puzzle, session, presentation, {}, untilStart - 0.0001f, true);
    const float justBefore = presentation.controlActivation(base).value_or(-1.0f);
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.0002f, true);
    const float justAfter = presentation.controlActivation(base).value_or(-1.0f);
    CHECK(justBefore > 0.99f && justAfter > 0.99f);
    CHECK(std::abs(justBefore - justAfter) < 0.001f);
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 0.06f, true);
    if (const auto amount = presentation.controlActivation(base)) CHECK(*amount > 0.1f && *amount < 0.9f);
    else CHECK(false);
    (void)GameplayLoop::update(puzzle, session, presentation, {}, 2.0f, true);
    CHECK(!session.state().pistons.front().extended);
}

void testDelayedClaimsStayHeldAndOnlyUnstartedConsequencesMove()
{
    TEST("Delayed consequences retain their path claims until commit and leave other actions untouched");
    ReservationTable table;
    const ActionReservations finite { .cells = { { .cell = base, .firstStep = 2, .lastStep = 3 } } };
    const ActionReservations probe { .cells = { { .cell = base, .firstStep = 0, .lastStep = 0 } } };
    table.admit(7, finite, 10);
    CHECK(!table.conflict(probe, 11));
    CHECK(table.conflict(probe, 13).has_value());
    CHECK(!table.conflict(probe, 14));
    table.holdUntilCompletion(7);
    CHECK(!table.conflict(probe, 11));
    CHECK(table.conflict(probe, 100).has_value());
    table.release(7);
    CHECK(!table.conflict(probe, 100));

    ActionScheduler scheduler;
    scheduler.reset({}, 0.05f);
    ActionPlan action;
    action.durationSeconds = 1.0f;
    const auto admit = [&](std::size_t group, float delay, ActionReservations claims = {}) {
        const auto result = scheduler.tryStart({
            .plan = action,
            .reservations = std::move(claims),
            .deferral = { .steps = delay > 0.0f ? 1 : 0, .seconds = delay },
        }, group);
        CHECK(std::holds_alternative<ActionScheduler::Started>(result));
        return std::get<ActionScheduler::Started>(result).id;
    };
    const auto earlier = admit(17, 0.05f);
    const auto sourceId = admit(17, 0.0f);
    const auto running = admit(17, 0.0f);
    const auto deferred = admit(17, 0.05f, probe);
    const auto unrelated = admit(18, 0.05f);
    const auto revision = scheduler.stateRevision();
    scheduler.delayDeferredConsequences(sourceId, 0.07f);
    CHECK(std::abs(scheduler.find(deferred)->elapsedSeconds + 0.12f) < 0.000001f);
    CHECK(scheduler.find(earlier)->elapsedSeconds == -0.05f);
    CHECK(scheduler.find(running)->elapsedSeconds == 0.0f);
    CHECK(scheduler.find(unrelated)->elapsedSeconds == -0.05f);
    CHECK(scheduler.stateRevision() > revision);
    scheduler.advanceClock(0.1f);
    CHECK(scheduler.find(deferred)->elapsedSeconds < 0.0f);
    CHECK(std::holds_alternative<ActionScheduler::Rejection>(
        scheduler.tryStart({ .plan = action, .reservations = probe }, 99)));
}

void testPlayableExample()
{
    TEST("The shipped piston example loads and its plate drives the ice block");
    const auto puzzle = Puzzle::loadFromFile(
        std::filesystem::path(SOKOBAN_TEST_SOURCE_DIR) / "docs/examples/pistons.scr");
    CHECK(puzzle.pistons().size() == 2);
    const auto state = rules::step(puzzle, rules::initialState(puzzle), MoveDirection::Right);
    CHECK(state.pistons.front().extended || state.pistons.back().extended);
}
} // namespace

int main() try
{
    testDirectionsAndHolding();
    testChainsJamsAndRetry();
    testSourcesAndInitialPower();
    testLeverAndButton();
    testFencesLocksAndMirrors();
    testSlidesPortalsAndHeadSupport();
    testAuthoringRoundTripAndDigest();
    testHeadsBlockLight();
    testUndoCheckpointAndRecording();
    testSelfReleasingStrokeSurvivesProductionPresentationUndoAndSave();
    testClosedPistonCircuitRecordsStrokesWithIdenticalWorldEndpoints();
    testFastPistonWaitsBeforeItsDeferredSlideRetractsIt();
    testDelayedClaimsStayHeldAndOnlyUnstartedConsequencesMove();
    testPlayableExample();
    runPistonEdgeTests();
    std::cout << "PistonTests: " << checks << " checks, " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << "Piston test exception: " << error.what() << '\n';
    return 1;
}
