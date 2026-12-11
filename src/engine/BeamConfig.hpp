#pragma once

#include "engine/BeamColor.hpp"
#include "engine/Math.hpp"
#include "engine/Tuning.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace sokoban::config {

// A beam of light is drawn by BeamEffectSystem: one glowing ribbon for each
// straight run, and around it the sparks an emitter throws, the motes the
// light carries, the cloud it raises off whatever living thing stands in it
// and the burst where it breaks. See shaders/include/BeamStream.glsl for the
// ribbon itself.

// Height of a beam's axis above the floor of its layer. The emitter's lens
// is modelled at this height (LENS_HEIGHT in tools/make_beam_emitter_model.py):
// change the two together.
inline constexpr float beamElevation = 0.44f;
// From an emitter's centre to the face of its lens, where its beam starts.
inline constexpr float beamEmitterMouthOffset = 0.39f;
// How far short of a blocking unit's centre a beam stops. A rock fills less
// than its cell, and a beam drawn to the cell's edge would end in the air.
inline constexpr float beamBlockerSurfaceOffset = 0.40f;

inline constexpr std::string_view beamGlowTextureName = "ParticleGlow";
inline constexpr std::string_view beamSparkleTextureName = "BeamSparkle";
inline constexpr std::array<std::string_view, 3> beamCloudTextureNames {
    "Smoke01", "Smoke04", "Smoke07",
};

SOKOBAN_TUNING_SECTION(beamTuning, "Beams", "src/engine/BeamConfig.hpp", "beam");

// The ribbon's whole width, in tiles. The glow fills about two thirds of it
// and its pale heart about a sixth.
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamWidth, 1.15f, 0.2f, 1.6f);
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamOpacity, 0.92f, 0.0f, 1.0f);
// Brightness against the scene's exposure. Above one the beam feeds bloom.
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamEmissiveStrength, 1.7f, 0.0f, 12.0f);
// A beam that leaves the board runs on over the sky and fades out.
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamOpenTailLength, 14.0f, 0.0f, 40.0f);
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamOpenTailFade, 9.0f, 0.1f, 40.0f);
// Terrain is drawn as it always is, so inside it the beam is hidden by the
// rock around it. It is drawn again over the rock, this faint, so that its
// path can be followed.
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamInTerrainOpacity, 0.34f, 0.0f, 1.0f);

// Which way a beam is going shows in what runs down it away from the
// emitter: the streaks in the ribbon and the motes around it. This is how
// fast they run, against their usual pace, and how strongly the streaks
// show; nought of either leaves a beam that could be going either way.
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamFlowSpeed, 1.0f, 0.0f, 3.0f);
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamStreakStrength, 1.0f, 0.0f, 2.0f);

// Sparks thrown from an emitter's lens along its beam.
SOKOBAN_TUNABLE_UINT(beamTuning, beamMouthSparks, 24, 0, 64);
// Motes carried along by the light, each with a trail behind it, to a tile
// of beam.
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamMotesPerTile, 2.4f, 0.0f, 12.0f);
// The cloud and glitter around a hero, an enemy or a crystal in the beam.
SOKOBAN_TUNABLE_UINT(beamTuning, beamTouchPuffs, 12, 0, 32);
SOKOBAN_TUNABLE_UINT(beamTuning, beamTouchSparkles, 10, 0, 48);
SOKOBAN_TUNABLE_FLOAT(beamTuning, beamTouchCloudOpacity, 1.0f, 0.0f, 1.0f);
// Sparks where a beam breaks on something, and where a mirror turns it.
SOKOBAN_TUNABLE_UINT(beamTuning, beamImpactSparks, 14, 0, 64);
SOKOBAN_TUNABLE_UINT(beamTuning, beamMirrorSparkles, 6, 0, 32);

// The colour of each beam's light, and of the cloud it raises: deeper and
// turned a little toward blue, as smoke lit from inside is.
[[nodiscard]] constexpr Vec3 beamLightColor(BeamColor color)
{
    switch (color) {
    case BeamColor::Green: return { 0.10f, 1.0f, 0.30f };
    case BeamColor::Orange: return { 1.0f, 0.32f, 0.045f };
    case BeamColor::Pink: return { 1.0f, 0.06f, 1.0f };
    case BeamColor::Blue: return { 0.025f, 0.95f, 1.0f };
    case BeamColor::Yellow: return { 1.0f, 0.92f, 0.025f };
    case BeamColor::Red: return { 1.0f, 0.035f, 0.025f };
    }
    return { 1.0f, 1.0f, 1.0f };
}

[[nodiscard]] constexpr Vec3 beamCloudColor(BeamColor color)
{
    switch (color) {
    case BeamColor::Green: return { 0.22f, 0.95f, 0.80f };
    case BeamColor::Orange: return { 1.0f, 0.43f, 0.14f };
    case BeamColor::Pink: return { 1.0f, 0.22f, 0.94f };
    case BeamColor::Blue: return { 0.16f, 0.83f, 1.0f };
    case BeamColor::Yellow: return { 1.0f, 0.86f, 0.16f };
    case BeamColor::Red: return { 1.0f, 0.16f, 0.12f };
    }
    return { 1.0f, 1.0f, 1.0f };
}

} // namespace sokoban::config
