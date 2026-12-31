#include "engine/PresentationTransactionBuilder.hpp"
#include "engine/AnimationCatalog.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace sokoban {
namespace {

ActionAnimationTrack* findTrack(
    std::vector<ActionAnimationTrack>& tracks,
    EntityTarget target)
{
    const auto found = std::ranges::find(tracks, target, &ActionAnimationTrack::target);
    return found == tracks.end() ? nullptr : &*found;
}

} // namespace

void PresentationTransactionBuilder::addMotion(ActionMotionTrack motion)
{
    motion.startSeconds = std::max(motion.startSeconds, 0.0f);
    motion.durationSeconds = std::max(motion.durationSeconds, 0.0f);
    motions_.push_back(motion);
}

void PresentationTransactionBuilder::setInitialAnimation(
    EntityTarget target,
    AnimationUse use,
    float clipTimeSeconds)
{
    if (ActionAnimationTrack* track = findTrack(initialTracks_, target)) {
        track->initialUse = use;
        track->initialClipTimeSeconds = std::max(clipTimeSeconds, 0.0f);
        return;
    }
    initialTracks_.push_back({
        .target = target,
        .initialUse = use,
        .initialClipTimeSeconds = std::max(clipTimeSeconds, 0.0f),
    });
}

PresentationTransactionBuilder::AnimationIntentId
PresentationTransactionBuilder::addAnimation(AnimationIntent intent)
{
    intent.earliestStartSeconds = std::max(intent.earliestStartSeconds, 0.0f);
    intent.clipStartSeconds = std::max(intent.clipStartSeconds, 0.0f);
    animationIntents_.push_back(std::move(intent));
    return animationIntents_.size() - 1;
}

bool PresentationTransactionBuilder::startAfterCatalogEvent(
    AnimationIntentId dependent,
    AnimationIntentId source)
{
    if (catalog_ == nullptr || dependent >= animationIntents_.size() ||
        source >= animationIntents_.size()) {
        return false;
    }
    const auto& gate = catalog_->startGate(animationIntents_[dependent].use);
    if (!gate || gate->sourceUse != animationIntents_[source].use) {
        return false;
    }
    return startAfterEvent(dependent, source, gate->eventId);
}

bool PresentationTransactionBuilder::startAfterEvent(
    AnimationIntentId dependent,
    AnimationIntentId source,
    std::string eventId)
{
    if (dependent >= animationIntents_.size() ||
        source >= animationIntents_.size() || eventId.empty()) {
        return false;
    }
    animationIntents_[dependent].startsAfter = EventDependency {
        .source = source,
        .eventId = std::move(eventId),
    };
    return true;
}

float PresentationTransactionBuilder::startOf(AnimationIntentId id, std::size_t dependents) const
{
    if (dependents == animationIntents_.size()) {
        throw std::runtime_error("presentation animation dependencies contain a cycle");
    }
    const AnimationIntent& intent = animationIntents_[id];
    if (!intent.startsAfter) return intent.earliestStartSeconds;
    const AnimationIntentId sourceId = intent.startsAfter->source;
    const float sourceStart = startOf(sourceId, dependents + 1);
    const AnimationUse sourceUse = animationIntents_[sourceId].use;
    const float speed = catalog_ ? catalog_->effectiveSpeed(sourceUse) : 0.0f;
    const float eventTime = speed > 0.0f
        ? catalog_->eventSourceTime(sourceUse, intent.startsAfter->eventId) / speed : 0.0f;
    return std::max(intent.earliestStartSeconds, sourceStart + eventTime);
}

ActionPresentationTimeline PresentationTransactionBuilder::build() const
{
    ActionPresentationTimeline result {
        .motions = motions_,
        .animations = initialTracks_,
    };
    for (const ActionMotionTrack& motion : result.motions) {
        result.durationSeconds = std::max(
            result.durationSeconds,
            motion.startSeconds + motion.durationSeconds);
    }

    for (AnimationIntentId id = 0; id < animationIntents_.size(); ++id) {
        const AnimationIntent& intent = animationIntents_[id];
        float duration = intent.durationSeconds.value_or(0.0f);
        if (!intent.durationSeconds && catalog_ != nullptr) {
            const float speed = catalog_->effectiveSpeed(intent.use);
            if (speed > 0.0f) {
                duration = catalog_->clipDuration(catalog_->animation(intent.use)) /
                    speed;
            }
        }
        if (duration <= 0.0f) {
            continue;
        }
        ActionAnimationTrack* track = findTrack(result.animations, intent.target);
        if (track == nullptr) {
            result.animations.push_back({
                .target = intent.target,
                .initialUse = intent.completionUse,
            });
            track = &result.animations.back();
        }
        const float start = startOf(id);
        track->segments.push_back({
            .use = intent.use,
            .completionUse = intent.completionUse,
            .fallbackUse = intent.fallbackUse,
            .startSeconds = start,
            .durationSeconds = duration,
            .clipStartSeconds = intent.clipStartSeconds,
            .clipSpeedup = intent.clipSpeedup,
            .loops = intent.loops,
        });
        result.durationSeconds = std::max(result.durationSeconds, start + duration);
    }
    for (ActionAnimationTrack& track : result.animations) {
        std::ranges::stable_sort(
            track.segments,
            {},
            &ActionAnimationSegment::startSeconds);
    }
    return result;
}

void endTimelineAt(ActionPresentationTimeline& timeline, float seconds)
{
    const auto starts = [&](const auto& track) { return track.startSeconds >= seconds - timelineEpsilon; };
    std::erase_if(timeline.motions, starts);
    std::erase_if(timeline.controls, starts);
    const auto partBefore = [&](const auto& track) {
        const float end = track.startSeconds + track.durationSeconds;
        return end <= seconds + timelineEpsilon ? 1.0f : (seconds - track.startSeconds) / track.durationSeconds;
    };
    for (ActionMotionTrack& motion : timeline.motions) {
        const float part = partBefore(motion);
        if (part >= 1.0f) continue;
        if (!motion.teleport) motion.to = motion.from + (motion.to - motion.from) * part;
        motion.durationSeconds *= part;
    }
    for (ActionControlTrack& control : timeline.controls) {
        const float part = partBefore(control);
        if (part >= 1.0f) continue;
        control.to = control.from + (control.to - control.from) * part;
        control.durationSeconds *= part;
    }
    for (ActionAnimationTrack& track : timeline.animations) {
        std::erase_if(track.segments, starts);
        for (ActionAnimationSegment& segment : track.segments) segment.durationSeconds *= partBefore(segment);
    }
    timeline.durationSeconds = std::min(timeline.durationSeconds, seconds);
}

ActionPresentationTimeline concatenateTimelines(
    ActionPresentationTimeline earlier,
    const ActionPresentationTimeline& later,
    float offsetSeconds)
{
    const float offset = std::max(offsetSeconds, 0.0f);
    earlier.durationSeconds =
        std::max(earlier.durationSeconds, offset + later.durationSeconds);

    for (const ActionMotionTrack& motion : later.motions) {
        ActionMotionTrack shifted = motion;
        shifted.startSeconds += offset;
        earlier.motions.push_back(shifted);
    }

    for (const ActionControlTrack& control : later.controls) {
        ActionControlTrack shifted = control;
        shifted.startSeconds += offset;
        earlier.controls.push_back(shifted);
    }

    for (ActionOverturnTrack track : later.overturned) {
        track.startSeconds += offset;
        earlier.overturned.push_back(track);
    }

    for (const ActionAnimationTrack& track : later.animations) {
        const auto existing = std::ranges::find(
            earlier.animations, track.target, &ActionAnimationTrack::target);
        // A target the earlier half never mentioned brings its own initial
        // pose; one it did keeps the pose it started from, or reversing the
        // joined timeline would begin from the wrong frame.
        ActionAnimationTrack& into = existing == earlier.animations.end()
            ? earlier.animations.emplace_back(ActionAnimationTrack {
                  .target = track.target,
                  .initialUse = track.initialUse,
                  .initialClipTimeSeconds = track.initialClipTimeSeconds,
                  .segments = {},
              })
            : *existing;
        for (const ActionAnimationSegment& segment : track.segments) {
            ActionAnimationSegment shifted = segment;
            shifted.startSeconds += offset;
            // Independently built legs all start from the actor's phase at
            // transaction creation. When adjacent legs play the same loop,
            // stitch them into one clock before recording the immutable
            // timeline. This covers slides and folded consequences without
            // teaching either mechanic about feet, gaits, or clip lengths.
            if (shifted.loops && !into.segments.empty()) {
                const ActionAnimationSegment& previous =
                    into.segments.back();
                const float previousEnd =
                    previous.startSeconds + previous.durationSeconds;
                constexpr float adjacencyEpsilon = 0.0001f;
                if (previous.loops && previous.use == shifted.use &&
                    std::abs(previousEnd - shifted.startSeconds) <
                        adjacencyEpsilon) {
                    shifted.clipStartSeconds =
                        previous.clipTimeAfter(previous.durationSeconds);
                }
            }
            into.segments.push_back(shifted);
        }
    }
    return earlier;
}

} // namespace sokoban
