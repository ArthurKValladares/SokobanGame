#include "engine/ApplicationDebugUi.hpp"

#include "engine/AudioConfig.hpp"
#include "engine/AudioSystem.hpp"

#include "engine/GameplayConfig.hpp"
#include "engine/Log.hpp"
#include "engine/Rules.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/WaterConfig.hpp"

#if SOKOBAN_ENABLE_DEBUG_UI
#include "engine/DebugUiColors.hpp"
#include <imgui.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>

namespace sokoban {
namespace {

#if SOKOBAN_ENABLE_DEBUG_UI
void drawSunDirectionPreview(Vec3 direction, float tiltDegrees)
{
    constexpr ImVec2 previewSize { 240.0f, 116.0f };
    ImGui::InvisibleButton("sun_direction_preview", previewSize);

    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImU32 background = ImGui::GetColorU32(ImGuiCol_FrameBg);
    const ImU32 border = ImGui::GetColorU32(ImGuiCol_Border);
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 sun =
        ImGui::GetColorU32(ImVec4 { 1.0f, 0.88f, 0.25f, 1.0f });

    drawList->AddRectFilled(min, max, background, 4.0f);
    drawList->AddRect(min, max, border, 4.0f);

    const float radius = 34.0f;
    const ImVec2 topCenter { min.x + 62.0f, min.y + 66.0f };
    const ImVec2 sideCenter { min.x + 178.0f, min.y + 66.0f };
    drawList->AddText(
        ImVec2 { topCenter.x - 16.0f, min.y + 10.0f }, text, "XY");
    drawList->AddCircle(topCenter, radius, border, 48, 1.5f);
    drawList->AddLine(
        ImVec2 { topCenter.x - radius, topCenter.y },
        ImVec2 { topCenter.x + radius, topCenter.y },
        muted);
    drawList->AddLine(
        ImVec2 { topCenter.x, topCenter.y - radius },
        ImVec2 { topCenter.x, topCenter.y + radius },
        muted);
    const ImVec2 topEnd {
        topCenter.x + direction.x * radius,
        topCenter.y + direction.y * radius,
    };
    drawList->AddLine(topCenter, topEnd, sun, 2.0f);
    drawList->AddCircleFilled(topEnd, 4.0f, sun);

    drawList->AddText(
        ImVec2 { sideCenter.x - 16.0f, min.y + 10.0f }, text, "Side");
    drawList->AddCircle(sideCenter, radius, border, 48, 1.5f);
    drawList->AddLine(
        ImVec2 { sideCenter.x - radius, sideCenter.y },
        ImVec2 { sideCenter.x + radius, sideCenter.y },
        muted);
    drawList->AddLine(
        ImVec2 { sideCenter.x, sideCenter.y - radius },
        ImVec2 { sideCenter.x, sideCenter.y + radius },
        muted);

    const float signedHorizontalLength =
        std::sin(tiltDegrees * pi / 180.0f);
    const ImVec2 sideEnd {
        sideCenter.x + signedHorizontalLength * radius,
        sideCenter.y - direction.z * radius,
    };
    drawList->AddLine(sideCenter, sideEnd, sun, 2.0f);
    drawList->AddCircleFilled(sideEnd, 4.0f, sun);
}

// The board's grid overlay: whether it is drawn, and how.
//
// Lifted out of ApplicationDebugUi::draw, which was 854 lines - seven
// independent panels and a preamble, sharing nothing but `context`. The
// CollapsingHeader call stays inside the function so the panel keeps its own
// open/closed state and draw() keeps its exact call order.
void drawTileGridSection(const ApplicationDebugUi::Context& context)
{
    PresentationSettings& settings = context.settings;
if (ImGui::CollapsingHeader("Tile Grid")) {
    float gridColor[3] {
        settings.grid.color.x,
        settings.grid.color.y,
        settings.grid.color.z,
    };
    if (ImGui::ColorEdit3("Grid Color", gridColor)) {
        settings.grid.color.x = gridColor[0];
        settings.grid.color.y = gridColor[1];
        settings.grid.color.z = gridColor[2];
    }
    ImGui::DragFloat(
        "Grid Alpha",
        &settings.grid.color.w,
        0.01f,
        0.0f,
        1.0f,
        "%.2f");
    ImGui::DragFloat(
        "Grid Width",
        &settings.grid.lineWidth,
        0.05f,
        config::minimumTileGridLineWidth,
        config::maximumTileGridLineWidth,
        "%.2f px");
    ImGui::Checkbox("Ground Seams", &settings.grid.seams);
    ImGui::TextDisabled(
        "Painted ground draws the grid as the joints between flagstones.\n"
        "A grid with no alpha or no width still hides them.\n"
        "Width, wobble and color: Tuning > Ground seams.");
}
}

// Per-tile-type sizes and the surface-entity footprint.
//
// Lifted out of ApplicationDebugUi::draw, which was 854 lines - seven
// independent panels and a preamble, sharing nothing but `context`. The
// CollapsingHeader call stays inside the function so the panel keeps its own
// open/closed state and draw() keeps its exact call order.
void drawTileGeometrySection(const ApplicationDebugUi::Context& context)
{
    PresentationSettings& settings = context.settings;
if (ImGui::CollapsingHeader("Tile Geometry")) {
    ImGui::Checkbox("Process Legacy Ground Geometry", &settings.geometry.processGroundGeometry);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Remove shared sides from legacy ground models. "
            "Native ground and cliff modules always select their authored shapes automatically.");
    }
    ImGui::BeginDisabled(!settings.geometry.processGroundGeometry);
    ImGui::Checkbox("Smooth Legacy Ground Rim", &settings.geometry.smoothGroundRim);
    ImGui::Checkbox("Legacy Ground Chunks", &settings.geometry.groundChunks);
    if (settings.geometry.groundChunks) {
        ImGui::Checkbox("Meshoptimizer", &settings.geometry.groundChunkMeshoptimizer);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Shape exposed ground edges into uneven rock facets. Width and depth are nominal. "
            "Waits for validated ground meshes and falls back to flat tops if the draw budget is full.");
    }
    if (settings.geometry.smoothGroundRim) {
        ImGui::SliderFloat("Rim Width", &settings.geometry.groundRimWidth, 0.02f, 0.25f, "%.2f tiles");
        ImGui::SliderFloat("Rim Depth", &settings.geometry.groundRimDepth, 0.01f, 0.20f, "%.2f tiles");
    }
    ImGui::EndDisabled();
    float stepDurationSeconds =
        context.gameplaySession.stepDurationSeconds();
    ImGui::DragFloat(
        "Step Duration",
        &stepDurationSeconds,
        0.005f,
        config::minimumStepDurationSeconds,
        config::maximumStepDurationSeconds,
        "%.3f s");
    context.gameplaySession.setStepDurationSeconds(
        std::clamp(
            stepDurationSeconds,
            config::minimumStepDurationSeconds,
            config::maximumStepDurationSeconds));

    if (ImGui::TreeNode("Step Rates (tiles/step)")) {
        rules::StepRates stepRates =
            context.gameplaySession.stepRates();
        ImGui::SliderInt("Player", &stepRates.playerMove, 0, 5);
        ImGui::SliderInt("Slide", &stepRates.slide, 0, 5);
        ImGui::SliderInt("Conveyor", &stepRates.conveyor, 0, 5);
        ImGui::SliderInt("Robot", &stepRates.robot, 0, 5);
        context.gameplaySession.setStepRates(stepRates);
        ImGui::TextDisabled("Movement rates by source; default 1.");
        ImGui::TreePop();
    }

    ImGui::DragFloat(
        "Surface Entity Height",
        &settings.geometry.surfaceEntityHeight,
        0.005f,
        config::minimumSurfaceEntityHeight,
        config::maximumSurfaceEntityHeight,
        "%.3f");
    ImGui::DragFloat(
        "Surface Entity Width / Depth",
        &settings.geometry.surfaceEntityWidthDepth,
        0.01f,
        config::minimumSurfaceEntityWidthDepth,
        config::maximumSurfaceEntityWidthDepth,
        "%.2f");
    ImGui::TextDisabled("End and pressure plate geometry");

}
}

// Water surface, ripples, shoreline and the flow field.
//
// Lifted out of ApplicationDebugUi::draw, which was 854 lines - seven
// independent panels and a preamble, sharing nothing but `context`. The
// CollapsingHeader call stays inside the function so the panel keeps its own
// open/closed state and draw() keeps its exact call order.
void drawWaterSection(const ApplicationDebugUi::Context& context)
{
    PresentationSettings& settings = context.settings;
if (ImGui::CollapsingHeader("Water")) {
    auto& water = settings.water;
    if (ImGui::Button("Reset Water Defaults")) {
        water = RenderFrameData::defaultWaterRendering();
    }
    ImGui::TextDisabled(
        "Live renderer tuning; reset restores WaterConfig defaults.");

    if (ImGui::TreeNodeEx(
            "Optics", ImGuiTreeNodeFlags_DefaultOpen)) {
        float surfaceColor[4] {
            water.surfaceColor.x,
            water.surfaceColor.y,
            water.surfaceColor.z,
            water.surfaceColor.w,
        };
        if (ImGui::ColorEdit4("Surface Color", surfaceColor)) {
            water.surfaceColor = {
                surfaceColor[0],
                surfaceColor[1],
                surfaceColor[2],
                surfaceColor[3],
            };
        }
        ImGui::SliderFloat("Depth Fade", &water.depthFade, 0.0f, 1.0f, "%.2f");
        ImGui::DragFloat(
            "Refraction Strength",
            &water.refractionStrength,
            0.0001f,
            config::minimumWaterRefractionStrength,
            config::maximumWaterRefractionStrength,
            "%.4f");
        ImGui::SliderFloat(
            "Reflection Strength",
            &water.reflectionStrength,
            config::minimumWaterReflectionStrength,
            config::maximumWaterReflectionStrength,
            "%.2f");
        ImGui::DragFloat(
            "Reflection Distance",
            &water.reflectionMaxDistance,
            0.1f,
            config::minimumWaterReflectionMaxDistance,
            config::maximumWaterReflectionMaxDistance,
            "%.1f");
        ImGui::SliderFloat(
            "Underwater Caustics",
            &water.underwaterCausticStrength,
            0.0f,
            1.0f,
            "%.2f");
        ImGui::Checkbox(
            "Caustics Only (Hide Water)",
            &water.visualizeCausticsOnly);
        ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx(
            "Ripples", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::DragFloat(
            "Spatial Frequency",
            &water.rippleSpatialFrequency,
            0.02f,
            config::minimumWaterRippleSpatialFrequency,
            config::maximumWaterRippleSpatialFrequency,
            "%.2f");
        ImGui::DragFloat(
            "Animation Speed",
            &water.rippleSpeed,
            0.02f,
            config::minimumWaterRippleSpeed,
            config::maximumWaterRippleSpeed,
            "%.2f");
        ImGui::SliderFloat(
            "Primary Opacity",
            &water.primaryRippleOpacity,
            0.0f,
            1.0f,
            "%.2f");
        ImGui::SliderFloat(
            "Secondary Opacity",
            &water.secondaryRippleOpacity,
            0.0f,
            1.0f,
            "%.2f");
        ImGui::DragFloat(
            "Crest Half Width",
            &water.rippleCrestHalfWidth,
            0.001f,
            config::minimumWaterRippleWidth,
            config::maximumWaterRippleWidth,
            "%.3f");
        ImGui::DragFloat(
            "Halo Width",
            &water.rippleHaloWidth,
            0.001f,
            config::minimumWaterRippleWidth,
            config::maximumWaterRippleWidth,
            "%.3f");
        ImGui::SliderFloat(
            "Halo Strength",
            &water.rippleHaloStrength,
            0.0f,
            1.0f,
            "%.2f");
        ImGui::SliderFloat(
            "Crest Strength",
            &water.rippleCrestStrength,
            0.0f,
            1.0f,
            "%.2f");
        ImGui::DragFloat(
            "Secondary Width Scale",
            &water.secondaryRippleThicknessScale,
            0.01f,
            config::minimumWaterSecondaryRippleThicknessScale,
            config::maximumWaterSecondaryRippleThicknessScale,
            "%.2f");
        ImGui::TreePop();
    }

    if (ImGui::TreeNode("Shoreline")) {
        ImGui::SliderFloat(
            "Primary Foam Opacity",
            &water.primaryShorelineOpacity,
            0.0f,
            1.0f,
            "%.2f");
        ImGui::SliderFloat(
            "Secondary Foam Opacity",
            &water.secondaryShorelineOpacity,
            0.0f,
            1.0f,
            "%.2f");
        ImGui::TreePop();
    }
}
}

// Mixer levels and the device the audio system opened.
//
// Lifted out of ApplicationDebugUi::draw, which was 854 lines - seven
// independent panels and a preamble, sharing nothing but `context`. The
// CollapsingHeader call stays inside the function so the panel keeps its own
// open/closed state and draw() keeps its exact call order.
void drawAudioSection(const ApplicationDebugUi::Context& context)
{
if (ImGui::CollapsingHeader("Audio")) {
    PlayerProfile::AudioSettings audioSettings = context.audioSettings;
    bool settingsChanged = false;
    bool settingsCommitted = false;
    settingsChanged = ImGui::SliderFloat(
        "Master Volume",
        &audioSettings.masterVolume,
        config::minimumVolume,
        config::maximumVolume,
        "%.2f");
    settingsCommitted = ImGui::IsItemDeactivatedAfterEdit();
    settingsChanged = ImGui::SliderFloat(
        "Music Volume",
        &audioSettings.musicVolume,
        config::minimumVolume,
        config::maximumVolume,
        "%.2f") ||
        settingsChanged;
    settingsCommitted = ImGui::IsItemDeactivatedAfterEdit() || settingsCommitted;
    settingsChanged = ImGui::SliderFloat(
        "Sound Volume",
        &audioSettings.soundVolume,
        config::minimumVolume,
        config::maximumVolume,
        "%.2f") ||
        settingsChanged;
    settingsCommitted = ImGui::IsItemDeactivatedAfterEdit() || settingsCommitted;
    if ((settingsChanged || settingsCommitted) && context.updateAudioSettings) {
        context.updateAudioSettings(audioSettings, settingsCommitted);
    }
    float footstepInterval = context.audio.footstepIntervalSeconds();
    if (ImGui::DragFloat(
            "Fallback Footstep Interval",
            &footstepInterval,
            0.005f,
            config::minimumFootstepIntervalSeconds,
            config::maximumFootstepIntervalSeconds,
            "%.3f s")) {
        context.audio.setFootstepIntervalSeconds(footstepInterval);
    }
    ImGui::TextDisabled("Footsteps follow foot contacts; stones scrape only on ground.");
    if (!context.audio.available()) {
        ImGui::TextColored(debugUiColors::warning(), "Audio unavailable (no output device).");
    }
}
}

// Tonemapping curve and exposure.
//
// Lifted out of ApplicationDebugUi::draw, which was 854 lines - seven
// independent panels and a preamble, sharing nothing but `context`. The
// CollapsingHeader call stays inside the function so the panel keeps its own
// open/closed state and draw() keeps its exact call order.
void drawOutputSection(const ApplicationDebugUi::Context& context)
{
    PresentationSettings& settings = context.settings;
if (ImGui::CollapsingHeader("Output")) {
    ImGui::Text(
        "Exposure: %+.2f EV (player setting)",
        settings.outputTransform.exposureEv);
    int curve = static_cast<int>(settings.outputTransform.curve);
    if (ImGui::Combo(
            "Tonemap Curve",
            &curve,
            "Straight Clamp\0Khronos PBR Neutral\0")) {
        settings.outputTransform.curve =
            static_cast<TonemapCurve>(curve);
    }
    ImGui::TextDisabled(
        "Clamp is a Debug A/B reference; PBR Neutral is the default.");
}
}

// Sun, ambient, shadows and ambient occlusion.
//
// Lifted out of ApplicationDebugUi::draw, which was 854 lines - seven
// independent panels and a preamble, sharing nothing but `context`. The
// CollapsingHeader call stays inside the function so the panel keeps its own
// open/closed state and draw() keeps its exact call order.
void drawLightingSection(const ApplicationDebugUi::Context& context)
{
    PresentationSettings& settings = context.settings;
if (ImGui::CollapsingHeader("Lighting")) {
    auto& lighting = settings.lighting;
    ImGui::DragFloat(
        "Sun Azimuth",
        &lighting.sunAzimuthDegrees,
        0.5f,
        config::minimumSunAzimuthDegrees,
        config::maximumSunAzimuthDegrees,
        "%.1f deg");
    ImGui::DragFloat(
        "Sun Tilt",
        &lighting.sunTiltDegrees,
        0.5f,
        config::minimumSunTiltDegrees,
        config::maximumSunTiltDegrees,
        "%.1f deg");

    const Vec3 sunDirection = settings.sunDirection();
    ImGui::Text(
        "Unit Vector %.2f, %.2f, %.2f",
        sunDirection.x,
        sunDirection.y,
        sunDirection.z);
    drawSunDirectionPreview(sunDirection, lighting.sunTiltDegrees);

    float sunColor[3] {
        lighting.sunColor.x,
        lighting.sunColor.y,
        lighting.sunColor.z,
    };
    if (ImGui::ColorEdit3("Sun Color", sunColor)) {
        lighting.sunColor = {
            sunColor[0],
            sunColor[1],
            sunColor[2],
        };
    }
    ImGui::DragFloat(
        "Sun Intensity",
        &lighting.sunIntensity,
        0.02f,
        0.0f,
        config::maximumSunIntensity,
        "%.2f");

    float ambientColor[3] {
        lighting.ambientColor.x,
        lighting.ambientColor.y,
        lighting.ambientColor.z,
    };
    if (ImGui::ColorEdit3("Ambient Color", ambientColor)) {
        lighting.ambientColor = {
            ambientColor[0],
            ambientColor[1],
            ambientColor[2],
        };
    }
    ImGui::DragFloat(
        "Ambient Intensity",
        &lighting.ambientIntensity,
        0.01f,
        0.0f,
        config::maximumAmbientLightIntensity,
        "%.2f");
    ImGui::DragFloat(
        "Specular Strength",
        &lighting.specularStrength,
        0.01f,
        0.0f,
        config::maximumSpecularStrength,
        "%.2f");
    ImGui::DragFloat(
        "Model Shadow Receive",
        &lighting.modelShadowReceive,
        0.01f,
        0.0f,
        config::maximumModelShadowReceive,
        "%.2f");
    ImGui::TextDisabled(
        "Lower model shadow receive reduces harsh self-shadowing.");

    ImGui::SliderFloat(
        "Diffuse Softness", &lighting.stylization.diffuseSoftness,
        0.0f, 1.0f, "%.2f");
    ImGui::TextDisabled("Softens the transition from light to shade.");
    ImGui::SliderFloat(
        "Normal Detail", &lighting.stylization.normalDetail,
        0.0f, 1.0f, "%.2f");
    ImGui::TextDisabled("Lower values smooth texture surface detail.");
    ImGui::SliderFloat(
        "Roughness Floor", &lighting.stylization.roughnessFloor,
        0.0f, 1.0f, "%.2f");
    ImGui::TextDisabled("Raises minimum roughness for broader highlights.");

    ImGui::Checkbox(
        "Ambient Occlusion",
        &lighting.ambientOcclusionEnabled);
    ImGui::BeginDisabled(!lighting.ambientOcclusionEnabled);
    ImGui::DragFloat(
        "AO Strength",
        &lighting.ambientOcclusionStrength,
        0.01f,
        0.0f,
        config::maximumAmbientOcclusionStrength,
        "%.2f");
    // Two views, not one. The occlusion buffer was always inspectable;
    // the ambient mask is the channel V7's first half added to the scene
    // target's alpha, and it is invisible in the finished image.
    using AmbientOcclusionDebug =
        RenderFrameData::Lighting::AmbientOcclusion::Debug;
    int debugView = static_cast<int>(lighting.ambientOcclusionDebug);
    if (ImGui::Combo(
            "SSAO Debug View",
            &debugView,
            "Off\0Occlusion\0Ambient Mask\0")) {
        lighting.ambientOcclusionDebug =
            static_cast<AmbientOcclusionDebug>(debugView);
    }
    ImGui::EndDisabled();

    ImGui::SeparatorText("Volumetric Atmosphere");
    ImGui::Checkbox("Atmosphere", &lighting.atmosphereEnabled);
    ImGui::BeginDisabled(!lighting.atmosphereEnabled);
    float atmosphereColor[3] {
        lighting.atmosphereColor.x,
        lighting.atmosphereColor.y,
        lighting.atmosphereColor.z,
    };
    if (ImGui::ColorEdit3("Atmosphere Color", atmosphereColor)) {
        lighting.atmosphereColor = {
            atmosphereColor[0],
            atmosphereColor[1],
            atmosphereColor[2],
        };
    }
    ImGui::DragFloat(
        "Atmosphere Density",
        &lighting.atmosphereDensity,
        0.001f,
        0.0f,
        config::maximumAtmosphereDensity,
        "%.3f");
    ImGui::DragFloat(
        "Height Falloff",
        &lighting.atmosphereHeightFalloff,
        0.01f,
        0.0f,
        config::maximumAtmosphereHeightFalloff,
        "%.2f");
    ImGui::DragFloat(
        "Fog Base Height",
        &lighting.atmosphereBaseHeight,
        0.05f,
        config::minimumAtmosphereBaseHeight,
        config::maximumAtmosphereBaseHeight,
        "%.2f");
    ImGui::DragFloat(
        "Fog Distance",
        &lighting.atmosphereMaxDistance,
        0.25f,
        config::minimumAtmosphereMaxDistance,
        config::maximumAtmosphereMaxDistance,
        "%.1f");
    ImGui::DragFloat(
        "Scattering Strength",
        &lighting.atmosphereScatteringStrength,
        0.01f,
        0.0f,
        config::maximumAtmosphereScatteringStrength,
        "%.2f");
    ImGui::DragFloat(
        "Scattering Anisotropy",
        &lighting.atmosphereAnisotropy,
        0.01f,
        config::minimumAtmosphereAnisotropy,
        config::maximumAtmosphereAnisotropy,
        "%.2f");
    ImGui::TextDisabled(
        "%u depth samples; sun and point lights use existing shadow maps.",
        config::atmosphereSampleCount);
    ImGui::EndDisabled();
    // Independent of the atmosphere above: a second medium under the puzzle.
    ImGui::Checkbox("Island Mist", &lighting.islandMistEnabled);
    ImGui::TextDisabled(
        "Mist below and around the board, where the sun draws shafts.\n"
        "Color, density and extent: Tuning > Island mist.");
    ImGui::Checkbox("Background Islands", &lighting.backgroundIslandsEnabled);
    ImGui::TextDisabled(
        "Islands far below the board, with mist round them and drifting rocks.\n"
        "Density, haze and mist: Tuning > Background islands.");
    ImGui::Checkbox("Cloud Light", &lighting.cloudLightEnabled);
    ImGui::TextDisabled(
        "Drifting gaps in the sun: pools on the ground, shafts in the mist.\n"
        "Strength, size and drift: Tuning > Cloud light.");
    ImGui::Checkbox("Ambient Motes", &lighting.ambientMotesEnabled);
    ImGui::TextDisabled(
        "Dust in the air that glints where the sun reaches it.\n"
        "Number, size and drift: Tuning > Ambient motes.");
    ImGui::Checkbox("Wind", &lighting.windEnabled);
    ImGui::TextDisabled(
        "Gusts that sway the grass and moss of the tile decorations.\n"
        "Strength and gusts: Tuning > Wind.");
    ImGui::Checkbox("Effect Lights", &lighting.effectLightsEnabled);
    ImGui::TextDisabled(
        "Flames, portals and energy gates light what stands near them.\n"
        "Brightness, reach and how many: Tuning > Effect lights.");
    ImGui::Checkbox("Island Shadow", &lighting.islandShadowEnabled);
    ImGui::TextDisabled(
        "The island's shadow on the clouds under it, down-sun of the board.\n"
        "Strength, softness and how far it stands off: Tuning > Island shadow.");

    ImGui::Checkbox("Shadows", &lighting.shadowsEnabled);
    ImGui::BeginDisabled(!lighting.shadowsEnabled);
    ImGui::DragFloat(
        "Shadow Opacity",
        &lighting.shadowOpacity,
        0.01f,
        0.0f,
        config::maximumShadowOpacity,
        "%.2f");
    ImGui::DragFloat(
        "Shadow Bias",
        &lighting.shadowBias,
        0.0005f,
        0.0f,
        config::maximumShadowBias,
        "%.4f");
    ImGui::EndDisabled();
}
}

// Everything the renderer counted this frame, and the GPU phase timings.
//
// Lifted out of ApplicationDebugUi::draw, which was 854 lines - seven
// independent panels and a preamble, sharing nothing but `context`. The
// CollapsingHeader call stays inside the function so the panel keeps its own
// open/closed state and draw() keeps its exact call order.
// Every phase timing the renderer reports, CPU and GPU, in the order they
// happen. Forty lines of showPhase() calls that say nothing except which
// timings exist - which is exactly why they are their own function now.
void drawPhaseTimings(const RenderStats& renderStats)
{
    const auto showPhase = [](const char* label,
                               const RenderPhaseTiming& timing) {
        if (!timing.available) {
            ImGui::Text("%s timing pending", label);
            return;
        }
        ImGui::Text(
            "%s %.3f ms avg (p95 %.3f, max %.3f; %u samples)",
            label,
            timing.averageMilliseconds,
            timing.p95Milliseconds,
            timing.maximumMilliseconds,
            timing.samples);
    };
    showPhase("Asset scheduling", renderStats.assetSchedulingTiming);
    showPhase("Frame-fence wait", renderStats.frameFenceWaitTiming);
    showPhase("Asset maintenance", renderStats.assetMaintenanceTiming);
    showPhase("Image acquisition", renderStats.imageAcquisitionTiming);
    showPhase("Command recording", renderStats.commandRecordingTiming);
    showPhase("Submit/present", renderStats.submitPresentTiming);
    showPhase("  Recorder setup", renderStats.recorderSetupTiming);
    showPhase(
        "  Game command recording",
        renderStats.gameCommandRecordingTiming);
    showPhase(
        "    Shadow command recording",
        renderStats.shadowCommandRecordingTiming);
    showPhase(
        "    Scene command recording",
        renderStats.sceneCommandRecordingTiming);
    showPhase(
        "  SSAO command recording",
        renderStats.ssaoCommandRecordingTiming);
    showPhase(
        "  Atmosphere command recording",
        renderStats.atmosphereCommandRecordingTiming);
    showPhase(
        "  Preview command recording",
        renderStats.previewCommandRecordingTiming);
    showPhase(
        "  Output/UI command recording",
        renderStats.outputCommandRecordingTiming);
    showPhase(
        "Asset publication events",
        renderStats.assetPublicationEventTiming);
    showPhase("GPU shadows", renderStats.gpuShadowTiming);
    showPhase("GPU scene color/depth", renderStats.gpuSceneTiming);
    showPhase("  GPU scene raster/resolve", renderStats.gpuSceneRasterTiming);
    showPhase("    GPU scene surfaces", renderStats.gpuSceneFacesTiming);
    showPhase("    GPU scene models", renderStats.gpuSceneModelsTiming);
    showPhase(
        "  GPU scene depth publish", renderStats.gpuSceneDepthPublishTiming);
    showPhase("  GPU scene translucency", renderStats.gpuSceneTranslucencyTiming);
    showPhase(
        "  GPU mirror continuation",
        renderStats.gpuSceneMirrorContinuationTiming);
    showPhase("GPU SSAO", renderStats.gpuSsaoTiming);
    showPhase("  GPU SSAO scene snapshot", renderStats.gpuSsaoSnapshotTiming);
    showPhase("  GPU SSAO occlusion", renderStats.gpuSsaoOcclusionTiming);
    showPhase("  GPU SSAO composite", renderStats.gpuSsaoCompositeTiming);
    showPhase("GPU volumetric atmosphere", renderStats.gpuAtmosphereTiming);
    showPhase(
        "  GPU global atmosphere",
        renderStats.gpuAtmosphereGlobalTiming);
    showPhase(
        "    GPU ray integration",
        renderStats.gpuAtmosphereGlobalIntegrationTiming);
    showPhase(
        "    GPU depth-aware composite",
        renderStats.gpuAtmosphereGlobalCompositeTiming);
    showPhase(
        "  GPU bounded fog volumes",
        renderStats.gpuAtmosphereVolumesTiming);
    showPhase("GPU output/UI", renderStats.gpuOutputTiming);
}

// Assets: publications, uploads in flight, residency against its budget, the
// eviction ladder's counters, and the mip-residency summary.
void drawAssetResidencyStats(
    const RenderStats& renderStats,
    const VulkanModelResources::LoadingStats& assetStats)
{
    ImGui::Text(
        "Models %u/%u loaded, %u pending",
        assetStats.loadedModels,
        assetStats.totalModels,
        assetStats.pendingModels);
    ImGui::Text(
        "Textures %u/%u loaded, %u pending",
        assetStats.loadedTextures,
        assetStats.totalTextures,
        assetStats.pendingTextures);
    ImGui::Text(
        "GPU texture uploads %u in flight, %llu submitted, %llu retired",
        assetStats.uploadingTextures,
        static_cast<unsigned long long>(
            assetStats.textureUploadSubmissions),
        static_cast<unsigned long long>(
            assetStats.textureUploadCompletions));
    ImGui::Text(
        "Animations %u/%u loaded, %u pending",
        assetStats.loadedAnimations,
        assetStats.totalAnimations,
        assetStats.pendingAnimations);
    ImGui::Text(
        "Streaming %u requested, %u ready, %u queued, %u CPU jobs",
        assetStats.requestedAssets,
        assetStats.readyRequestedAssets,
        assetStats.queuedAssets,
        assetStats.activeCpuJobs);
    ImGui::Text(
        "Visible frame %u requested, %u pending; %llu uploads postponed "
        "by a full staging ring",
        assetStats.visibleRequestedAssets,
        assetStats.visiblePendingAssets,
        static_cast<unsigned long long>(assetStats.uploadRingDeferrals));
    ImGui::Text(
        "Prepared payload %.1f MiB + %.1f MiB decoding / %.1f MiB; "
        "%llu budget deferrals, %llu oversized starts",
        static_cast<double>(assetStats.preparedAssetBytes) /
            (1024.0 * 1024.0),
        static_cast<double>(assetStats.activeDecodeReservationBytes) /
            (1024.0 * 1024.0),
        static_cast<double>(assetStats.preparedAssetBudgetBytes) /
            (1024.0 * 1024.0),
        static_cast<unsigned long long>(
            assetStats.preparedBudgetDeferrals),
        static_cast<unsigned long long>(assetStats.oversizedAssetStarts));
    ImGui::Text(
        "Skinned packing %llu passes / %llu allocations; %.1f MiB "
        "temporary total (%.1f MiB peak), %.1f MiB uploaded",
        static_cast<unsigned long long>(assetStats.skinnedPackingPasses),
        static_cast<unsigned long long>(assetStats.skinnedPackingAllocations),
        static_cast<double>(assetStats.skinnedPackingTemporaryBytes) /
            (1024.0 * 1024.0),
        static_cast<double>(assetStats.skinnedPackingPeakBytes) /
            (1024.0 * 1024.0),
        static_cast<double>(assetStats.skinnedUploadBytes) /
            (1024.0 * 1024.0));
    const auto showAssetStages = [](const char* label,
                                     const VulkanModelResources::AssetStageStats& stages) {
        ImGui::Text(
            "%s stages: %u queued (%.1f MiB source), "
            "%u decoding (%.1f MiB source), %u CPU-ready (%.1f MiB), "
            "%u uploading (%.1f MiB), %u resident (%.1f MiB), %u failed",
            label,
            stages.queued,
            static_cast<double>(stages.queuedSourceBytes) /
                (1024.0 * 1024.0),
            stages.decoding,
            static_cast<double>(stages.decodingSourceBytes) /
                (1024.0 * 1024.0),
            stages.cpuReady,
            static_cast<double>(stages.cpuReadyBytes) / (1024.0 * 1024.0),
            stages.uploading,
            static_cast<double>(stages.uploadInFlightBytes) /
                (1024.0 * 1024.0),
            stages.resident,
            static_cast<double>(stages.residentBytes) / (1024.0 * 1024.0),
            stages.failed);
        if (stages.residencyDeferrals != 0) {
            ImGui::Text(
                "  %llu residency deferrals; %u active, %.1f ms total",
                static_cast<unsigned long long>(stages.residencyDeferrals),
                stages.residencyDeferredAssets,
                static_cast<double>(stages.residencyDeferredMicroseconds) /
                    1000.0);
        }
    };
    showAssetStages("Model", assetStats.modelStages);
    showAssetStages("Texture", assetStats.textureStages);
    showAssetStages("Animation", assetStats.animationStages);
    ImGui::Text(
        "Transient asset payload %.1f MiB, peak %.1f MiB",
        static_cast<double>(assetStats.transientAssetBytes) /
            (1024.0 * 1024.0),
        static_cast<double>(assetStats.transientAssetPeakBytes) /
            (1024.0 * 1024.0));
    ImGui::Text(
        "Cancelled stale prefetches %llu",
        static_cast<unsigned long long>(
            assetStats.cancelledPrefetches));
    ImGui::Text(
        "Asset residency %.1f / %.1f MiB meshes (peak %.1f), %.1f / %.1f MiB textures (peak %.1f)",
        static_cast<double>(assetStats.modelResidencyBytes) / (1024.0 * 1024.0),
        static_cast<double>(assetStats.modelResidencyBudgetBytes) / (1024.0 * 1024.0),
        static_cast<double>(assetStats.modelResidencyPeakBytes) / (1024.0 * 1024.0),
        static_cast<double>(assetStats.textureResidencyBytes) / (1024.0 * 1024.0),
        static_cast<double>(assetStats.textureResidencyBudgetBytes) / (1024.0 * 1024.0),
        static_cast<double>(assetStats.textureResidencyPeakBytes) / (1024.0 * 1024.0));
    ImGui::Text(
        "Residency evictions %llu, capacity blocks %llu"
        " (%llu oversized, %llu no mip tail, %llu nothing evictable)%s",
        static_cast<unsigned long long>(assetStats.residencyEvictions),
        static_cast<unsigned long long>(assetStats.residencyBudgetBlocks),
        static_cast<unsigned long long>(
            assetStats.residencyOversizedBlocks),
        static_cast<unsigned long long>(assetStats.residencyMipPlanBlocks),
        static_cast<unsigned long long>(
            assetStats.residencyNoVictimBlocks),
        assetStats.residencyBudgetBlocked ? ", capacity blocked" : "");
    ImGui::Text(
        "Fence retirement %u meshes (%.1f MiB), %u textures (%.1f MiB)",
        assetStats.retiringModels,
        static_cast<double>(assetStats.retiringModelBytes) /
            (1024.0 * 1024.0),
        assetStats.retiringTextures,
        static_cast<double>(assetStats.retiringTextureBytes) /
            (1024.0 * 1024.0));
    ImGui::Text(
        "Texture mip residency %u/%u levels, %u reduced (%.1f MiB omitted)",
        assetStats.residentTextureMipLevels,
        assetStats.availableTextureMipLevels,
        assetStats.mipDegradedTextures,
        static_cast<double>(assetStats.mipOmittedBytes) /
            (1024.0 * 1024.0));
    if (assetStats.failedAssets > 0) {
        ImGui::Text("Asset load failures %u", assetStats.failedAssets);
    }
    ImGui::Text(
        "Pipeline rebuilds %llu",
        static_cast<unsigned long long>(renderStats.pipelineRebuilds));
    ImGui::Text(
        "Resource reconfigurations %llu, retired %u%s",
        static_cast<unsigned long long>(
            renderStats.renderResourceReconfigurations),
        renderStats.retiredRenderResourceSets,
        renderStats.rendererReconfigurationPending
            ? ", pending"
            : "");
    ImGui::Text(
        "Swapchain recreations %llu",
        static_cast<unsigned long long>(
            renderStats.swapchainRecreations));
    ImGui::Text(
        "Zero-extent recreation deferrals %llu",
        static_cast<unsigned long long>(
            renderStats.swapchainRecreationDeferrals));
    ImGui::Text(
        "Present-queue retirement waits %llu",
        static_cast<unsigned long long>(
            renderStats.presentQueueRetirementWaits));
}

void drawRenderingStatsSection(const ApplicationDebugUi::Context& context)
{
if (ImGui::CollapsingHeader("Rendering Stats")) {
    const RenderStats& renderStats = context.renderer.debugRenderStats();
    const VulkanModelResources::LoadingStats assetStats =
        context.renderer.assetLoadingStats();
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::Text(
        "Frame %.3f ms (%.1f FPS)",
        io.DeltaTime * 1000.0f,
        io.Framerate);
    if (renderStats.cpuFrameTiming.available) {
        ImGui::Text(
            "CPU frame %.3f ms (avg %.3f, p95 %.3f, worst %.3f; %u samples)",
            renderStats.cpuFrameTiming.latestMilliseconds,
            renderStats.cpuFrameTiming.averageMilliseconds,
            renderStats.cpuFrameTiming.p95Milliseconds,
            renderStats.cpuFrameTiming.maximumMilliseconds,
            renderStats.cpuFrameTiming.samples);
    } else {
        ImGui::TextUnformatted("CPU frame timing pending");
    }
    if (renderStats.gpuFrameTiming.available) {
        ImGui::Text(
            "GPU frame %.3f ms (avg %.3f, p95 %.3f, worst %.3f; %u samples)",
            renderStats.gpuFrameTiming.latestMilliseconds,
            renderStats.gpuFrameTiming.averageMilliseconds,
            renderStats.gpuFrameTiming.p95Milliseconds,
            renderStats.gpuFrameTiming.maximumMilliseconds,
            renderStats.gpuFrameTiming.samples);
    } else if (!renderStats.gpuTimestampsSupported) {
        ImGui::TextUnformatted("GPU timestamps unavailable");
    } else {
        ImGui::TextUnformatted("GPU frame timing pending");
    }
    ImGui::Text(
        "Recorded frame %llu",
        static_cast<unsigned long long>(renderStats.frameIndex));
    ImGui::Text(
        "GPU %s (%s)",
        context.renderer.physicalDeviceName().data(),
        context.renderer.physicalDeviceTypeName());
    ImGui::Text(
        "Swapchain %u x %u, %u images",
        renderStats.swapchainWidth,
        renderStats.swapchainHeight,
        renderStats.swapchainImages);
    ImGui::Text(
        "Scene %u x %u (%u%%), UI native",
        renderStats.renderWidth,
        renderStats.renderHeight,
        renderStats.renderScalePercent);
    ImGui::Text(
        "SSAO %u x %u (half scene resolution)",
        renderStats.ssaoWidth,
        renderStats.ssaoHeight);
    const double megapixels =
        static_cast<double>(renderStats.swapchainWidth) *
        static_cast<double>(renderStats.swapchainHeight) / 1'000'000.0;
    ImGui::Text(
        "Present %s, %.2f output MP",
        context.renderer.presentModeName(),
        megapixels);
    ImGui::Text(
        "Scene workload %.1f M MSAA sample-pixels",
        static_cast<double>(renderStats.renderWidth) *
            static_cast<double>(renderStats.renderHeight) /
            1'000'000.0 * renderStats.activeSamples);
    ImGui::Text("Active samples %ux", renderStats.activeSamples);
    ImGui::Text("Scene depth %u-bit", renderStats.sceneDepthBits);
    ImGui::Text(
        "Wireframe %s",
        renderStats.wireframeEnabled ? "on" : "off");
    ImGui::Text(
        "Wireframe line width %.1f",
        renderStats.wireframeLineWidth);
    ImGui::Text("Render tiles %u", renderStats.totalTiles);
    ImGui::Text(
        "Scene preparations %u (iso %u, shadow %u, models %u/%u ready, particles %u)",
        renderStats.scenePreparations,
        renderStats.preparedIsoFaces,
        renderStats.preparedShadowFaces,
        renderStats.preparedModels - renderStats.unavailableModels,
        renderStats.preparedModels,
        renderStats.preparedParticles);
    ImGui::Text(
        "Point-shadow faces %u/%u in range (%u culled; %u draw submissions avoided)",
        renderStats.pointShadowFacesInRange,
        renderStats.pointShadowFaceCandidates,
        renderStats.pointShadowFacesCulled,
        renderStats.pointShadowFacesCulled * 6U);
    ImGui::Text(
        "Point-shadow cube faces %u rendered, %u reused",
        renderStats.pointShadowCubeFacesRendered,
        renderStats.pointShadowCubeFacesReused);
    ImGui::Text(
        "Point-shadow quads %u draw calls, %u instances",
        renderStats.pointShadowQuadDrawCalls,
        renderStats.pointShadowQuadInstances);
    ImGui::Text(
        "Point-shadow models %u/%u in range (%u culled)",
        renderStats.pointShadowModelsInRange,
        renderStats.pointShadowModelCandidates,
        renderStats.pointShadowModelsCulled);
    ImGui::Text("Visible faces %u", renderStats.visibleFaces);
    ImGui::Text(
        "Persistent renderables %u (%u visible, %u culled; bounds %u reused, %u rebuilt)",
        renderStats.persistentRenderables,
        renderStats.visibleRenderables,
        renderStats.culledRenderables,
        renderStats.reusedRenderableBounds,
        renderStats.rebuiltRenderableBounds);
    ImGui::Text(
        "Main-scene frustum culling %s",
        renderStats.frustumCullingEnabled ? "on" : "off");
    ImGui::Text(
        "Parallel scene preparation %s",
        renderStats.parallelScenePreparationEnabled ? "on" : "off");
    ImGui::Text(
        "Point-shadow range/cache optimizations %s",
        renderStats.pointShadowOptimizationsEnabled ? "on" : "off");
    ImGui::Text(
        "Recorder scratch reuse %s (%u growths, %llu capacity bytes)",
        renderStats.recorderScratchReuseEnabled ? "on" : "off",
        renderStats.recorderScratchGrowths,
        static_cast<unsigned long long>(
            renderStats.recorderScratchCapacityBytes));
    ImGui::Text("Water cell cache %s (%llu bytes, %llu rebuilds)",
        renderStats.waterCellCacheEnabled ? "on" : "off",
        static_cast<unsigned long long>(renderStats.waterCellCacheBytes),
        static_cast<unsigned long long>(renderStats.waterCellCacheRebuilds));
    ImGui::Text("Ground rim surfaces %u reused / %u generated (%llu bytes; %llu hits / %llu rebuilds)",
        renderStats.reusedGroundRimSurfaces,
        renderStats.generatedGroundRimSurfaces,
        static_cast<unsigned long long>(renderStats.groundRimSurfaceCacheBytes),
        static_cast<unsigned long long>(renderStats.groundRimSurfaceCacheHits),
        static_cast<unsigned long long>(renderStats.groundRimSurfaceCacheRebuilds));
    ImGui::Text("Baked ground rim surfaces %u (%u imported; %llu total imports)",
        renderStats.bakedGroundRimSurfaces,
        renderStats.importedGroundRimSurfaces,
        static_cast<unsigned long long>(renderStats.groundRimArtifactImports));
    ImGui::Text("Ground chunks %s: %u draws / %u tiles; meshoptimizer %s",
        renderStats.groundChunksRequested ? "requested" : "off",
        renderStats.groundChunkDraws, renderStats.groundChunkTiles,
        renderStats.groundChunkMeshoptimizer ? "on" : "off");
    ImGui::Text("Chunk payload %llu -> %llu bytes; GPU %llu + staging %llu; %llu uploads",
        static_cast<unsigned long long>(renderStats.groundChunkOriginalBytes),
        static_cast<unsigned long long>(renderStats.groundChunkGeometryBytes),
        static_cast<unsigned long long>(renderStats.groundChunkResidentBytes),
        static_cast<unsigned long long>(renderStats.groundChunkStagingBytes),
        static_cast<unsigned long long>(renderStats.groundChunkUploads));
    ImGui::Text("Chunk cache (16-entry ACMR) %.3f -> %.3f; %llu hits / %llu rebuilds",
        renderStats.groundChunkInputAcmr, renderStats.groundChunkOutputAcmr,
        static_cast<unsigned long long>(renderStats.groundChunkCacheHits),
        static_cast<unsigned long long>(renderStats.groundChunkCacheRebuilds));
    drawPhaseTimings(renderStats);
    ImGui::Text(
        "Asset publications %llu across %llu frames; texture uploads %llu/%llu complete (%u in flight)",
        static_cast<unsigned long long>(renderStats.assetPublications),
        static_cast<unsigned long long>(
            renderStats.assetPublicationFrames),
        static_cast<unsigned long long>(
            renderStats.textureUploadCompletions),
        static_cast<unsigned long long>(
            renderStats.textureUploadSubmissions),
        renderStats.textureUploadsInFlight);
    if (renderStats.scenePreparationTiming.available) {
        ImGui::Text(
            "Scene preparation %.3f ms avg (p95 %.3f, max %.3f; %u samples)",
            renderStats.scenePreparationTiming.averageMilliseconds,
            renderStats.scenePreparationTiming.p95Milliseconds,
            renderStats.scenePreparationTiming.maximumMilliseconds,
            renderStats.scenePreparationTiming.samples);
    }
    ImGui::Text("Draw calls %u", renderStats.drawCalls);
    ImGui::Text("Triangles %u", renderStats.triangles);
    ImGui::Text("Ground triangles %llu / %llu original",
        static_cast<unsigned long long>(renderStats.groundTrianglesAfterProcessing),
        static_cast<unsigned long long>(renderStats.groundTrianglesBeforeProcessing));
    ImGui::Text("Ground shadow triangles removed %llu",
        static_cast<unsigned long long>(renderStats.groundShadowTrianglesRemoved));
    ImGui::Text("Resolved rim tiles %u; draw-budget fallback %s",
        renderStats.resolvedGroundRimTiles,
        renderStats.groundRimBudgetFallback ? "active" : "inactive");
    ImGui::Text("Vertices %u", renderStats.vertices);
    ImGui::Text("Pipelines bound %u", renderStats.pipelineBinds);
    ImGui::Text("Render passes %u", renderStats.renderPasses);
    ImGui::Text("Image barriers %u", renderStats.imageBarriers);
    drawAssetResidencyStats(renderStats, assetStats);
}
}

#endif

} // namespace

void ApplicationDebugUi::draw(const Context& context) const
{
#if SOKOBAN_ENABLE_DEBUG_UI
    const GameState& state = context.gameplaySession.state();
    const GameState::Player& primaryPlayer = state.players.front();
    if (context.inOverworld) {
        ImGui::Text("World: Overworld");
        ImGui::Text(
            "Selector targets: %d / %d solved",
            context.completedSelectorTargets,
            context.selectorTargetCount);
    } else {
        ImGui::Text(
            "World: Puzzle %d", context.currentPuzzle);
    }
    ImGui::Text(
        "Player (%d, %d, %d)",
        primaryPlayer.cell.x,
        primaryPlayer.cell.y,
        primaryPlayer.cell.z);
    ImGui::Text("Player %s", primaryPlayer.dead ? "dead" : "alive");
    ImGui::Text("Player instances: %zu", state.players.size());
    ImGui::Text("Movables %zu", state.movables.size());
    ImGui::Text("Enemies %zu", state.enemies.size());
    ImGui::Text(
        "Completed actions %zu",
        context.gameplaySession.completedActionCount());

    // Show which admission rule is preventing concurrent actions.
    const ActionScheduler::AdmissionStats& admissions =
        context.gameplaySession.admissionStats();
    ImGui::Text(
        "Actions in flight %zu, admitted %zu",
        context.gameplaySession.inFlight().size(),
        admissions.admitted);
    ImGui::Text(
        "Refused: %zu by ownership, %zu by claim",
        admissions.refusedByOwnership,
        admissions.refusedByReservation);
    if (admissions.refusedByReservation == 0 &&
        admissions.refusedByOwnership + admissions.admitted != 0) {
        ImGui::TextDisabled(
            "No claim refusals on this board.");
    }

    ImGui::Text(
        "Input %s, gamepads %zu%s%s",
        context.input.activeDevice() == ActiveInputDevice::Gamepad
            ? "gamepad"
            : "keyboard/mouse",
        context.input.connectedGamepadCount(),
        context.input.activeGamepadName().empty() ? "" : " - ",
        context.input.activeGamepadName().c_str());
    if (context.input.invalidBindingCount() != 0) {
        ImGui::Text("Invalid input bindings %zu", context.input.invalidBindingCount());
    }
    const std::size_t openGates = static_cast<std::size_t>(std::ranges::count_if(
        context.puzzle.gates(),
        [&](const Puzzle::Gate& gate) {
            return rules::isGateOpen(context.puzzle, state, gate);
        }));
    ImGui::Text(
        "Gates %zu/%zu open",
        openGates,
        context.puzzle.gates().size());
    const std::size_t engagedRotators = static_cast<std::size_t>(std::ranges::count_if(
        context.puzzle.rotators(),
        [&](const Puzzle::Rotator& rotator) {
            return rules::isRotatorEngaged(context.puzzle, state, rotator);
        }));
    ImGui::Text(
        "Rotators %zu/%zu engaged",
        engagedRotators,
        context.puzzle.rotators().size());
    for (std::size_t index = 0; index < context.puzzle.elevators().size(); ++index) {
        const Puzzle::Elevator& elevator = context.puzzle.elevators()[index];
        const GridPosition3 platform =
            rules::elevatorPlatformCell(context.puzzle, state, index);
        ImGui::Text(
            "Elevator (%d, %d) at layer %d%s",
            elevator.cell.x,
            elevator.cell.y,
            platform.z,
            rules::isElevatorEngaged(context.puzzle, state, elevator)
                ? ", occupied"
                : "");
    }
    for (std::size_t index = 0; index < context.puzzle.minecarts().size(); ++index) {
        const Puzzle::Minecart& minecart = context.puzzle.minecarts()[index];
        const GridPosition3 platform =
            rules::minecartPlatformCell(context.puzzle, state, index);
        ImGui::Text(
            "Minecart at (%d, %d, %d)%s%s",
            platform.x,
            platform.y,
            platform.z,
            context.puzzle.minecartRoutes()[index].loop ? ", loop" : ", shuttle",
            rules::isMinecartEngaged(context.puzzle, state, minecart)
                ? ", engaged"
                : "");
    }
    ImGui::Text(
        "Task workers %u, tasks run %llu",
        taskSystem().workerCount(),
        static_cast<unsigned long long>(taskSystem().executedTaskCount()));
    ImGui::Text(
        "Profile saves %llu writes / %llu requests (%llu coalesced)%s",
        static_cast<unsigned long long>(context.saveDiagnostics.completedWrites),
        static_cast<unsigned long long>(context.saveDiagnostics.requests),
        static_cast<unsigned long long>(context.saveDiagnostics.coalescedRequests),
        context.saveDiagnostics.writing
            ? " - writing"
            : (context.saveDiagnostics.pending ? " - pending" : ""));
    const log::Diagnostics logDiagnostics = log::diagnostics();
    ImGui::Text(
        "Log %llu written, %zu / %zu queued, %llu flushes%s",
        static_cast<unsigned long long>(
            logDiagnostics.writtenMessages),
        logDiagnostics.queuedMessages,
        logDiagnostics.queueCapacity,
        static_cast<unsigned long long>(logDiagnostics.flushes),
        logDiagnostics.writerActive ? " - writing" : "");
    if (logDiagnostics.droppedMessages != 0 ||
        logDiagnostics.fileSinkFailures != 0) {
        ImGui::TextColored(
            debugUiColors::warning(),
            "Log dropped %llu, sink failures %llu",
            static_cast<unsigned long long>(
                logDiagnostics.droppedMessages),
            static_cast<unsigned long long>(
                logDiagnostics.fileSinkFailures));
    }
    ImGui::Separator();

    constexpr const char* antiAliasingLabels[] {
        "None",
        "MSAA 2x",
        "MSAA 4x",
        "MSAA 8x",
    };
    int antiAliasingIndex =
        static_cast<int>(context.renderer.antiAliasingMode());
    if (ImGui::Combo(
            "Anti-aliasing",
            &antiAliasingIndex,
            antiAliasingLabels,
            static_cast<int>(std::size(antiAliasingLabels)))) {
        context.renderer.setAntiAliasingMode(
            static_cast<AntiAliasingMode>(antiAliasingIndex));
    }
    bool wireframeEnabled = context.renderer.wireframeEnabled();
    ImGui::BeginDisabled(!context.renderer.wireframeSupported());
    if (ImGui::Checkbox("Wireframe", &wireframeEnabled)) {
        context.renderer.setWireframeEnabled(wireframeEnabled);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    float wireframeLineWidth = context.renderer.wireframeLineWidth();
    const auto lineWidthRange = context.renderer.wireframeLineWidthRange();
    ImGui::BeginDisabled(!context.renderer.wideLinesSupported());
    ImGui::SetNextItemWidth(120.0f);
    if (ImGui::SliderFloat(
            "Line Width",
            &wireframeLineWidth,
            lineWidthRange[0],
            lineWidthRange[1],
            "%.1f")) {
        context.renderer.setWireframeLineWidth(wireframeLineWidth);
    }
    ImGui::EndDisabled();

    bool modelBackfaceCulling =
        context.renderer.modelBackfaceCullingEnabled();
    if (ImGui::Checkbox("Cull Model Back Faces", &modelBackfaceCulling)) {
        context.renderer.setModelBackfaceCullingEnabled(
            modelBackfaceCulling);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Skips the interior of closed glTF meshes. Turn this off if a "
            "model looks hollow or partly missing: that means its triangles "
            "are wound the other way. Tile quads are unaffected.");
    }

    bool opaqueFrontToBack =
        context.renderer.opaqueFrontToBackSortEnabled();
    if (ImGui::Checkbox("Sort Opaque Front To Back", &opaqueFrontToBack)) {
        context.renderer.setOpaqueFrontToBackSortEnabled(opaqueFrontToBack);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Draws opaque tile faces nearest first so the depth test can "
            "reject hidden fragments before shading. Turn this off to go "
            "back to the painter's order. Where two opaque surfaces are "
            "exactly coincident the depth test lets the last one drawn win, "
            "so a surface that flips between the two settings is a "
            "coincident-geometry problem, not a culling one.");
    }

    bool frustumCulling = context.renderer.frustumCullingEnabled();
    if (ImGui::Checkbox("Frustum Cull Main Scene", &frustumCulling)) {
        context.renderer.setFrustumCullingEnabled(frustumCulling);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Filters only main color/depth draw lists. Picking and shadow "
            "casters remain unchanged; model instances without retained "
            "mesh bounds fail open.");
    }

    drawTileGridSection(context);
    drawTileGeometrySection(context);
    drawWaterSection(context);
    drawAudioSection(context);
    drawOutputSection(context);
    drawLightingSection(context);
    drawRenderingStatsSection(context);
#else
    (void)context;
#endif
}

} // namespace sokoban
