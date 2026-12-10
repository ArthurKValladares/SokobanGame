#pragma once

#include "engine/Math.hpp"
#include "engine/render/RenderTypes.hpp"

#include <cstdint>

namespace sokoban {

class PresentationSettings;

// Lights that light: gives a frame a point light for each thing in it that
// glows. A turret's flame, a beam of light, a portal and a closed energy
// gate are found in what the frame already draws, so nothing that builds
// them has to know: the flame volumes, a beam's ribbons, the faces of a
// portal's doorway and the tiles of a gate's energy. Add a glowing thing
// here when it should light.
//
// The lights cast no shadows. A shadowed point light costs a cube of shadow
// maps and takes the ground off its chunks for the frame; these are small
// and many, and are there for colour on what stands near.

// How each kind of glowing thing lights, and how many may.
struct EffectLightSetup {
    uint32_t limit = 0;
    Vec3 flameColor { 1.0f, 1.0f, 1.0f };
    float flameIntensity = 0.0f;
    float flameRange = 1.0f;
    float flameFlicker = 0.0f;
    float portalIntensity = 0.0f;
    float portalRange = 1.0f;
    float gateIntensity = 0.0f;
    float gateRange = 1.0f;
    float beamIntensity = 0.0f;
    float beamRange = 1.0f;
};

// The setup the tunables in EffectLightConfig.hpp describe.
[[nodiscard]] EffectLightSetup effectLightSetup();

// Adds the lights after the ones the frame already has, which a board's
// decorations brought and which are never displaced, and returns how many
// it added. A frame holds RenderFrameData::pointLightCapacity lights; when
// more things glow than there is room for, flames come first, then
// portals, then beams, then gates, and within a kind the brightest in
// view; the second light of a long flame or a long beam comes after all of
// them. A light fades out as
// its place leaves the rectangle the camera frames, so that on a scrolling
// view a light is dark before it is dropped. Nothing is kept from frame to
// frame: with more glowing things than lights, the one that takes a freed
// slot arrives at once.
uint32_t appendEffectLights(RenderFrameData& frame, const EffectLightSetup& setup);

// The same from the session's settings: nothing with the Lighting panel's
// Effect Lights off.
uint32_t appendEffectLights(
    RenderFrameData& frame, const PresentationSettings& settings);

} // namespace sokoban
