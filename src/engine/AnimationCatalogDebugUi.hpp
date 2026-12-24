#pragma once

#include "engine/AnimationCatalog.hpp"

#include <cstddef>
#include <string>

namespace sokoban {

class AnimationCatalogEditor;
class AnimationPreviewDebugUi;
class AssetManifest;
class VulkanRenderer;

class AnimationCatalogDebugUi {
public:
    // Returns true when the live catalog changed.
    bool draw(
        AnimationCatalogEditor& editor,
        const AssetManifest& manifest,
        AnimationPreviewDebugUi& preview,
        VulkanRenderer& renderer);

private:
    struct Context;

    static void drawClipSpeeds(Context& context);
    static void drawUses(Context& context);
    void drawTimeline(Context& context);
    // The first page of a use's timeline: its events and its start gate.
    void drawEvents(Context& context, AnimationUse use);
    void drawStartGate(Context& context, AnimationUse use);
    // The other page: one event's name and place, a new one's without `event`.
    void openEvent(Context& context, AnimationUse use, const AnimationCatalog::TimelineEvent* event);
    void drawEventEditor(Context& context, AnimationUse use);
    void closeEvent(Context& context);

    // Indices into animationUseDefinitions().
    std::size_t timelineUse_ = 6;
    std::size_t gateSourceUse_ = 6;
    std::size_t gateEvent_ = 0;
    bool editingEvent_ = false;
    // Empty while a new event is made.
    std::string originalEventId_;
    char eventName_[64] {};
};

} // namespace sokoban
