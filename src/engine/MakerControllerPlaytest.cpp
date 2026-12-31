#include "engine/GameplayLoop.hpp"
#include "engine/MakerControllerParts.hpp"

#include "engine/ArenaText.hpp"
#include "engine/CampaignSession.hpp"
#include "engine/Log.hpp"
#include "engine/Rules.hpp"
#include "engine/text/MakerText.hpp"
#include "engine/ui/InputPrompts.hpp"
#include "engine/ui/SelectorPrompt.hpp"
#include "engine/ui/UiScale.hpp"

#include <algorithm>
#include <exception>
#include <utility>

// Test Play: the board as it stands, and the saved puzzles that an overworld
// leads to.
namespace sokoban {

using namespace makerController;

namespace {

// A held key steps again after a while, and then faster.
constexpr float firstRepeatSeconds = 0.35f;
constexpr float repeatSeconds = 0.12f;

BindingDeviceClass promptDevice(const InputState& input)
{
    return input.activeDevice() == ActiveInputDevice::Gamepad
        ? BindingDeviceClass::Gamepad
        : BindingDeviceClass::Keyboard;
}

} // namespace

OverworldScreenId makerPlaytestScreen(
    const OverworldMap& map,
    const GameState& state)
{
    return CampaignSession::sharedPlayerScreen(map, state)
        .value_or(map.startScreen());
}

CameraAngles makerPlaytestAngles(
    const Puzzle& puzzleBoard,
    const OverworldMap* world,
    const GameState& state)
{
    if (world) {
        if (const auto* screen =
                world->screen(makerPlaytestScreen(*world, state))) {
            return screen->definition.cameraAngles.value_or(CameraAngles {});
        }
    }
    return puzzleBoard.cameraAngles().value_or(CameraAngles {});
}

void MakerController::finishEditsForPlaytest()
{
    finishMeshDrag();
    finishLevelDrag();
    session_->cancelMove();
    updateAutosave(*session_, true);
}

void MakerController::startPlaytest()
{
    finishEditsForPlaytest();
    std::optional<OverworldMap> world;
    std::optional<Puzzle> puzzleBoard;
    std::optional<solution::SolveToStore> capture;
    if (session_->overworld()) {
        world = session_->buildOverworldPlaytestMap();
        if (world) puzzleBoard = world->board();
    } else {
        if (host_.recordsSolutions()) {
            capture.emplace();
            capture->name = session_->draftName().empty()
                ? "Maker puzzle draft"
                : session_->draftName();
        }
        puzzleBoard = islandBaking(*session_).buildPlaytestPuzzle(
            capture ? &capture->definition : nullptr);
    }
    if (!puzzleBoard) {
        queueSound(UiSound::Error);
        return;
    }

    auto& playtest = playtest_.emplace();
    playtest.board.solutionCapture = std::move(capture);
    playtest.overworld = std::move(world);
    if (playtest.overworld) findPlaytestTargets(playtest);
    openPlaytest(std::move(*puzzleBoard));
}

void MakerController::startSolution()
{
    finishEditsForPlaytest();
    Puzzle::Definition definition;
    auto puzzleBoard = islandBaking(*session_).buildPlaytestPuzzle(&definition);
    if (!puzzleBoard) {
        queueSound(UiSound::Error);
        return;
    }
    auto recordings = host_.recordedSolutions(definition, session_->draftName());
    std::optional<solution::Playback> playback;
    for (auto& recording : recordings) {
        playback = solution::Playback::of(*puzzleBoard, std::move(recording), host_.animations());
        if (playback) break;
    }
    if (!playback) {
        session_->setStatus(tr(recordings.empty() ? MakerText::NoSolutionRecordedYet
                                                  : MakerText::RecordedSolutionNoLongerWorks));
        queueSound(UiSound::Error);
        return;
    }
    playtest_.emplace().solution = std::move(playback);
    openPlaytest(std::move(*puzzleBoard));
}

void MakerController::openPlaytest(Puzzle puzzleBoard)
{
    initializePlaytestBoard(
        playtest_->board, std::move(puzzleBoard), playtest_->activeOverworld());
    host_.blurTextInput();
    ui_.cancelPointerInteraction();
    viewport_.reset();
    hover_.reset();
    queueSound(UiSound::Confirm);
}

void MakerController::findPlaytestTargets(Playtest& playtest)
{
    try {
        readPuzzleCatalog();
        for (const auto& selector : playtest.overworld->selectors()) {
            if (const auto* saved =
                    savedPuzzle(selector.draftId, selector.draftName))
                playtest.selectorTargets.emplace(selector.runtimeId, *saved);
        }
    } catch (const std::exception& error) {
        log::warning(log::Category::Gameplay)
            << "Could not list saved Maker puzzles: " << error.what();
    }
}

void MakerController::initializePlaytestBoard(
    PlaytestBoard& board,
    Puzzle puzzleBoard,
    const OverworldMap* world)
{
    board.puzzle = std::move(puzzleBoard);
    host_.configurePlaytest(board.session, board.presentation);
    board.session.reset(board.puzzle);
    board.presentation.resetEntities(board.session.state());
    const CameraAngles angles =
        makerPlaytestAngles(board.puzzle, world, board.session.state());
    board.presentation.updateCameraPitch(angles.pitchDegrees, 0.0f, 0.0f);
    board.presentation.updateCameraYaw(angles.yawDegrees, 0.0f, 0.0f);
    board.solved = rules::isAtUnlockedEnd(board.puzzle, board.session.state());
    host_.ensurePuzzleAssets(board.puzzle);
    host_.setAtmosphere(board.puzzle);
}

void MakerController::endPlaytest()
{
    playtest_.reset();
    host_.restoreAtmosphere();
    ui_.cancelPointerInteraction();
    viewport_.reset();
    hover_.reset();
}

void MakerController::playSolution(
    GameplayLoop::InputFrame& input, const InputRouter::NavigationKeys& keys, float& dt)
{
    if (!playtest_->solution) return;
    auto& board = playtest_->board;
    auto& held = playtest_->heldSeconds;
    const auto either = [](GameplayLoop::ButtonState move, GameplayLoop::ButtonState arrow) {
        return GameplayLoop::ButtonState { move.pressed || arrow.pressed, move.down || arrow.down };
    };
    const auto left = either(input.left, keys.left);
    const auto right = either(input.right, keys.right);
    const bool back = left.down && !right.down;
    const bool forward = right.down && !left.down;
    held = back || forward ? held + dt : 0.0f;
    const bool again = held >= firstRepeatSeconds;
    if (again) held -= repeatSeconds;
    if (input.restartPressed) {
        controlSolution({ MakerCommand::ShowSolutionStart });
        controlSolution({ MakerCommand::PlayOrPauseSolution });
    } else if (input.interactPressed || keys.activatePressed) {
        controlSolution({ MakerCommand::PlayOrPauseSolution });
    } else if (left.pressed || input.undoPressed || (again && back)) {
        controlSolution({ MakerCommand::StepSolutionBack });
    } else if (right.pressed || (again && forward)) {
        controlSolution({ MakerCommand::StepSolutionForward });
    }
    playtest_->solution->advance({ board.puzzle, board.session, board.presentation }, input, dt);
}

void MakerController::controlSolution(const MakerPlaytestAction& action)
{
    auto& solution = *playtest_->solution;
    auto& board = playtest_->board;
    const solution::Playback::Board shown { board.puzzle, board.session, board.presentation };
    bool jumped = false;
    switch (action.command) {
    case MakerCommand::PlayOrPauseSolution:
        if (solution.playing()) solution.pause();
        else jumped = solution.play(shown);
        break;
    case MakerCommand::StepSolutionBack: jumped = solution.stepBack(shown); break;
    case MakerCommand::StepSolutionForward: jumped = solution.stepForward(shown); break;
    case MakerCommand::ShowSolutionStart: jumped = solution.show(shown, 0); break;
    case MakerCommand::ShowSolutionEnd: jumped = solution.show(shown, solution.moves().size()); break;
    case MakerCommand::ShowSolutionMove: jumped = solution.show(shown, action.made); break;
    default: return;
    }
    if (jumped) {
        board.particles.reset();
        board.turretFlames.reset();
        board.beams.reset();
    }
    board.solved = solution.made() == solution.moves().size() &&
        rules::isAtUnlockedEnd(board.puzzle, board.session.state());
}

GameplayLoop::UpdateResult MakerController::updatePlaytestGameplay(
    const GameplayLoop::InputFrame& input,
    float dt)
{
    auto& board = playtest_->activeBoard();
    auto& capture = board.solutionCapture;
    if (capture)
        capture->frames.push_back({ .input = input, .elapsedSeconds = dt });
    const auto result = GameplayLoop::update(
        board.puzzle, board.session, board.presentation, input, dt, true);
    if (capture && result.draftSolved) {
        host_.savePlaytestSolution(std::move(*capture));
        capture.reset();
    }
    return result;
}

void MakerController::exitPlaytestBoard()
{
    queueSound(UiSound::Back);
    auto& playtest = *playtest_;
    if (!playtest.puzzle) {
        endPlaytest();
        return;
    }
    playtest.puzzle.reset();
    host_.setAtmosphere(playtest.board.puzzle);
    ui_.cancelPointerInteraction();
}

const OverworldSelectorRuntime* MakerController::currentPlaytestSelector() const
{
    const auto& playtest = *playtest_;
    if (!playtest.overworld || playtest.puzzle ||
        playtest.board.session.readingLectern())
        return nullptr;
    const auto* selector = CampaignSession::selectorForInteraction(
        playtest.board.puzzle, playtest.board.session);
    return selector ? MakerPuzzleProgress::findSelector(
                          playtest.overworld->selectors(), selector->id)
                    : nullptr;
}

const MakerDraftStore::SavedPuzzle* MakerController::playtestTarget(
    const OverworldSelectorRuntime& selector) const
{
    const auto& targets = playtest_->selectorTargets;
    const auto found = targets.find(selector.runtimeId);
    return found == targets.end() ? nullptr : &found->second;
}

std::optional<uint32_t> MakerController::playtestPrerequisite(
    const OverworldSelectorRuntime& selector) const
{
    const auto& playtest = *playtest_;
    return playtest.progress.unsolvedPrerequisite(
        selector,
        playtest.overworld->selectors(),
        [this](const OverworldSelectorRuntime& prerequisite)
            -> std::optional<std::string_view> {
            if (const auto* target = playtestTarget(prerequisite))
                return target->id;
            return std::nullopt;
        });
}

PuzzleSelectorStatus MakerController::playtestSelectorStatus(
    const OverworldSelectorRuntime& selector) const
{
    const auto& playtest = *playtest_;
    const auto* target = playtestTarget(selector);
    if (!target || playtest.invalidPuzzles.contains(target->id) ||
        playtestPrerequisite(selector)) {
        return PuzzleSelectorStatus::Unavailable;
    }
    return playtest.progress.solved(target->id)
        ? PuzzleSelectorStatus::Solved
        : PuzzleSelectorStatus::Playable;
}

bool MakerController::tryEnterPlaytestSelector()
{
    const auto* selector = currentPlaytestSelector();
    if (!selector ||
        playtestSelectorStatus(*selector) == PuzzleSelectorStatus::Unavailable)
        return false;

    auto& playtest = *playtest_;
    const auto& target = *playtestTarget(*selector);
    try {
        auto definition = draftStore_.loadById(target.id);
        auto puzzleBoard = Puzzle::loadFromDefinition(definition, target.name);
        auto& puzzle = playtest.puzzle.emplace();
        puzzle.id = target.id;
        initializePlaytestBoard(puzzle.board, std::move(puzzleBoard), nullptr);
        if (host_.recordsSolutions()) {
            puzzle.board.solutionCapture = solution::SolveToStore{
                .name = target.name, .definition = std::move(definition),
            };
        }
        if (puzzle.board.solved) playtest.progress.recordCompletion(target.id);
    } catch (const std::exception& error) {
        playtest.puzzle.reset();
        playtest.invalidPuzzles.emplace(target.id, error.what());
        queueSound(UiSound::Error);
        return false;
    }
    ui_.cancelPointerInteraction();
    queueSound(UiSound::Confirm);
    return true;
}

std::string_view MakerController::playtestSelectorHint(
    const OverworldSelectorRuntime& selector) const
{
    const auto& playtest = *playtest_;
    if (!selector.draftName && !selector.draftId)
        return tr(MakerText::AttachASavedPuzzleToThis);
    const auto* target = playtestTarget(selector);
    if (!target)
        return trf(
            ui_.frameArena(), MakerText::SavedPuzzleMissing,
            { { "name",
                selector.draftName ? std::string_view(*selector.draftName)
                                   : tr(MakerText::PuzzleSelectorTarget) } });
    if (const auto error = playtest.invalidPuzzles.find(target->id);
        error != playtest.invalidPuzzles.end()) {
        return error->second;
    }
    const auto& selectors = playtest.overworld->selectors();
    if (const auto pending = playtestPrerequisite(selector)) {
        const auto* prerequisite =
            MakerPuzzleProgress::findSelector(selectors, *pending);
        const auto* required =
            prerequisite ? playtestTarget(*prerequisite) : nullptr;
        return required
            ? trf(ui_.frameArena(), MakerText::CompleteToUnlock,
                  { { "required", required->name },
                    { "target", target->name } })
            : tr(MakerText::ThePrerequisiteSelectorNeedsASaved);
    }
    return target->name;
}

void MakerController::drawPlaytestSelectorPrompt(
    UiRect scene,
    Vec2 viewport,
    float userScale)
{
    if (!host_.sceneCamera()) return;
    const auto bounds = host_.primaryPlayerBounds();
    if (!bounds) return;
    const auto device = promptDevice(input_);
    const auto* binding = SelectorPrompt::bindingView(
        input_.bindings(), InputAction::MenuConfirm, device);
    if (!binding) return;
    const auto* icon = InputPromptCatalog {}.glyphForBinding(
        *binding, input_.activeGamepadPresentation());
    const Vec2 playerTop = scene.position +
        scaleUiPosition(
            bounds->position + Vec2 { bounds->size.x * 0.5f, 0.0f },
            viewport,
            scene.size);
    const Vec2 tip { playerTop.x,
                     std::max(
                         playerTop.y - 10.0f * userScale,
                         scene.position.y + 56.0f * userScale) };
    ui_.pushClip(scene);
    if (icon) {
        SelectorPrompt::draw(ui_, tip, *icon, nullptr, userScale);
    } else {
        const auto label = SelectorPrompt::bindingLabel(
            input_.bindings(),
            InputAction::MenuConfirm,
            device,
            ui_.frameArena());
        SelectorPrompt::draw(ui_, tip, label, {}, userScale);
    }
    ui_.popClip();
}

void MakerController::drawPlaytestWorkspace(
    Vec2 viewport,
    float scale,
    const InputRouter::Frame& input,
    float userScale)
{
    const MakerLayout layout =
        MakerView::playtestLayout(viewport, scale, playtest_->solution.has_value());
    const UiRect scene = MakerView::sceneViewport(layout.board, viewport);
    ui_.setSceneViewport(scene);
    if (host_.optionsOpen()) return;
    auto& playtest = *playtest_;
    auto& board = playtest.activeBoard();
    const auto* selector = currentPlaytestSelector();
    MakerPlaytestState state {
        .solved = board.solved,
        .returnLabel = tr(playtest.puzzle ? MakerText::ReturnToOverworld : MakerText::ReturnToMaker),
    };
    if (selector) state.hint = playtestSelectorHint(*selector);
    if (const auto& solution = playtest.solution) {
        state.title = tr(MakerText::Solution);
        state.hint = trf(ui_.frameArena(), MakerText::HowToStepThroughTheSolution,
            { { "control", SelectorPrompt::bindingLabel(input_.bindings(), InputAction::MenuConfirm,
                  promptDevice(input_), ui_.frameArena()) } });
        state.timeline = { .moves = solution->moves(), .made = solution->made(), .playing = solution->playing() };
    }
    const auto action = view_.drawPlaytest(ui_, layout, state);
    if (action.command != MakerCommand::None && action.command != MakerCommand::ReturnToMaker) {
        // A drag along the moves is one gesture.
        if (action.command != MakerCommand::ShowSolutionMove) queueSound(UiSound::Navigate);
        else if (ui_.firstAdjustmentOfGesture()) queueSound(UiSound::Adjust);
        controlSolution(action);
    }
    if (input.toggleMakerPlaytestPressed || action.command == MakerCommand::ReturnToMaker) {
        exitPlaytestBoard();
    } else if (const auto cell = board.session.readingLectern()) {
        host_.drawLectern(board.lecternDialog, board.puzzle, *cell, viewport);
    } else if (
        selector &&
        playtestSelectorStatus(*selector) !=
            PuzzleSelectorStatus::Unavailable) {
        drawPlaytestSelectorPrompt(scene, viewport, userScale);
    } else if (!playtest.solution) {
        ui_.pushClip(scene);
        host_.drawHeroPrompts(board.puzzle, board.session, scene, viewport);
        ui_.popClip();
    }
}

} // namespace sokoban
