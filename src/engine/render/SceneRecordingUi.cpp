#include "engine/render/SceneRecordingSession.hpp"

#include "engine/Profiler.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/NineSlice.hpp"
#include "engine/render/SceneDrawLanes.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#if SOKOBAN_ENABLE_DEBUG_UI
#include <imgui.h>
#include <imgui_impl_vulkan.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>

#ifndef SOKOBAN_ENABLE_DEBUG_UI
// Deliberately fatal rather than defaulting to 0. This flag decides whether
// Application and DebugUi declare some of their members, so a translation unit
// that quietly assumed a value would disagree with the rest of the program
// about those class layouts - and link anyway. CMake defines it PUBLIC on
// sokoban_core, so anything linking a Sokoban library already has it.
#error "SOKOBAN_ENABLE_DEBUG_UI must be defined by the build (see CMakeLists.txt)"
#endif

namespace sokoban {
namespace {

// Keep this switch exhaustive so each new UI command has an explicit shading path.
[[nodiscard]] constexpr DrawMaterialMode uiDrawMaterialMode(const UiDrawCommand& command)
{
    switch (command.kind) {
    case UiDrawKind::FontGlyph:
        return DrawMaterialMode::FontGlyph;
    case UiDrawKind::SceneImage:
        return DrawMaterialMode::SceneImage;
    case UiDrawKind::TextureImage:
        return DrawMaterialMode::TextureImage;
    case UiDrawKind::PanelPaper:
        return DrawMaterialMode::PanelArtwork;
    case UiDrawKind::ColorGradient:
        return DrawMaterialMode::UiColorGradient;
    case UiDrawKind::LatticeSurface:
        return DrawMaterialMode::UiLatticeSurface;
    case UiDrawKind::Solid:
        return command.paper == UiPaper::Flat ?
            DrawMaterialMode::Untextured : DrawMaterialMode::UiLatticeSurface;
    case UiDrawKind::Line:
        break;
    }
    return DrawMaterialMode::Untextured;
}

// Include the shadow in the same quad as its face. Keep the UI's layout,
// clipping and interaction coordinates independent of the material.
[[nodiscard]] constexpr float paperPadding(const UiDrawCommand& command)
{
    switch (command.paper) {
    case UiPaper::Sheet:
        return 30.0f * command.paperScale;
    case UiPaper::Focused:
    case UiPaper::Hovered:
    case UiPaper::Raised:
        return 9.0f * command.paperScale;
    case UiPaper::Handle:
    case UiPaper::Strip:
    case UiPaper::Swatch:
        return 6.0f * command.paperScale;
    default:
        return 0.0f;
    }
}

[[nodiscard]] VkRect2D uiScissor(UiRect clip, Vec2 viewport, VkExtent2D target)
{
    // The UI pipeline is single sampled. Keep pixels whose centers fall
    // inside the logical, half-open clip, even when the target is scaled.
    const auto pixelEdge = [](float edge, float logicalExtent, uint32_t targetExtent) {
        const double extent = static_cast<double>(targetExtent);
        const double scaled = static_cast<double>(edge) / logicalExtent * extent;
        return static_cast<int32_t>(std::ceil(std::clamp(scaled, 0.0, extent) - 0.5));
    };
    const int32_t left = pixelEdge(clip.position.x, viewport.x, target.width);
    const int32_t top = pixelEdge(clip.position.y, viewport.y, target.height);
    const int32_t right = pixelEdge(clip.position.x + clip.size.x, viewport.x, target.width);
    const int32_t bottom = pixelEdge(clip.position.y + clip.size.y, viewport.y, target.height);
    return {
        .offset = { left, top },
        .extent = {
            static_cast<uint32_t>(std::max(0, right - left)),
            static_cast<uint32_t>(std::max(0, bottom - top)),
        },
    };
}

[[nodiscard]] Vec3 uiPointToClip(Vec2 point, Vec2 viewport)
{
    return { -1.0f + 2.0f * point.x / viewport.x, 1.0f - 2.0f * point.y / viewport.y, 0.0f };
}

// What ui.frag.glsl and its includes read for each kind of command.
[[nodiscard]] std::array<Vec4, 4> uiPassData(const UiDrawCommand& command, float padding)
{
    std::array<Vec4, 4> data {};
    if (command.kind == UiDrawKind::ColorGradient) {
        std::ranges::transform(command.gradientColors, data.begin(),
            [](Vec3 color) { return toVec4(color, 1.0f); });
    } else {
        const NineSliceDrawData slices = nineSliceDrawData(command.nineSlice, command.rect.size);
        data[0] = slices.sourceBorders;
        data[1] = slices.targetExtentAndSourcePixelScale;
        data[1].w = command.cornerRadius;
        if (command.kind == UiDrawKind::LatticeSurface) {
            data[0] = command.lattice.etching;
            data[1].z = command.lattice.scale;
            data[1].w = static_cast<float>(command.lattice.shape);
        } else if (command.kind == UiDrawKind::PanelPaper) {
            data[1].z = static_cast<float>(command.panelPattern);
        }
    }
    if (command.paper != UiPaper::Flat) {
        data[2] = { static_cast<float>(command.paper), command.paperScale, padding,
            command.kind == UiDrawKind::LatticeSurface ? 1.0f : 0.0f };
    }
    return data;
}

} // namespace

std::optional<VkRect2D> sceneDestination(const UiDrawData& ui, VkExtent2D target)
{
    if (!ui.sceneViewport) {
        return std::nullopt;
    }
    if (ui.viewportSize.x <= 0.0f || ui.viewportSize.y <= 0.0f) {
        return VkRect2D {};
    }
    return uiScissor(*ui.sceneViewport, ui.viewportSize, target);
}

// The game's own UI, and over it the developer's. Nothing is recorded when
// there is neither.
void SceneRecordingSession::recordOverlay(
    const OverlayTarget& target, bool gameUi, bool developerUi)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record UI overlay");
    developerUi = developerUi && SOKOBAN_ENABLE_DEBUG_UI;
    const UiDrawData& ui = inputs_.uiDrawData;
    const bool commands = gameUi && !ui.commands.empty() &&
        ui.viewportSize.x > 0.0f && ui.viewportSize.y > 0.0f;
    const bool labels = gameUi && recorder_.debugLabelFont_ &&
        !inputs_.game.frameData.debugItemLabels.empty();
    if (!commands && !labels && !developerUi) {
        return;
    }
    beginOverlay(target);
    if (commands || labels) {
        const VkRect2D area = wholeArea(target.extent);
        bindPipeline(RenderPipeline::Ui);
        beginGeometry(viewportOver(area), area,
            { .depthTest = false, .depthWrite = false, .depthCompare = VK_COMPARE_OP_ALWAYS });
        if (labels) {
            drawCoordinateLabels(target.extent, sceneDestination(ui, target.extent).value_or(area));
            vkCmdSetScissor(commandBuffer_, 0, 1, &area);
        }
        if (commands) {
            drawGameUi(ui, target.extent);
        }
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    if (developerUi) {
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commandBuffer_);
        boundPipeline_ = RenderPipeline::Count;
    }
#endif
    vkCmdEndRendering(commandBuffer_);
}

void SceneRecordingSession::beginOverlay(const OverlayTarget& target)
{
    if (!target.fresh) {
        // It was last written as a color attachment, by the tonemap or by the
        // upscale's hand-over, and is loaded here.
        vulkanResources::transitionImage(commandBuffer_, target.image, VK_IMAGE_ASPECT_COLOR_BIT,
            vulkanResources::colorWrite, vulkanResources::colorBlend, stats_,
            VK_DEPENDENCY_BY_REGION_BIT);
    }
    const VkRenderingAttachmentInfo color {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = target.view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = target.fresh ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = { .color = { { 0.025f, 0.03f, 0.04f, 1.0f } } },
    };
    const VkRenderingInfo rendering {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = wholeArea(target.extent),
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
    };
    vkCmdBeginRendering(commandBuffer_, &rendering);
    ++stats_.renderPasses;
}

// The commands in order. Neighbours that share a clip go out as one draw.
void SceneRecordingSession::drawGameUi(const UiDrawData& ui, VkExtent2D target)
{
    QuadRun run(*this);
    std::optional<UiRect> clip;
    bool visible = true;
    for (const UiDrawCommand& command : ui.commands) {
        if (command.clip != clip) {
            run.flush();
            clip = command.clip;
            const VkRect2D scissor =
                clip ? uiScissor(*clip, ui.viewportSize, target) : wholeArea(target);
            visible = scissor.extent.width > 0 && scissor.extent.height > 0;
            if (visible) {
                vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
            }
        }
        if (visible) {
            run.add(writeUiCommand(command, ui.viewportSize));
        }
    }
    run.flush();
}

// The cells of items the developer tools name, above them. They are placed in
// pixels of the target and cut to the part of it that shows the scene.
void SceneRecordingSession::drawCoordinateLabels(VkExtent2D target, const VkRect2D& sceneArea)
{
    const VulkanSceneRecorder::DebugLabelFont& font = *recorder_.debugLabelFont_;
    if (sceneArea.extent.width == 0 || sceneArea.extent.height == 0 || font.pixelHeight <= 0.0f) {
        return;
    }
    constexpr float fontSize = 32.0f;
    const float scale = fontSize / font.pixelHeight;
    const float height = font.lineHeight * scale;
    const Vec4 area = toVec4(sceneArea);
    const Vec2 viewport = toVec2(target);
    const PreparedRenderScene& scene = inputs_.game.prepared;
    const Mat4 clipFromWorld = isoClipFromWorld(scene.isoLayout, scene.renderExtent);
    vkCmdSetScissor(commandBuffer_, 0, 1, &sceneArea);
    QuadRun run(*this);
    for (const RenderFrameData::DebugItemLabel& label : inputs_.game.frameData.debugItemLabels) {
        const Vec4 clip = transform(clipFromWorld, toVec4(label.position, 1.0f));
        if (clip.w <= 0.00001f || clip.z < 0.0f || clip.z > clip.w ||
            std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w) {
            continue;
        }
        const Vec2 anchor {
            area.x + (clip.x / clip.w * 0.5f + 0.5f) * area.z,
            area.y + (0.5f - clip.y / clip.w * 0.5f) * area.w,
        };
        std::array<char, RenderFrameData::DebugItemLabel::textCapacity> text {};
        std::snprintf(text.data(), text.size(), "(%d, %d, %d)",
            label.cell.x, label.cell.y, label.cell.z);
        const std::string_view characters(text.data());
        float width = 0.0f;
        for (const char character : characters) {
            width += font.glyph(character).advance * scale;
        }
        const Vec2 position { anchor.x - width * 0.5f, anchor.y - height - 12.0f };
        run.add(writeUiCommand({
            .rect = { position - Vec2 { 8.0f, 4.0f }, { width + 16.0f, height + 8.0f } },
            .color = { 0.01f, 0.015f, 0.02f, 0.9f },
        }, viewport));
        Vec2 pen { position.x, position.y + font.ascent * scale };
        for (const char character : characters) {
            const FontGlyph& glyph = font.glyph(character);
            if (glyph.size.x > 0.0f && glyph.size.y > 0.0f) {
                run.add(writeUiCommand({
                    .kind = UiDrawKind::FontGlyph,
                    .rect = { pen + glyph.offset * scale, glyph.size * scale },
                    .uvRect = glyph.uv,
                    .color = { 1.0f, 1.0f, 1.0f, 1.0f },
                }, viewport));
            }
            pen.x += glyph.advance * scale;
        }
    }
    run.flush();
}

uint32_t SceneRecordingSession::writeUiCommand(const UiDrawCommand& command, Vec2 viewport)
{
    const bool solid = command.kind == UiDrawKind::Solid;
    std::array<Vec3, 4> corners;
    if (command.kind == UiDrawKind::Line) {
        std::ranges::transform(command.lineCorners, corners.begin(),
            [viewport](Vec2 point) { return uiPointToClip(point, viewport); });
        return writeFlatQuad(corners, command.color);
    }
    const float padding = paperPadding(command);
    const Vec3 low = uiPointToClip(command.rect.position - Vec2 { padding, padding }, viewport);
    const Vec3 high = uiPointToClip(
        command.rect.position + command.rect.size + Vec2 { padding, padding }, viewport);
    corners = { low, Vec3 { high.x, low.y, 0.0f }, high, Vec3 { low.x, high.y, 0.0f } };
    if (solid && command.paper == UiPaper::Flat && command.cornerRadius <= 0.0f) {
        return writeFlatQuad(corners, command.color);
    }
    const Vec2 uvSpan = solid ? Vec2 { 1.0f, 1.0f } : command.uvRect.size;
    countQuad();
    return writeDrawInstance({
        .vertices = quadVertices(corners, clipSpaceQuad),
        .passData = uiPassData(command, padding),
        .color = command.color,
        .shadowOptions = command.effectOptions,
        .materialOptions = { 0.0f, uvSpan.x, uvSpan.y, 0.0f },
        .gridColor = { command.uvRect.position.x, command.uvRect.position.y, 0.0f, 0.0f },
        .textureOptions = {
            shaderValue(uiDrawMaterialMode(command)),
            static_cast<float>(
                command.outlineGlyph ? command.glyphCurveOffset : command.texture.value),
            command.outlineGlyph ? 1.0f : 0.0f,
            1.0f,
        },
    });
}

} // namespace sokoban
