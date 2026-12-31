#pragma once

#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/Puzzle.hpp"

#include <optional>
#include <vector>

namespace sokoban {

// Headless per-frame bridge between semantic input, GameplaySession, and its
// presentation state. It emits domain outcomes; Application owns their
// persistence, audio, puzzle-loading, and editor consequences.
class GameplayLoop {
public:
    struct ButtonState {
        bool pressed = false;
        bool down = false;

        bool operator==(const ButtonState&) const = default;
    };

    struct InputFrame {
        ButtonState up;
        ButtonState down;
        ButtonState left;
        ButtonState right;
        bool undoPressed = false;
        bool undoDown = false;
        bool restartPressed = false;
        bool cycleHeroPressed = false;
        // Contextual world interaction. GameplayLoop handles mirror
        // activation; Application handles transitions such as entering a
        // selector.
        bool interactPressed = false;
        bool dismissPressed = false;
        // Engineer's pickup/place action, independent of world activation.
        bool handleGemPressed = false;
        // Held: the hero's steps take less time, time goes faster, or the hero
        // runs while time goes slower. Slow wins over fast.
        bool runDown = false;
        bool fastTimeDown = false;
        bool runSlowTimeDown = false;

        bool operator==(const InputFrame&) const = default;
    };

    struct UpdateResult {
        struct TurretShotPresentation {
            rules::TurretShot shot;
            // Time from this update to the gameplay impact. The particle
            // effect starts early enough for its fast trace to arrive then.
            float impactDelaySeconds = 0.0f;
        };

        bool stateCommitted = false;
        bool puzzleSolved = false;
        bool draftSolved = false;
        bool mirrorActivated = false;
        bool witchSwapped = false;
        bool activeHeroChanged = false;
        std::vector<GridPosition3> mirrorSwapDestinations;
        std::vector<GridPosition3> witchSwapDestinations;
        std::vector<GridPosition3> crystalPuffs;
        std::vector<TurretShotPresentation> turretShots;
        std::vector<GameplaySoundEvent> sounds;
        // Dust and the like that became due this update: the cues of the
        // actions in flight, and the bumps of heroes that walked into
        // something. Application turns them into particles.
        std::vector<GameplayFeedbackCue> feedback;
    };

    [[nodiscard]] static UpdateResult update(
        const Puzzle& puzzle,
        GameplaySession& session,
        GameplayPresentation& presentation,
        const InputFrame& input,
        float dt,
        bool playingDraft);

    // How much of a second passes in the simulation while one goes by.
    [[nodiscard]] static float timeScale(const InputFrame& input);

    [[nodiscard]] static std::optional<MoveDirection> pressedVertical(
        const InputFrame& input);
    [[nodiscard]] static std::optional<MoveDirection> pressedHorizontal(
        const InputFrame& input);
    [[nodiscard]] static std::optional<MoveDirection> heldVertical(
        const InputFrame& input);
    [[nodiscard]] static std::optional<MoveDirection> heldHorizontal(
        const InputFrame& input);

private:
    // What a win does to the time that is left. GoOn does not ask whether there is one.
    enum class After { StopAtWin, NoteWin, GoOn };
    [[nodiscard]] static bool wins(const Puzzle& puzzle, GameplaySession& session);
    [[nodiscard]] static UpdateResult advance(
        const Puzzle& puzzle,
        GameplaySession& session,
        GameplayPresentation& presentation,
        const InputFrame& input,
        float dt,
        After after);
};

} // namespace sokoban
