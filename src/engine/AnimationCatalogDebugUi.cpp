#include "engine/AnimationCatalogDebugUi.hpp"

#include "engine/AnimationCatalogEditor.hpp"
#include "engine/AnimationPreviewDebugUi.hpp"
#include "engine/AssetManifest.hpp"
#include "engine/DebugUiColors.hpp"
#include "engine/DebugUiWidgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

namespace sokoban {
namespace {

RenderModel previewModelForUse(AnimationUse use, const AssetManifest& manifest)
{
    switch (use) {
    case AnimationUse::PlayerPull:
        return manifest.characterModel(CharacterType::Thief);
    case AnimationUse::EnemyIdle:
    case AnimationUse::EnemyAttack:
    case AnimationUse::EditorEnemyIdle:
    case AnimationUse::ThumbnailEnemyIdle:
        return manifest.enemyModel();
    default:
        return manifest.playerModel();
    }
}

const char* useLabel(std::size_t index)
{
    return animationUseDefinitions()[index].label.data();
}

bool speedSlider(const char* label, float& speed)
{
    ImGui::SetNextItemWidth(220.0f);
    return ImGui::SliderFloat(label, &speed, 0.1f, 4.0f, "%.2fx");
}

} // namespace

struct AnimationCatalogDebugUi::Context {
    AnimationCatalogEditor& editor;
    const AssetManifest& manifest;
    AnimationPreviewDebugUi& preview;
    VulkanRenderer& renderer;
    bool changed = false;

    [[nodiscard]] const AnimationCatalog& catalog() const { return editor.catalog(); }
};

void AnimationCatalogDebugUi::drawClipSpeeds(Context& context)
{
    ImGui::TextDisabled("Applied everywhere the clip is used. Effective speed is global x use.");
    const auto& animations = context.manifest.animations();
    for (std::size_t index = 0; index < animations.size(); ++index) {
        const RenderAnimation animation { static_cast<uint32_t>(index + 1) };
        float speed = context.catalog().globalSpeed(animation);
        ImGui::PushID(static_cast<int>(index));
        if (speedSlider(animations[index].name.c_str(), speed)) {
            context.editor.setGlobalSpeed(animation, speed);
            context.changed = true;
        }
        ImGui::PopID();
    }
}

void AnimationCatalogDebugUi::drawUses(Context& context)
{
    ImGui::TextDisabled("Every semantic use declared by code must have exactly one catalog row.");
    const auto& animations = context.manifest.animations();
    for (const AnimationUseDefinition& definition : animationUseDefinitions()) {
        ImGui::PushID(static_cast<int>(definition.use));
        debugUi::text(definition.label);
        const std::size_t selected = context.catalog().animation(definition.use).index();
        ImGui::SetNextItemWidth(260.0f);
        const auto nameOf = [&](std::size_t index) { return animations[index].name.c_str(); };
        if (const auto clicked = debugUi::combo("Clip", nameOf(selected), animations.size(), selected, nameOf)) {
            context.editor.setUseAnimation(definition.use, { static_cast<uint32_t>(*clicked + 1) });
            context.preview.clearCatalogPreview(context.renderer);
            context.changed = true;
        }
        float speed = context.catalog().useSpeed(definition.use);
        if (speedSlider("Use Speed", speed)) {
            context.editor.setUseSpeed(definition.use, speed);
            context.changed = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("Effective %.2fx", context.catalog().effectiveSpeed(definition.use));
        ImGui::Separator();
        ImGui::PopID();
    }
}

// Lines the preview up on the event's frame.
void AnimationCatalogDebugUi::openEvent(
    Context& context, AnimationUse use, const AnimationCatalog::TimelineEvent* event)
{
    editingEvent_ = true;
    originalEventId_ = event != nullptr ? event->id : "";
    std::snprintf(eventName_, sizeof(eventName_), "%s", event != nullptr ? event->id.c_str() : "event");
    const float time = event != nullptr ? event->normalizedTime : 0.0f;
    const RenderAnimation animation = context.catalog().animation(use);
    if (!context.preview.previewCatalogAnimation(
            previewModelForUse(use, context.manifest), animation, context.manifest, context.renderer)) {
        return;
    }
    const float duration = context.preview.catalogDurationSeconds();
    if (std::abs(duration - context.catalog().clipDuration(animation)) > 0.0001f) {
        context.editor.setClipDuration(animation, duration);
        context.changed = true;
    }
    context.preview.setCatalogNormalizedTime(time);
}

void AnimationCatalogDebugUi::closeEvent(Context& context)
{
    editingEvent_ = false;
    originalEventId_.clear();
    context.preview.clearCatalogPreview(context.renderer);
}

void AnimationCatalogDebugUi::drawEvents(Context& context, AnimationUse use)
{
    const auto events = context.catalog().events(use);
    if (events.empty()) ImGui::TextDisabled("No events attached to this animation.");
    for (std::size_t index = 0; index < events.size(); ++index) {
        ImGui::PushID(static_cast<int>(index));
        debugUi::text(events[index].id);
        ImGui::SameLine(260.0f);
        if (ImGui::Button("Edit")) openEvent(context, use, &events[index]);
        ImGui::PopID();
    }
    if (ImGui::Button("Add New Event")) openEvent(context, use, nullptr);
}

void AnimationCatalogDebugUi::drawStartGate(Context& context, AnimationUse use)
{
    ImGui::SeparatorText("Start Gate");
    const auto& gate = context.catalog().startGate(use);
    if (gate) {
        ImGui::Text("Waiting for %s / %s", animationUseId(gate->sourceUse).data(), gate->eventId.c_str());
    } else {
        ImGui::TextDisabled("Starts immediately");
    }

    const auto uses = animationUseDefinitions();
    if (const auto clicked = debugUi::combo("Source Use", useLabel(gateSourceUse_), uses.size(), gateSourceUse_,
            [&](std::size_t index) {
                return context.catalog().events(uses[index].use).empty() ? nullptr : useLabel(index);
            })) {
        gateSourceUse_ = *clicked;
        gateEvent_ = 0;
    }
    const AnimationUse source = uses[gateSourceUse_].use;
    const auto events = context.catalog().events(source);
    gateEvent_ = events.empty() ? 0 : std::min(gateEvent_, events.size() - 1);
    if (const auto clicked = debugUi::combo("Source Event",
            events.empty() ? "No events" : events[gateEvent_].id.c_str(), events.size(), gateEvent_,
            [&](std::size_t index) { return events[index].id.c_str(); })) {
        gateEvent_ = *clicked;
    }
    const bool hasGate = gate.has_value();
    if (debugUi::button("Set Start Gate", !events.empty())) {
        context.editor.setStartGate(use, AnimationCatalog::EventGate {
            .sourceUse = source,
            .eventId = events[gateEvent_].id,
        });
        context.changed = true;
    }
    ImGui::SameLine();
    if (debugUi::button("Clear Start Gate", hasGate)) {
        context.editor.setStartGate(use, std::nullopt);
        context.changed = true;
    }
}

void AnimationCatalogDebugUi::drawEventEditor(Context& context, AnimationUse use)
{
    if (ImGui::Button("Back to Events")) closeEvent(context);
    ImGui::SameLine();
    ImGui::TextDisabled("%.3fs source clip", context.catalog().clipDuration(context.catalog().animation(use)));

    const auto events = context.catalog().events(use);
    context.preview.drawCatalogPreview(events);

    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputText("Event Name", eventName_, sizeof(eventName_));
    const bool duplicateName = std::ranges::any_of(events, [&](const AnimationCatalog::TimelineEvent& event) {
        return event.id == eventName_ && event.id != originalEventId_;
    });
    ImGui::SameLine();
    if (debugUi::button("Add at Cursor",
            eventName_[0] != '\0' && !duplicateName && context.preview.catalogDurationSeconds() > 0.0f) &&
        context.editor.commitTimelineEvent(
            use, originalEventId_, eventName_, context.preview.catalogNormalizedTime())) {
        context.changed = true;
        closeEvent(context);
    }
    if (duplicateName) {
        ImGui::TextColored(debugUiColors::warning(), "An event with this name already exists.");
    }
    if (!originalEventId_.empty() && ImGui::Button("Delete Event")) {
        context.editor.removeTimelineEvent(use, originalEventId_);
        context.changed = true;
        closeEvent(context);
    }
}

void AnimationCatalogDebugUi::drawTimeline(Context& context)
{
    const auto uses = animationUseDefinitions();
    if (const auto clicked = debugUi::combo("Use", useLabel(timelineUse_), uses.size(), timelineUse_, useLabel)) {
        timelineUse_ = *clicked;
        gateEvent_ = 0;
        closeEvent(context);
    }
    const AnimationUse use = uses[timelineUse_].use;
    if (editingEvent_) {
        drawEventEditor(context, use);
    } else {
        drawEvents(context, use);
        drawStartGate(context, use);
    }
}

bool AnimationCatalogDebugUi::draw(
    AnimationCatalogEditor& editor,
    const AssetManifest& manifest,
    AnimationPreviewDebugUi& preview,
    VulkanRenderer& renderer)
{
    Context context { editor, manifest, preview, renderer };
    if (ImGui::Button("Save Animation Catalog")) (void)editor.save(manifest);
    ImGui::SameLine();
    if (ImGui::Button("Reload Catalog") && editor.reload(manifest)) {
        preview.clearCatalogPreview(renderer);
        context.changed = true;
    }
    ImGui::SameLine();
    debugUi::note(editor.dirty() ? "Unsaved changes" : "Saved");
    if (!editor.status().empty()) debugUi::paragraph(editor.status());

    const auto section = [](const char* label) {
        return ImGui::CollapsingHeader(label, ImGuiTreeNodeFlags_DefaultOpen);
    };
    if (section("Global Clip Speeds")) drawClipSpeeds(context);
    if (section("Animation Uses")) drawUses(context);
    if (section("Timeline Events")) drawTimeline(context);
    if (section("Animation Preview")) preview.draw(renderer, manifest);
    return context.changed;
}

} // namespace sokoban
