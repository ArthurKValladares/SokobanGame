#pragma once

#include "engine/BeamEffects.hpp"
#include "engine/EffectMetrics.hpp"
#include "engine/GameplayPresentation.hpp"
#include "engine/GameplaySession.hpp"
#include "engine/GroundGeometry.hpp"
#include "engine/ParticleSystem.hpp"
#include "engine/Puzzle.hpp"
#include "engine/TurretParticleEffect.hpp"
#include "engine/ui/LecternDialog.hpp"

namespace sokoban {

// A board being played and everything that shows it: its simulation, where
// its units are drawn, and what flies and burns around them. The campaign has
// one, the puzzle preview at a selector has one, and so does each board of
// the Maker's Test Play.
struct PlayedBoard {
    Puzzle puzzle;
    GameplaySession session;
    GameplayPresentation presentation;
    GroundGeometryCache groundGeometry;
    ParticleSystem particles;
    TurretFlameSystem turretFlames;
    BeamEffectSystem beams;
    LecternDialog lecternDialog;

    // Once per application frame, paused or not.
    void beginMetricsFrame() noexcept
    {
        particles.beginMetricsFrame();
        turretFlames.beginMetricsFrame();
    }
    [[nodiscard]] EffectMetrics effectMetrics() const
    {
        return combineEffectMetrics(particles.metrics(), turretFlames.metrics());
    }
};

} // namespace sokoban
