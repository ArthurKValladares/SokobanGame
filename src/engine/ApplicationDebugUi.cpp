#include "engine/ApplicationDebugUi.hpp"

#include "engine/AudioConfig.hpp"
#include "engine/AudioSystem.hpp"
#include "engine/DebugUiColors.hpp"
#include "engine/DebugUiWidgets.hpp"
#include "engine/GameplayConfig.hpp"
#include "engine/Log.hpp"
#include "engine/RenderStatsDebugUi.hpp"
#include "engine/Rules.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/WaterConfig.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {
namespace {

using Context = ApplicationDebugUi::Context;
using Lighting = PresentationSettings::Lighting;
using debugUi::count;

// A checkbox for a setting that is read with one function and written with
// another.
template <class Set>
void toggle(const char* label, bool value, const Set& set)
{
    if (ImGui::Checkbox(label, &value)) set(value);
}

// Two dials: the sun's direction from above, and its tilt from the side.
void drawSunDirectionPreview(Vec3 direction, float tiltDegrees)
{
    constexpr float radius = 34.0f;
    ImGui::InvisibleButton("sun_direction_preview", { 240.0f, 116.0f });
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    ImDrawList& list = *ImGui::GetWindowDrawList();
    const ImU32 border = ImGui::GetColorU32(ImGuiCol_Border);
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 axis = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 sun = ImGui::GetColorU32(ImVec4 { 1.0f, 0.88f, 0.25f, 1.0f });
    list.AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_FrameBg), 4.0f);
    list.AddRect(min, max, border, 4.0f);

    const auto dial = [&](const char* label, float left, Vec2 hand) {
        const ImVec2 center { min.x + left, min.y + 66.0f };
        const ImVec2 end { center.x + hand.x * radius, center.y + hand.y * radius };
        list.AddText({ center.x - 16.0f, min.y + 10.0f }, text, label);
        list.AddCircle(center, radius, border, 48, 1.5f);
        list.AddLine({ center.x - radius, center.y }, { center.x + radius, center.y }, axis);
        list.AddLine({ center.x, center.y - radius }, { center.x, center.y + radius }, axis);
        list.AddLine(center, end, sun, 2.0f);
        list.AddCircleFilled(end, 4.0f, sun);
    };
    dial("XY", 62.0f, { direction.x, direction.y });
    dial("Side", 178.0f, { std::sin(degreesToRadians(tiltDegrees)), -direction.z });
}

void drawTileGrid(const Context& context)
{
    auto& grid = context.settings.grid;
    ImGui::ColorEdit3("Grid Color", &grid.color.x);
    ImGui::DragFloat("Grid Alpha", &grid.color.w, 0.01f, 0.0f, 1.0f, "%.2f");
    ImGui::DragFloat("Grid Width", &grid.lineWidth, 0.05f,
        config::minimumTileGridLineWidth, config::maximumTileGridLineWidth, "%.2f px");
    ImGui::Checkbox("Ground Seams", &grid.seams);
    ImGui::TextDisabled(
        "Painted ground draws the grid as the joints between flagstones.\n"
        "A grid with no alpha or no width still hides them.\n"
        "Width, wobble and color: Tuning > Ground seams.");
}

void drawTileGeometry(const Context& context)
{
    auto& geometry = context.settings.geometry;
    ImGui::Checkbox("Process Legacy Ground Geometry", &geometry.processGroundGeometry);
    debugUi::tooltip("Remove shared sides from legacy ground models. "
        "Native ground and cliff modules always select their authored shapes automatically.");
    ImGui::BeginDisabled(!geometry.processGroundGeometry);
    ImGui::Checkbox("Smooth Legacy Ground Rim", &geometry.smoothGroundRim);
    ImGui::Checkbox("Legacy Ground Chunks", &geometry.groundChunks);
    if (geometry.groundChunks) ImGui::Checkbox("Meshoptimizer", &geometry.groundChunkMeshoptimizer);
    debugUi::tooltip("Shape exposed ground edges into uneven rock facets. Width and depth are nominal. "
        "Waits for validated ground meshes and falls back to flat tops if the draw budget is full.");
    if (geometry.smoothGroundRim) {
        ImGui::SliderFloat("Rim Width", &geometry.groundRimWidth, 0.02f, 0.25f, "%.2f tiles");
        ImGui::SliderFloat("Rim Depth", &geometry.groundRimDepth, 0.01f, 0.20f, "%.2f tiles");
    }
    ImGui::EndDisabled();

    GameplaySession& session = context.gameplaySession;
    float stepDuration = session.stepDurationSeconds();
    ImGui::DragFloat("Step Duration", &stepDuration, 0.005f,
        config::minimumStepDurationSeconds, config::maximumStepDurationSeconds, "%.3f s");
    session.setStepDurationSeconds(
        std::clamp(stepDuration, config::minimumStepDurationSeconds, config::maximumStepDurationSeconds));
    if (ImGui::TreeNode("Step Rates (tiles/step)")) {
        rules::StepRates rates = session.stepRates();
        ImGui::SliderInt("Player", &rates.playerMove, 0, 5);
        ImGui::SliderInt("Slide", &rates.slide, 0, 5);
        ImGui::SliderInt("Conveyor", &rates.conveyor, 0, 5);
        ImGui::SliderInt("Robot", &rates.robot, 0, 5);
        session.setStepRates(rates);
        ImGui::TextDisabled("Movement rates by source; default 1.");
        ImGui::TreePop();
    }

    ImGui::DragFloat("Surface Entity Height", &geometry.surfaceEntityHeight, 0.005f,
        config::minimumSurfaceEntityHeight, config::maximumSurfaceEntityHeight, "%.3f");
    ImGui::DragFloat("Surface Entity Width / Depth", &geometry.surfaceEntityWidthDepth, 0.01f,
        config::minimumSurfaceEntityWidthDepth, config::maximumSurfaceEntityWidthDepth, "%.2f");
    ImGui::TextDisabled("End and pressure plate geometry");
}

void drawWater(const Context& context)
{
    auto& water = context.settings.water;
    if (ImGui::Button("Reset Water Defaults")) water = RenderFrameData::defaultWaterRendering();
    ImGui::TextDisabled("Live renderer tuning; reset restores WaterConfig defaults.");

    if (ImGui::TreeNodeEx("Optics", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::ColorEdit4("Surface Color", &water.surfaceColor.x);
        ImGui::SliderFloat("Depth Fade", &water.depthFade, 0.0f, 1.0f, "%.2f");
        ImGui::DragFloat("Refraction Strength", &water.refractionStrength, 0.0001f,
            config::minimumWaterRefractionStrength, config::maximumWaterRefractionStrength, "%.4f");
        ImGui::SliderFloat("Reflection Strength", &water.reflectionStrength,
            config::minimumWaterReflectionStrength, config::maximumWaterReflectionStrength, "%.2f");
        ImGui::DragFloat("Reflection Distance", &water.reflectionMaxDistance, 0.1f,
            config::minimumWaterReflectionMaxDistance, config::maximumWaterReflectionMaxDistance, "%.1f");
        ImGui::SliderFloat("Underwater Caustics", &water.underwaterCausticStrength, 0.0f, 1.0f, "%.2f");
        ImGui::Checkbox("Caustics Only (Hide Water)", &water.visualizeCausticsOnly);
        ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx("Ripples", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::DragFloat("Spatial Frequency", &water.rippleSpatialFrequency, 0.02f,
            config::minimumWaterRippleSpatialFrequency, config::maximumWaterRippleSpatialFrequency, "%.2f");
        ImGui::DragFloat("Animation Speed", &water.rippleSpeed, 0.02f, config::minimumWaterRippleSpeed,
            config::maximumWaterRippleSpeed, "%.2f");
        ImGui::SliderFloat("Primary Opacity", &water.primaryRippleOpacity, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Secondary Opacity", &water.secondaryRippleOpacity, 0.0f, 1.0f, "%.2f");
        ImGui::DragFloat("Crest Half Width", &water.rippleCrestHalfWidth, 0.001f,
            config::minimumWaterRippleWidth, config::maximumWaterRippleWidth, "%.3f");
        ImGui::DragFloat("Halo Width", &water.rippleHaloWidth, 0.001f, config::minimumWaterRippleWidth,
            config::maximumWaterRippleWidth, "%.3f");
        ImGui::SliderFloat("Halo Strength", &water.rippleHaloStrength, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Crest Strength", &water.rippleCrestStrength, 0.0f, 1.0f, "%.2f");
        ImGui::DragFloat("Secondary Width Scale", &water.secondaryRippleThicknessScale, 0.01f,
            config::minimumWaterSecondaryRippleThicknessScale,
            config::maximumWaterSecondaryRippleThicknessScale, "%.2f");
        ImGui::TreePop();
    }

    if (ImGui::TreeNode("Shoreline")) {
        ImGui::SliderFloat("Primary Foam Opacity", &water.primaryShorelineOpacity, 0.0f, 1.0f, "%.2f");
        ImGui::SliderFloat("Secondary Foam Opacity", &water.secondaryShorelineOpacity, 0.0f, 1.0f, "%.2f");
        ImGui::TreePop();
    }
}

void drawAudio(const Context& context)
{
    PlayerProfile::AudioSettings volumes = context.audioSettings;
    bool changed = false;
    bool committed = false;
    const auto volume = [&](const char* label, float& value) {
        changed |= ImGui::SliderFloat(label, &value, config::minimumVolume, config::maximumVolume, "%.2f");
        committed |= ImGui::IsItemDeactivatedAfterEdit();
    };
    volume("Master Volume", volumes.masterVolume);
    volume("Music Volume", volumes.musicVolume);
    volume("Sound Volume", volumes.soundVolume);
    if ((changed || committed) && context.updateAudioSettings) context.updateAudioSettings(volumes, committed);

    float footstepInterval = context.audio.footstepIntervalSeconds();
    if (ImGui::DragFloat("Fallback Footstep Interval", &footstepInterval, 0.005f,
            config::minimumFootstepIntervalSeconds, config::maximumFootstepIntervalSeconds, "%.3f s")) {
        context.audio.setFootstepIntervalSeconds(footstepInterval);
    }
    ImGui::TextDisabled("Footsteps follow foot contacts; stones scrape only on ground.");
    if (!context.audio.available()) {
        ImGui::TextColored(debugUiColors::warning(), "Audio unavailable (no output device).");
    }
}

void drawOutput(const Context& context)
{
    auto& output = context.settings.outputTransform;
    ImGui::Text("Exposure: %+.2f EV (player setting)", output.exposureEv);
    (void)debugUi::enumCombo("Tonemap Curve", output.curve, "Straight Clamp\0Khronos PBR Neutral\0");
    ImGui::TextDisabled("Clamp is a Debug A/B reference; PBR Neutral is the default.");
}

// Parts of the scene that are only on or off here; the rest is tuning.
struct SceneEffect {
    const char* label;
    bool Lighting::* enabled;
    const char* explanation;
};

constexpr SceneEffect sceneEffects[] {
    { "Island Mist", &Lighting::islandMistEnabled,
        "Mist below and around the board, where the sun draws shafts.\n"
        "Color, density and extent: Tuning > Island mist." },
    { "Background Islands", &Lighting::backgroundIslandsEnabled,
        "Islands far below the board, with mist round them and drifting rocks.\n"
        "Density, haze and mist: Tuning > Background islands." },
    { "Cloud Light", &Lighting::cloudLightEnabled,
        "Drifting gaps in the sun: pools on the ground, shafts in the mist.\n"
        "Strength, size and drift: Tuning > Cloud light." },
    { "Ambient Motes", &Lighting::ambientMotesEnabled,
        "Dust in the air that glints where the sun reaches it.\n"
        "Number, size and drift: Tuning > Ambient motes." },
    { "Wind", &Lighting::windEnabled,
        "Gusts that sway the grass and moss of the tile decorations.\n"
        "Strength and gusts: Tuning > Wind." },
    { "Effect Lights", &Lighting::effectLightsEnabled,
        "Flames, portals and energy gates light what stands near them.\n"
        "Brightness, reach and how many: Tuning > Effect lights." },
    { "Island Shadow", &Lighting::islandShadowEnabled,
        "The island's shadow on the clouds under it, down-sun of the board.\n"
        "Strength, softness and how far it stands off: Tuning > Island shadow." },
};

void drawLighting(const Context& context)
{
    auto& lighting = context.settings.lighting;
    ImGui::DragFloat("Sun Azimuth", &lighting.sunAzimuthDegrees, 0.5f, config::minimumSunAzimuthDegrees,
        config::maximumSunAzimuthDegrees, "%.1f deg");
    ImGui::DragFloat("Sun Tilt", &lighting.sunTiltDegrees, 0.5f, config::minimumSunTiltDegrees,
        config::maximumSunTiltDegrees, "%.1f deg");

    const Vec3 sunDirection = context.settings.sunDirection();
    ImGui::Text("Unit Vector %.2f, %.2f, %.2f", sunDirection.x, sunDirection.y, sunDirection.z);
    drawSunDirectionPreview(sunDirection, lighting.sunTiltDegrees);

    ImGui::ColorEdit3("Sun Color", &lighting.sunColor.x);
    ImGui::DragFloat("Sun Intensity", &lighting.sunIntensity, 0.02f, 0.0f, config::maximumSunIntensity,
        "%.2f");

    ImGui::ColorEdit3("Ambient Color", &lighting.ambientColor.x);
    ImGui::DragFloat("Ambient Intensity", &lighting.ambientIntensity, 0.01f, 0.0f,
        config::maximumAmbientLightIntensity, "%.2f");
    ImGui::DragFloat("Specular Strength", &lighting.specularStrength, 0.01f, 0.0f,
        config::maximumSpecularStrength, "%.2f");
    ImGui::DragFloat("Model Shadow Receive", &lighting.modelShadowReceive, 0.01f, 0.0f,
        config::maximumModelShadowReceive, "%.2f");
    ImGui::TextDisabled("Lower model shadow receive reduces harsh self-shadowing.");

    ImGui::SliderFloat("Diffuse Softness", &lighting.stylization.diffuseSoftness, 0.0f, 1.0f, "%.2f");
    ImGui::TextDisabled("Softens the transition from light to shade.");
    ImGui::SliderFloat("Normal Detail", &lighting.stylization.normalDetail, 0.0f, 1.0f, "%.2f");
    ImGui::TextDisabled("Lower values smooth texture surface detail.");
    ImGui::SliderFloat("Roughness Floor", &lighting.stylization.roughnessFloor, 0.0f, 1.0f, "%.2f");
    ImGui::TextDisabled("Raises minimum roughness for broader highlights.");

    ImGui::Checkbox("Ambient Occlusion", &lighting.ambientOcclusionEnabled);
    ImGui::BeginDisabled(!lighting.ambientOcclusionEnabled);
    ImGui::DragFloat("AO Strength", &lighting.ambientOcclusionStrength, 0.01f, 0.0f,
        config::maximumAmbientOcclusionStrength, "%.2f");
    // Two views, not one. The occlusion buffer was always inspectable;
    // the ambient mask is the channel V7's first half added to the scene
    // target's alpha, and it is invisible in the finished image.
    (void)debugUi::enumCombo("SSAO Debug View", lighting.ambientOcclusionDebug, "Off\0Occlusion\0Ambient Mask\0");
    ImGui::EndDisabled();

    ImGui::SeparatorText("Volumetric Atmosphere");
    ImGui::Checkbox("Atmosphere", &lighting.atmosphereEnabled);
    ImGui::BeginDisabled(!lighting.atmosphereEnabled);
    ImGui::ColorEdit3("Atmosphere Color", &lighting.atmosphereColor.x);
    ImGui::DragFloat("Atmosphere Density", &lighting.atmosphereDensity, 0.001f, 0.0f,
        config::maximumAtmosphereDensity, "%.3f");
    ImGui::DragFloat("Height Falloff", &lighting.atmosphereHeightFalloff, 0.01f, 0.0f,
        config::maximumAtmosphereHeightFalloff, "%.2f");
    ImGui::DragFloat("Fog Base Height", &lighting.atmosphereBaseHeight, 0.05f,
        config::minimumAtmosphereBaseHeight, config::maximumAtmosphereBaseHeight, "%.2f");
    ImGui::DragFloat("Fog Distance", &lighting.atmosphereMaxDistance, 0.25f,
        config::minimumAtmosphereMaxDistance, config::maximumAtmosphereMaxDistance, "%.1f");
    ImGui::DragFloat("Scattering Strength", &lighting.atmosphereScatteringStrength, 0.01f, 0.0f,
        config::maximumAtmosphereScatteringStrength, "%.2f");
    ImGui::DragFloat("Scattering Anisotropy", &lighting.atmosphereAnisotropy, 0.01f,
        config::minimumAtmosphereAnisotropy, config::maximumAtmosphereAnisotropy, "%.2f");
    ImGui::TextDisabled("%u depth samples; sun and point lights use existing shadow maps.",
        config::atmosphereSampleCount);
    ImGui::EndDisabled();
    // Independent of the atmosphere above, which is a medium around the board.
    for (const SceneEffect& effect : sceneEffects) {
        ImGui::Checkbox(effect.label, &(lighting.*effect.enabled));
        debugUi::note(effect.explanation);
    }

    ImGui::Checkbox("Shadows", &lighting.shadowsEnabled);
    ImGui::BeginDisabled(!lighting.shadowsEnabled);
    ImGui::DragFloat("Shadow Opacity", &lighting.shadowOpacity, 0.01f, 0.0f, config::maximumShadowOpacity,
        "%.2f");
    ImGui::DragFloat("Shadow Bias", &lighting.shadowBias, 0.0005f, 0.0f, config::maximumShadowBias, "%.4f");
    ImGui::EndDisabled();
}

void drawPlayers(const Context& context)
{
    const GameState& state = context.gameplaySession.state();
    if (context.inOverworld) {
        ImGui::TextUnformatted("World: Overworld");
        ImGui::Text("Selector targets: %d / %d solved",
            context.completedSelectorTargets, context.selectorTargetCount);
    } else {
        ImGui::Text("World: Puzzle %d", context.currentPuzzle);
    }
    const GameState::Player& player = state.players.front();
    ImGui::Text("Player (%d, %d, %d)", player.cell.x, player.cell.y, player.cell.z);
    ImGui::Text("Player %s", player.dead ? "dead" : "alive");
    ImGui::Text("Player instances: %zu", state.players.size());
    ImGui::Text("Movables %zu", state.movables.size());
    ImGui::Text("Enemies %zu", state.enemies.size());
}

void drawActions(const GameplaySession& session)
{
    ImGui::Text("Completed actions %zu", session.completedActionCount());
    // Show which admission rule is preventing concurrent actions.
    const ActionScheduler::AdmissionStats& admissions = session.admissionStats();
    ImGui::Text("Actions in flight %zu, admitted %zu", session.inFlight().size(), admissions.admitted);
    ImGui::Text("Refused: %zu by ownership, %zu by claim",
        admissions.refusedByOwnership, admissions.refusedByReservation);
    if (admissions.refusedByReservation == 0 && admissions.refusedByOwnership + admissions.admitted != 0) {
        ImGui::TextDisabled("No claim refusals on this board.");
    }
}

void drawInput(const InputState& input)
{
    const std::string& gamepad = input.activeGamepadName();
    ImGui::Text("Input %s, gamepads %zu%s%s",
        input.activeDevice() == ActiveInputDevice::Gamepad ? "gamepad" : "keyboard/mouse",
        input.connectedGamepadCount(), gamepad.empty() ? "" : " - ", gamepad.c_str());
    if (input.invalidBindingCount() != 0) {
        ImGui::Text("Invalid input bindings %zu", input.invalidBindingCount());
    }
}

void drawDevices(const Puzzle& puzzle, const GameState& state)
{
    const auto openGates = std::ranges::count_if(puzzle.gates(), [&](const Puzzle::Gate& gate) {
        return rules::isGateOpen(puzzle, state, gate);
    });
    ImGui::Text("Gates %d/%zu open", static_cast<int>(openGates), puzzle.gates().size());
    const auto engagedRotators = std::ranges::count_if(puzzle.rotators(), [&](const Puzzle::Rotator& rotator) {
        return rules::isRotatorEngaged(puzzle, state, rotator);
    });
    ImGui::Text("Rotators %d/%zu engaged", static_cast<int>(engagedRotators), puzzle.rotators().size());
    for (std::size_t index = 0; index < puzzle.elevators().size(); ++index) {
        const Puzzle::Elevator& elevator = puzzle.elevators()[index];
        ImGui::Text("Elevator (%d, %d) at layer %d%s", elevator.cell.x, elevator.cell.y,
            rules::elevatorPlatformCell(puzzle, state, index).z,
            rules::isElevatorEngaged(puzzle, state, elevator) ? ", occupied" : "");
    }
    for (std::size_t index = 0; index < puzzle.minecarts().size(); ++index) {
        const GridPosition3 platform = rules::minecartPlatformCell(puzzle, state, index);
        ImGui::Text("Minecart at (%d, %d, %d)%s%s", platform.x, platform.y, platform.z,
            puzzle.minecartRoutes()[index].loop ? ", loop" : ", shuttle",
            rules::isMinecartEngaged(puzzle, state, puzzle.minecarts()[index]) ? ", engaged" : "");
    }
}

void drawBackgroundWork(const AsyncSaveStore::Diagnostics& saves)
{
    ImGui::Text("Task workers %u, tasks run %llu",
        taskSystem().workerCount(), count(taskSystem().executedTaskCount()));
    ImGui::Text("Profile saves %llu writes / %llu requests (%llu coalesced)%s", count(saves.completedWrites),
        count(saves.requests), count(saves.coalescedRequests),
        saves.writing ? " - writing" : saves.pending ? " - pending" : "");
    const log::Diagnostics logged = log::diagnostics();
    ImGui::Text("Log %llu written, %zu / %zu queued, %llu flushes%s", count(logged.writtenMessages),
        logged.queuedMessages, logged.queueCapacity, count(logged.flushes),
        logged.writerActive ? " - writing" : "");
    if (logged.droppedMessages != 0 || logged.fileSinkFailures != 0) {
        ImGui::TextColored(debugUiColors::warning(), "Log dropped %llu, sink failures %llu",
            count(logged.droppedMessages), count(logged.fileSinkFailures));
    }
}

void drawRendererOptions(VulkanRenderer& renderer)
{
    AntiAliasingMode antiAliasing = renderer.antiAliasingMode();
    if (debugUi::enumCombo("Anti-aliasing", antiAliasing, "None\0MSAA 2x\0MSAA 4x\0MSAA 8x\0")) {
        renderer.setAntiAliasingMode(antiAliasing);
    }
    ImGui::BeginDisabled(!renderer.wireframeSupported());
    toggle("Wireframe", renderer.wireframeEnabled(), [&](bool on) { renderer.setWireframeEnabled(on); });
    ImGui::EndDisabled();
    ImGui::SameLine();
    float lineWidth = renderer.wireframeLineWidth();
    const auto range = renderer.wireframeLineWidthRange();
    ImGui::BeginDisabled(!renderer.wideLinesSupported());
    ImGui::SetNextItemWidth(120.0f);
    if (ImGui::SliderFloat("Line Width", &lineWidth, range[0], range[1], "%.1f")) {
        renderer.setWireframeLineWidth(lineWidth);
    }
    ImGui::EndDisabled();

    toggle("Cull Model Back Faces", renderer.modelBackfaceCullingEnabled(),
        [&](bool on) { renderer.setModelBackfaceCullingEnabled(on); });
    debugUi::tooltip("Skips the interior of closed glTF meshes. Turn this off if a "
        "model looks hollow or partly missing: that means its triangles "
        "are wound the other way. Tile quads are unaffected.");
    toggle("Sort Opaque Front To Back", renderer.opaqueFrontToBackSortEnabled(),
        [&](bool on) { renderer.setOpaqueFrontToBackSortEnabled(on); });
    debugUi::tooltip("Draws opaque tile faces nearest first so the depth test can "
        "reject hidden fragments before shading. Turn this off to go "
        "back to the painter's order. Where two opaque surfaces are "
        "exactly coincident the depth test lets the last one drawn win, "
        "so a surface that flips between the two settings is a "
        "coincident-geometry problem, not a culling one.");
    toggle("Frustum Cull Main Scene", renderer.frustumCullingEnabled(),
        [&](bool on) { renderer.setFrustumCullingEnabled(on); });
    debugUi::tooltip("Filters only main color/depth draw lists. Picking and shadow "
        "casters remain unchanged; model instances without retained "
        "mesh bounds fail open.");
}

} // namespace

void ApplicationDebugUi::draw(const Context& context) const
{
    drawPlayers(context);
    drawActions(context.gameplaySession);
    drawInput(context.input);
    drawDevices(context.puzzle, context.gameplaySession.state());
    drawBackgroundWork(context.saveDiagnostics);
    ImGui::Separator();
    drawRendererOptions(context.renderer);

    if (ImGui::CollapsingHeader("Tile Grid")) drawTileGrid(context);
    if (ImGui::CollapsingHeader("Tile Geometry")) drawTileGeometry(context);
    if (ImGui::CollapsingHeader("Water")) drawWater(context);
    if (ImGui::CollapsingHeader("Audio")) drawAudio(context);
    if (ImGui::CollapsingHeader("Output")) drawOutput(context);
    if (ImGui::CollapsingHeader("Lighting")) drawLighting(context);
    if (ImGui::CollapsingHeader("Rendering Stats")) drawRenderStats(context.renderer);
}

} // namespace sokoban
