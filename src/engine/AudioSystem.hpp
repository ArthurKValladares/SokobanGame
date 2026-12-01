#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/AudioConfig.hpp"
#include "engine/AtmosphericAudio.hpp"
#include "engine/GameplaySound.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

#if SOKOBAN_ENABLE_TEST_HOOKS
namespace audioTest {
struct NoDevice { };

struct VoiceSnapshot {
    bool occupied = false;
    std::uint64_t request = 0;
    std::uint64_t startFrame = 0;
    std::uint64_t cursorFrame = 0;
    float volume = 0.0f;
    SoundSource source;
};
} // namespace audioTest
#endif

// Pure footstep timing: while walking, one footstep is due immediately and
// then one per interval. Stopping resets the phase so the next walk starts
// with an immediate step. Kept free of audio dependencies so it is testable.
struct FootstepCadence {
    float intervalSeconds = config::footstepIntervalSeconds;

    // Returns the number of footsteps due this frame (usually 0 or 1; capped
    // so a frame hitch cannot queue a burst).
    [[nodiscard]] int update(float dt, bool walking)
    {
        if (!walking || !(dt > 0.0f) || !std::isfinite(dt)) {
            walking_ = false;
            timer_ = 0.0f;
            return 0;
        }

        const float interval = std::max(
            intervalSeconds,
            config::minimumFootstepIntervalSeconds);
        if (!walking_) {
            walking_ = true;
            timer_ = interval;
            return 1;
        }

        timer_ -= dt;
        int due = 0;
        while (timer_ <= 0.0f &&
            due < config::maximumFootstepsPerUpdate) {
            ++due;
            timer_ += interval;
        }
        if (timer_ <= 0.0f) {
            // A hitch larger than the burst cap covers must not become a
            // catch-up barrage afterwards; drop the remaining debt.
            timer_ = interval;
        }
        return due;
    }

private:
    bool walking_ = false;
    float timer_ = 0.0f;
};

// Sound-effect playback built on miniaudio. Owns the audio device/engine and
// the gameplay footstep orchestration. Construction never throws: if no audio
// device is available the system degrades to silence and
// reports available() == false.
class AudioSystem {
public:
    // audioRoot is the staged runtime content directory. Manifest sound sets
    // and per-level music entries are loaded relative to it. The manifest must
    // outlive this object.
    AudioSystem(std::filesystem::path audioRoot, const AssetManifest& manifest);
#if SOKOBAN_ENABLE_TEST_HOOKS
    // Runs the same loaders and playback paths, with deterministic offline PCM
    // rendering instead of an output device.
    AudioSystem(std::filesystem::path audioRoot, const AssetManifest& manifest,
        audioTest::NoDevice);
    [[nodiscard]] std::vector<float> renderFramesForTest(std::size_t frameCount);
    [[nodiscard]] std::vector<audioTest::VoiceSnapshot> voicesForTest(
        std::string_view soundSetName) const;
    [[nodiscard]] bool loopRequestedForTest(std::string_view soundSetName) const;
    [[nodiscard]] int activeMusicForTest() const;
    [[nodiscard]] std::uint64_t musicCursorForTest() const;
#endif
    ~AudioSystem();

    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    // Advances gameplay audio. playerWalking enables only the grounded cadence
    // fallback; pose contacts use playFootstep directly. pushingStone means an
    // actual stone is scraping ground, independently of its movement cause.
    // Its random drag loop fades out when contact ends. Cart/elevator loops follow
    // travel and fade out while stationary or when gameplay is suspended.
    // An absent listener (menus, transitions, editor, suspension) stops ambient
    // loops. Distance uses grid units, including vertical separation.
    void update(float dt, bool playerWalking, bool pushingStone,
        bool minecartMoving = false, bool elevatorMoving = false,
        std::optional<Vec3> atmosphereListener = std::nullopt,
        MovementLoopState movementLoops = {});
    // Rebuild emitters, stop world effects, and retain marked reward tails.
    void setAtmosphericLevel(const Level& level);

    // Plays a decoded, non-looping variation from a manifest sound set. Delay
    // aligns turret audio with the scheduled muzzle effect. Footstep and
    // stone-drag and atmospheric sets are reserved for their orchestrators.
    void playOneShot(std::string_view soundSetName, float delaySeconds = 0.0f,
        const SoundSource& source = {});
    // Animation contact events and the cadence fallback share the bounded
    // footstep pool. Source metadata is retained for later mix policies.
    void playFootstep(const SoundSource& source = {});
    // Cancels every effect and delayed reservation, including reward tails,
    // after rewind/restart. Music and loops keep their separate fade paths.
    void stopOneShots();
    // One shared loop per set stays phase-continuous while any matching
    // platform moves, or for a family of atmospheric tiles. Gain multiplies
    // the set/SFX volumes and stays intact when those settings change.
    // Stopping and restarting use short click-free fades.
    void setLoopingSound(std::string_view soundSetName, bool playing, float gain = 1.0f);

#if SOKOBAN_ENABLE_DEBUG_UI
    // Auditions an editor selection through this engine, without requiring
    // the file or set to be present in the loaded gameplay manifest.
    [[nodiscard]] bool previewSoundFile(
        const std::filesystem::path& file, float volume, std::string& error);
    void stopSoundPreview();
    [[nodiscard]] bool soundPreviewPlaying() const;
#endif

    // The selected character's soundtrack overrides the level soundtrack.
    // Selection changes crossfade; repeated requests keep the loop's phase.
    // With neither character nor level music, the current track fades out.
    void playMusicForLevel(
        int level, std::optional<CharacterType> activeCharacter = std::nullopt);

    void setMasterVolume(float volume);
    [[nodiscard]] float masterVolume() const { return masterVolume_; }
    void setMusicVolume(float volume);
    [[nodiscard]] float musicVolume() const { return musicVolume_; }
    void setSoundVolume(float volume);
    [[nodiscard]] float soundVolume() const { return soundVolume_; }
    void setFootstepVolume(float volume);
    [[nodiscard]] float footstepVolume() const { return footstepVolume_; }
    void setStoneDragVolume(float volume);
    [[nodiscard]] float stoneDragVolume() const { return stoneDragVolume_; }
    void setFootstepIntervalSeconds(float seconds);
    [[nodiscard]] float footstepIntervalSeconds() const { return cadence_.intervalSeconds; }
    // Re-reads volumes and atmospheric settings (Debug hot reload
    // after AssetManifest::adoptLiveFields).
    void applyManifestVolumes();
    [[nodiscard]] bool available() const;
    // Seed variation selection before a fresh route issues playback requests.
    void setRandomSeed(uint32_t seed);

private:
    struct EngineHandle;

    AudioSystem(std::filesystem::path audioRoot, const AssetManifest& manifest,
        bool noDevice);
    void startStoneDrag();
    void stopStoneDrag();
    void stopOneShots(bool worldOnly);

    std::unique_ptr<EngineHandle> engine_;
    std::filesystem::path audioRoot_;
    const AssetManifest* manifest_ = nullptr;
    std::mt19937 random_;
    FootstepCadence cadence_;
    AtmosphericAudio atmosphere_;
    float masterVolume_ = config::masterVolume;
    float musicVolume_ = config::musicVolume;
    float soundVolume_ = config::soundVolume;
    // Seeded from the manifest's sound-set volumes in the constructor.
    float footstepVolume_ = 1.0f;
    float stoneDragVolume_ = 1.0f;
    int lastDragIndex_ = -1;
    bool pushing_ = false;
};

#if SOKOBAN_ENABLE_TEST_HOOKS
namespace audioTest {

// Runs the startup sound-set loader with no hardware output device.
[[nodiscard]] std::size_t loadStartupSounds(
    const std::filesystem::path& audioRoot,
    const std::vector<std::string>& fileNames, bool streamed);

} // namespace audioTest
#endif

} // namespace sokoban
