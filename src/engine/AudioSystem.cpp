#include "engine/AudioSystem.hpp"

#include "engine/Log.hpp"
#include "engine/PathText.hpp"

#include "miniaudio.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sokoban {
namespace {

// Short fades hide the click of starting/stopping the drag loop mid-waveform.
constexpr unsigned int dragFadeInMilliseconds = 15;
constexpr unsigned int dragFadeOutMilliseconds = 40;

constexpr unsigned int musicCrossfadeMilliseconds = 600;

struct OneShotVoice {
    // Each slot has a cursor for each variation. These copies share the
    // resource manager's decoded PCM; none is initialized during playback.
    std::vector<ma_sound> sounds;
    std::vector<int> loaded;
    int activeVariation = -1;
    ma_uint64 startFrame = 0;
    std::uint64_t request = 0;
    float intensity = 1.0f;
    SoundSource source;
};

struct OneShotPool {
    std::array<OneShotVoice, config::maximumOneShotVoicesPerSet> voices;
    std::uint64_t nextRequest = 1;
    int lastPlayed = -1;
};

} // namespace

struct AudioSystem::EngineHandle {
    struct OneShotSoundSet {
        std::string name;
        float volume = 1.0f;
        std::vector<ma_sound> sounds;
        std::vector<int> loaded;
        OneShotPool pool;
        int activeLoop = -1;
        bool loopRequested = false;
        float loopGain = 1.0f;
        std::optional<AssetManifest::Atmosphere> atmosphere;
    };

    ma_engine engine {};
    bool engineInitialized = false;
    bool noDevice = false;
    // Fully decoded at load; addresses must stay stable after init, so the
    // vector is sized once and never reallocated.
    std::vector<ma_sound> footstepSounds;
    std::vector<int> loadedFootsteps;
    OneShotPool footstepPool;
    std::vector<ma_sound> stoneDragSounds;
    std::vector<int> loadedStoneDrags;
    int activeStoneDrag = -1;
    std::vector<OneShotSoundSet> oneShotSoundSets;
    std::vector<ma_sound> musicSounds;
    std::vector<int> loadedMusic;
    int activeMusic = -1;
#if SOKOBAN_ENABLE_DEBUG_UI
    ma_sound previewSound {};
    bool previewInitialized = false;
    float previewVolume = 1.0f;
#endif
};

namespace {

ma_result initSoundFromPath(
    ma_engine& engine, const std::filesystem::path& path,
    ma_uint32 flags, ma_sound& sound)
{
#ifdef _WIN32
    return ma_sound_init_from_file_w(
        &engine, path.c_str(), flags, nullptr, nullptr, &sound);
#else
    return ma_sound_init_from_file(
        &engine, path.c_str(), flags, nullptr, nullptr, &sound);
#endif
}

void loadSoundSet(
    ma_engine& engine,
    const std::filesystem::path& audioRoot,
    const std::vector<std::string>& fileNames,
    std::vector<ma_sound>& sounds,
    std::vector<int>& loaded,
    ma_uint32 flags)
{
    // Addresses must stay stable after init, so the vector is sized once and
    // never reallocated.
    const size_t count = fileNames.size();
    sounds.resize(count);
    for (size_t i = 0; i < count; ++i) {
        const std::string& file = fileNames[i];
        const std::filesystem::path path =
            audioRoot / std::u8string(file.begin(), file.end());
        const ma_result result = initSoundFromPath(engine, path, flags, sounds[i]);
        if (result == MA_SUCCESS) {
            loaded.push_back(static_cast<int>(i));
        } else {
            log::warning(log::Category::Audio)
                << "Audio: failed to load " << pathText(path)
                << " (" << ma_result_description(result) << ')';
        }
    }
}

void initializePool(ma_engine& engine, const std::vector<ma_sound>& originals,
    const std::vector<int>& loaded, OneShotPool& pool)
{
    if (loaded.empty()) {
        return;
    }
    for (auto& voice : pool.voices) {
        voice.sounds.resize(originals.size());
        voice.loaded.reserve(loaded.size());
        for (const int index : loaded) {
            const auto slot = static_cast<std::size_t>(index);
            const auto result = ma_sound_init_copy(&engine, &originals[slot],
                MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &voice.sounds[slot]);
            if (result == MA_SUCCESS) {
                voice.loaded.push_back(index);
            } else {
                log::warning(log::Category::Audio)
                    << "Audio: failed to allocate playback voice ("
                    << ma_result_description(result) << ')';
            }
        }
    }
}

void uninitializePool(OneShotPool& pool)
{
    for (auto& voice : pool.voices) {
        for (const int index : voice.loaded) {
            ma_sound_uninit(&voice.sounds[static_cast<std::size_t>(index)]);
        }
    }
}

void stopPool(OneShotPool& pool, bool worldOnly)
{
    for (auto& voice : pool.voices) {
        if (voice.activeVariation >= 0 &&
            (!worldOnly || !voice.source.survivesWorldChange)) {
            auto& sound = voice.sounds[static_cast<std::size_t>(voice.activeVariation)];
            ma_sound_stop(&sound);
            ma_sound_reset_start_time(&sound);
            ma_sound_reset_stop_time_and_fade(&sound);
            voice.activeVariation = -1;
            voice.startFrame = 0;
            voice.source = {};
        }
    }
}

bool voiceOccupied(const OneShotVoice& voice, ma_uint64 currentFrame)
{
    if (voice.activeVariation < 0) {
        return false;
    }
    // A scheduled start can be reported as stopped until its start time. It
    // still reserves the slot and must not be reused as an inactive voice.
    const auto& sound = voice.sounds[static_cast<std::size_t>(voice.activeVariation)];
    return currentFrame < voice.startFrame ||
        (ma_sound_is_playing(&sound) == MA_TRUE && ma_sound_at_end(&sound) == MA_FALSE);
}

void setPoolVolume(OneShotPool& pool, float volume)
{
    for (auto& voice : pool.voices) {
        if (voice.activeVariation >= 0) {
            ma_sound_set_volume(
                &voice.sounds[static_cast<std::size_t>(voice.activeVariation)],
                volume * voice.intensity);
        }
    }
}

void playFromPool(ma_engine& engine, OneShotPool& pool, std::mt19937& random,
    float volume, float delaySeconds, const SoundSource& source)
{
    const float intensity = std::isfinite(source.intensity)
        ? std::clamp(source.intensity, 0.0f, 1.0f) : 1.0f;
    if (intensity <= 0.0f) {
        return;
    }
    const ma_uint64 now = ma_engine_get_time_in_pcm_frames(&engine);
    OneShotVoice* selected = nullptr;
    for (auto& voice : pool.voices) {
        if (voice.loaded.empty()) {
            continue;
        }
        if (!voiceOccupied(voice, now)) {
            selected = &voice;
            break;
        }
        // Oldest request wins ties by slot order. Reserved delayed starts are
        // bounded by the same cap as audible voices.
        if (selected == nullptr || voice.request < selected->request) {
            selected = &voice;
        }
    }
    if (selected == nullptr) {
        return;
    }
    if (selected->activeVariation >= 0) {
        ma_sound_stop(&selected->sounds[static_cast<std::size_t>(selected->activeVariation)]);
    }
    const auto& loaded = selected->loaded;
    int pick = loaded[random() % loaded.size()];
    if (loaded.size() > 1) {
        while (pick == pool.lastPlayed) {
            pick = loaded[random() % loaded.size()];
        }
    }
    pool.lastPlayed = pick;
    selected->activeVariation = pick;
    selected->request = pool.nextRequest++;
    selected->intensity = intensity;
    selected->source = source;
    const float delay = std::isfinite(delaySeconds) ? std::max(delaySeconds, 0.0f) : 0.0f;
    const double delayFrames = static_cast<double>(delay) * ma_engine_get_sample_rate(&engine);
    constexpr auto lastFrame = std::numeric_limits<ma_uint64>::max();
    selected->startFrame = delayFrames >= static_cast<double>(lastFrame - now)
        ? lastFrame : now + static_cast<ma_uint64>(delayFrames);

    ma_sound& sound = selected->sounds[static_cast<std::size_t>(pick)];
    ma_sound_stop(&sound);
    ma_sound_reset_stop_time_and_fade(&sound);
    ma_sound_set_fade_in_milliseconds(&sound, 1.0f, 1.0f, 0);
    ma_sound_set_looping(&sound, MA_FALSE);
    ma_sound_set_volume(&sound, volume * intensity);
    ma_sound_seek_to_pcm_frame(&sound, 0);
    ma_sound_set_start_time_in_pcm_frames(&sound, selected->startFrame);
    ma_sound_start(&sound);
}

} // namespace

#if SOKOBAN_ENABLE_TEST_HOOKS
std::size_t audioTest::loadStartupSounds(
    const std::filesystem::path& audioRoot,
    const std::vector<std::string>& fileNames, bool streamed)
{
    ma_engine engine {};
    ma_engine_config config = ma_engine_config_init();
    config.noDevice = MA_TRUE;
    config.channels = 2;
    config.sampleRate = 48000;
    if (ma_engine_init(&config, &engine) != MA_SUCCESS) return 0;

    std::vector<ma_sound> sounds;
    std::vector<int> loaded;
    loadSoundSet(engine, audioRoot, fileNames, sounds, loaded,
        streamed ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE);
    for (const int index : loaded) {
        ma_sound_uninit(&sounds[static_cast<std::size_t>(index)]);
    }
    ma_engine_uninit(&engine);
    return loaded.size();
}
#endif

AudioSystem::AudioSystem(std::filesystem::path audioRoot, const AssetManifest& manifest)
    : AudioSystem(std::move(audioRoot), manifest, false)
{
}

#if SOKOBAN_ENABLE_TEST_HOOKS
AudioSystem::AudioSystem(std::filesystem::path audioRoot, const AssetManifest& manifest,
    audioTest::NoDevice)
    : AudioSystem(std::move(audioRoot), manifest, true)
{
}
#endif

AudioSystem::AudioSystem(std::filesystem::path audioRoot, const AssetManifest& manifest,
    bool noDevice)
    : engine_(std::make_unique<EngineHandle>())
    , audioRoot_(std::move(audioRoot))
    , manifest_(&manifest)
    , random_(std::random_device {}())
{
    const auto startupStarted = std::chrono::steady_clock::now();
    auto engineConfig = ma_engine_config_init();
    if (noDevice) {
        engineConfig.noDevice = MA_TRUE;
        engineConfig.channels = 2;
        engineConfig.sampleRate = 48000;
    }
    if (ma_engine_init(&engineConfig, &engine_->engine) != MA_SUCCESS) {
        log::warning(log::Category::Audio)
            << "Audio disabled: audio engine initialization failed";
        return;
    }
    engine_->engineInitialized = true;
    engine_->noDevice = noDevice;
    ma_engine_set_volume(&engine_->engine, masterVolume_);
    footstepVolume_ = std::clamp(manifest.soundSetVolume("footsteps"), 0.0f, 1.0f);
    stoneDragVolume_ = std::clamp(manifest.soundSetVolume("stone-drag"), 0.0f, 1.0f);

    loadSoundSet(
        engine_->engine, audioRoot_,
        manifest.soundSet("footsteps"),
        engine_->footstepSounds, engine_->loadedFootsteps,
        MA_SOUND_FLAG_DECODE);
    initializePool(engine_->engine, engine_->footstepSounds,
        engine_->loadedFootsteps, engine_->footstepPool);
    loadSoundSet(
        engine_->engine, audioRoot_,
        manifest.soundSet("stone-drag"),
        engine_->stoneDragSounds, engine_->loadedStoneDrags,
        MA_SOUND_FLAG_DECODE);
    engine_->oneShotSoundSets.reserve(manifest.soundSets().size());
    for (const AssetManifest::SoundSet& set : manifest.soundSets()) {
        if (set.name == "footsteps" || set.name == "stone-drag") {
            continue;
        }
        EngineHandle::OneShotSoundSet& oneShot =
            engine_->oneShotSoundSets.emplace_back();
        oneShot.name = set.name;
        oneShot.volume = std::clamp(set.volume, 0.0f, 1.0f);
        oneShot.atmosphere = set.atmosphere;
        loadSoundSet(
            engine_->engine,
            audioRoot_,
            set.files,
            oneShot.sounds,
            oneShot.loaded,
            MA_SOUND_FLAG_DECODE);
        initializePool(engine_->engine, oneShot.sounds,
            oneShot.loaded, oneShot.pool);
    }
    // Music is streamed rather than fully decoded; tracks are long and only
    // one plays at a time. Slot i mirrors manifest.musicTracks()[i].
    std::vector<std::string> musicFiles;
    musicFiles.reserve(manifest.musicTracks().size());
    for (const AssetManifest::MusicTrack& track : manifest.musicTracks()) {
        musicFiles.push_back(track.file);
    }
    loadSoundSet(
        engine_->engine, audioRoot_,
        musicFiles,
        engine_->musicSounds, engine_->loadedMusic,
        MA_SOUND_FLAG_STREAM);
    log::info(log::Category::Audio)
        << "Audio startup phase (us): total="
        << std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now() - startupStarted).count();
}

AudioSystem::~AudioSystem()
{
    if (!engine_->engineInitialized) {
        return;
    }
    // Stop the output device before releasing streamed tracks and effects.
    (void)ma_engine_stop(&engine_->engine);
    uninitializePool(engine_->footstepPool);
    for (int index : engine_->loadedFootsteps) {
        ma_sound_uninit(&engine_->footstepSounds[static_cast<size_t>(index)]);
    }
    for (int index : engine_->loadedStoneDrags) {
        ma_sound_uninit(&engine_->stoneDragSounds[static_cast<size_t>(index)]);
    }
    for (EngineHandle::OneShotSoundSet& set : engine_->oneShotSoundSets) {
        uninitializePool(set.pool);
        for (int index : set.loaded) {
            ma_sound_uninit(&set.sounds[static_cast<size_t>(index)]);
        }
    }
    for (int index : engine_->loadedMusic) {
        ma_sound_uninit(&engine_->musicSounds[static_cast<size_t>(index)]);
    }
#if SOKOBAN_ENABLE_DEBUG_UI
    stopSoundPreview();
#endif
    ma_engine_uninit(&engine_->engine);
}

#if SOKOBAN_ENABLE_DEBUG_UI
bool AudioSystem::previewSoundFile(
    const std::filesystem::path& file, float volume, std::string& error)
{
    stopSoundPreview();
    if (!engine_->engineInitialized) {
        error = "Audio engine is unavailable.";
        return false;
    }
    const ma_result result = initSoundFromPath(
        engine_->engine, file, MA_SOUND_FLAG_STREAM, engine_->previewSound);
    if (result != MA_SUCCESS) {
        error = "Cannot preview sound: " + std::string(ma_result_description(result));
        return false;
    }
    engine_->previewInitialized = true;
    engine_->previewVolume = std::clamp(volume, 0.0f, 1.0f);
    ma_sound_set_looping(&engine_->previewSound, MA_FALSE);
    ma_sound_set_volume(&engine_->previewSound, soundVolume_ * engine_->previewVolume);
    const ma_result started = ma_sound_start(&engine_->previewSound);
    if (started != MA_SUCCESS) {
        error = "Cannot play sound: " + std::string(ma_result_description(started));
        stopSoundPreview();
        return false;
    }
    error.clear();
    return true;
}

void AudioSystem::stopSoundPreview()
{
    if (engine_->previewInitialized) {
        ma_sound_uninit(&engine_->previewSound);
        engine_->previewInitialized = false;
    }
}

bool AudioSystem::soundPreviewPlaying() const
{
    return engine_->previewInitialized &&
        ma_sound_is_playing(&engine_->previewSound) == MA_TRUE;
}
#endif

void AudioSystem::setRandomSeed(uint32_t seed)
{
    random_.seed(seed);
}

bool AudioSystem::available() const
{
    return engine_->engineInitialized;
}

#if SOKOBAN_ENABLE_TEST_HOOKS
std::vector<float> AudioSystem::renderFramesForTest(std::size_t frameCount)
{
    if (!engine_->engineInitialized || !engine_->noDevice) {
        return {};
    }
    const auto channels = ma_engine_get_channels(&engine_->engine);
    std::vector<float> samples(frameCount * channels);
    std::size_t totalFramesRead = 0;
    // A device normally supplies the graph's processing period. With no
    // device, a long offline read otherwise becomes one oversized callback:
    // a future voice can be skipped when it lies beyond the first pre-mix
    // chunk. Feed callback-sized blocks without prefetching extra frames.
    constexpr std::size_t offlineCallbackFrames = 256;
    while (totalFramesRead < frameCount) {
        const auto framesToRead = std::min(offlineCallbackFrames,
            frameCount - totalFramesRead);
        ma_uint64 framesRead = 0;
        if (ma_engine_read_pcm_frames(&engine_->engine,
                samples.data() + totalFramesRead * channels, framesToRead,
                &framesRead) != MA_SUCCESS) {
            return {};
        }
        if (framesRead == 0) {
            break;
        }
        totalFramesRead += static_cast<std::size_t>(framesRead);
    }
    samples.resize(totalFramesRead * channels);
    return samples;
}

std::vector<audioTest::VoiceSnapshot> AudioSystem::voicesForTest(
    std::string_view soundSetName) const
{
    const OneShotPool* pool = nullptr;
    if (soundSetName == "footsteps") {
        pool = &engine_->footstepPool;
    } else {
        const auto found = std::ranges::find(engine_->oneShotSoundSets, soundSetName,
            &EngineHandle::OneShotSoundSet::name);
        if (found != engine_->oneShotSoundSets.end()) {
            pool = &found->pool;
        }
    }
    if (pool == nullptr || !engine_->engineInitialized) {
        return {};
    }
    std::vector<audioTest::VoiceSnapshot> snapshots;
    snapshots.reserve(pool->voices.size());
    const auto now = ma_engine_get_time_in_pcm_frames(&engine_->engine);
    for (const auto& voice : pool->voices) {
        audioTest::VoiceSnapshot snapshot;
        snapshot.occupied = voiceOccupied(voice, now);
        snapshot.request = voice.request;
        snapshot.startFrame = voice.startFrame;
        snapshot.source = voice.source;
        if (voice.activeVariation >= 0) {
            const auto& sound = voice.sounds[static_cast<std::size_t>(voice.activeVariation)];
            ma_uint64 cursor = 0;
            (void)ma_sound_get_cursor_in_pcm_frames(&sound, &cursor);
            snapshot.cursorFrame = cursor;
            snapshot.volume = ma_sound_get_volume(&sound);
        }
        snapshots.push_back(snapshot);
    }
    return snapshots;
}

bool AudioSystem::loopRequestedForTest(std::string_view soundSetName) const
{
    if (soundSetName == "stone-drag") {
        return pushing_ && engine_->activeStoneDrag >= 0;
    }
    const auto found = std::ranges::find(engine_->oneShotSoundSets, soundSetName,
        &EngineHandle::OneShotSoundSet::name);
    return found != engine_->oneShotSoundSets.end() && found->loopRequested;
}

int AudioSystem::activeMusicForTest() const
{
    return engine_->activeMusic;
}

std::uint64_t AudioSystem::musicCursorForTest() const
{
    if (!engine_->engineInitialized || engine_->activeMusic < 0) return 0;
    ma_uint64 cursor = 0;
    (void)ma_sound_get_cursor_in_pcm_frames(
        &engine_->musicSounds[static_cast<std::size_t>(engine_->activeMusic)], &cursor);
    return cursor;
}
#endif

void AudioSystem::setAtmosphericBoard(const Puzzle& puzzleBoard)
{
    stopOneShots(true);
    for (const auto& set : engine_->oneShotSoundSets) {
        if (set.atmosphere) {
            setLoopingSound(set.name, false);
        }
    }
    atmosphere_.reset(puzzleBoard);
}

void AudioSystem::update(float dt, bool playerWalking, bool pushingStone,
    bool minecartMoving, bool elevatorMoving, std::optional<Vec3> atmosphereListener,
    MovementLoopState movementLoops)
{
    const bool advancing = dt > 0.0f && std::isfinite(dt);
    playerWalking = playerWalking && advancing;
    pushingStone = pushingStone && advancing;
    setLoopingSound("minecart-travel", minecartMoving && advancing);
    setLoopingSound("elevator-moving", elevatorMoving && advancing);
    setLoopingSound("robot-travel", movementLoops.robotTravel && advancing);
    setLoopingSound("ice-slide", movementLoops.iceSlide && advancing);
    setLoopingSound("lily-drift", movementLoops.lilyDrift && advancing);
    for (const auto& set : engine_->oneShotSoundSets) {
        if (!set.atmosphere) {
            continue;
        }
        const float target = atmosphereListener && advancing
            ? atmosphere_.gain(*atmosphereListener, *set.atmosphere) : 0.0f;
        if (target <= 0.0f) {
            setLoopingSound(set.name, false);
            continue;
        }
        const float current = set.loopRequested ? set.loopGain : 0.0f;
        const float response = 1.0f - std::exp(-dt / config::atmosphereResponseSeconds);
        setLoopingSound(set.name, true, current + (target - current) * response);
    }
    const int due = cadence_.update(dt, playerWalking);
    if (due > 0 && available()) {
        // Multiple due steps in one frame collapse into a single sound;
        // stacking identical samples only changes loudness.
        playFootstep();
    }

    if (pushingStone != pushing_) {
        pushing_ = pushingStone;
        if (pushing_) {
            startStoneDrag();
        } else {
            stopStoneDrag();
        }
    }
}

void AudioSystem::playOneShot(std::string_view soundSetName, float delaySeconds,
    const SoundSource& source)
{
    if (!engine_->engineInitialized) {
        return;
    }

    const auto found = std::ranges::find_if(
        engine_->oneShotSoundSets,
        [&](const EngineHandle::OneShotSoundSet& set) {
            return set.name == soundSetName;
        });
    if (found == engine_->oneShotSoundSets.end() || found->loaded.empty() || found->atmosphere) {
        return;
    }

    playFromPool(engine_->engine, found->pool, random_,
        soundVolume_ * found->volume, delaySeconds, source);
}

void AudioSystem::setLoopingSound(std::string_view soundSetName, bool playing, float gain)
{
    if (!engine_->engineInitialized) {
        return;
    }
    const auto found = std::ranges::find_if(engine_->oneShotSoundSets,
        [&](const auto& set) { return set.name == soundSetName; });
    if (found == engine_->oneShotSoundSets.end()) {
        return;
    }
    if (playing) {
        found->loopGain = std::clamp(gain, 0.0f, 1.0f);
        if (found->activeLoop >= 0) {
            ma_sound_set_volume(&found->sounds[static_cast<size_t>(found->activeLoop)],
                soundVolume_ * found->volume * found->loopGain);
        }
    }
    if (found->loopRequested == playing) {
        return;
    }
    found->loopRequested = playing;
    if (!playing) {
        if (found->activeLoop >= 0) {
            ma_sound_stop_with_fade_in_milliseconds(
                &found->sounds[static_cast<size_t>(found->activeLoop)], dragFadeOutMilliseconds);
            found->activeLoop = -1;
        }
        return;
    }
    if (found->loaded.empty()) {
        return;
    }
    const int pick = found->loaded[random_() % found->loaded.size()];
    found->activeLoop = pick;
    ma_sound& sound = found->sounds[static_cast<size_t>(pick)];
    ma_sound_reset_stop_time_and_fade(&sound);
    ma_sound_set_start_time_in_milliseconds(&sound, 0);
    ma_sound_set_looping(&sound, MA_TRUE);
    ma_sound_seek_to_pcm_frame(&sound, 0);
    ma_sound_set_volume(&sound, soundVolume_ * found->volume * found->loopGain);
    if (found->atmosphere) {
        // Attenuation is calculated in tile units, not miniaudio world units.
        ma_sound_set_spatialization_enabled(&sound, MA_FALSE);
    }
    ma_sound_set_fade_in_milliseconds(&sound, 0.0f, 1.0f, dragFadeInMilliseconds);
    ma_sound_start(&sound);
}

void AudioSystem::playFootstep(const SoundSource& source)
{
    if (engine_->engineInitialized) {
        playFromPool(engine_->engine, engine_->footstepPool, random_,
            soundVolume_ * footstepVolume_, 0.0f, source);
    }
}

void AudioSystem::stopOneShots()
{
    stopOneShots(false);
}

void AudioSystem::stopOneShots(bool worldOnly)
{
    if (!engine_->engineInitialized) {
        return;
    }
    stopPool(engine_->footstepPool, worldOnly);
    for (auto& set : engine_->oneShotSoundSets) {
        stopPool(set.pool, worldOnly);
    }
    static_cast<void>(cadence_.update(0.0f, false));
}

void AudioSystem::startStoneDrag()
{
    if (!engine_->engineInitialized || engine_->loadedStoneDrags.empty()) {
        return;
    }

    const auto& loaded = engine_->loadedStoneDrags;
    int pick = loaded[random_() % loaded.size()];
    if (static_cast<int>(loaded.size()) > 1) {
        while (pick == lastDragIndex_) {
            pick = loaded[random_() % loaded.size()];
        }
    }
    lastDragIndex_ = pick;
    engine_->activeStoneDrag = pick;

    ma_sound& sound = engine_->stoneDragSounds[static_cast<size_t>(pick)];
    // A prior stop-with-fade leaves a scheduled stop time on the sound; if it
    // is not cleared the restarted sound is silently stopped again right away
    // (see the note on ma_sound_stop_with_fade_* in miniaudio.h).
    ma_sound_reset_stop_time_and_fade(&sound);
    ma_sound_set_looping(&sound, MA_TRUE);
    ma_sound_seek_to_pcm_frame(&sound, 0);
    ma_sound_set_volume(&sound, soundVolume_ * stoneDragVolume_);
    // The prior stop-with-fade also leaves the fade at zero; fade back in.
    ma_sound_set_fade_in_milliseconds(&sound, 0.0f, 1.0f, dragFadeInMilliseconds);
    ma_sound_start(&sound);
}

void AudioSystem::stopStoneDrag()
{
    if (engine_->activeStoneDrag < 0) {
        return;
    }
    ma_sound& sound =
        engine_->stoneDragSounds[static_cast<size_t>(engine_->activeStoneDrag)];
    ma_sound_stop_with_fade_in_milliseconds(&sound, dragFadeOutMilliseconds);
    engine_->activeStoneDrag = -1;
}

void AudioSystem::playMusicForPuzzle(
    std::optional<PuzzleId> soundtrack, std::optional<CharacterType> activeCharacter)
{
    if (!engine_->engineInitialized) {
        return;
    }

    const auto& tracks = manifest_->musicTracks();
    const int trackId = soundtrack.value_or(PuzzleId {}).value;
    const auto* track = manifest_->musicTrackFor(trackId, activeCharacter);
    const auto& loaded = engine_->loadedMusic;
    const auto loadedIndex = [&](const AssetManifest::MusicTrack* candidate) {
        if (candidate == nullptr) {
            return -1;
        }
        const int index = static_cast<int>(candidate - tracks.data());
        return std::ranges::find(loaded, index) == loaded.end() ? -1 : index;
    };
    int target = loadedIndex(track);
    if (target < 0 && track && track->character) {
        // Use the puzzle's soundtrack when a character track cannot be played.
        target = loadedIndex(manifest_->musicTrackFor(trackId));
    }
    if (target < 0) {
        // A puzzle without its own music plays the overworld track, followed
        // by the first available puzzle track.
        target = loadedIndex(manifest_->musicTrackFor(0));
        if (target < 0) {
            int lowestPuzzle = std::numeric_limits<int>::max();
            for (const int index : loaded) {
                const auto& candidate = tracks[static_cast<std::size_t>(index)];
                if (!candidate.character && candidate.puzzle < lowestPuzzle) {
                    lowestPuzzle = candidate.puzzle;
                    target = index;
                }
            }
        }
    }

    if (target == engine_->activeMusic) {
        return;
    }

    if (engine_->activeMusic >= 0) {
        ma_sound_stop_with_fade_in_milliseconds(
            &engine_->musicSounds[static_cast<size_t>(engine_->activeMusic)],
            musicCrossfadeMilliseconds);
    }
    engine_->activeMusic = target;
    if (target < 0) {
        return;
    }

    ma_sound& sound = engine_->musicSounds[static_cast<size_t>(target)];
    const bool alreadyPlaying = ma_sound_is_playing(&sound) == MA_TRUE;
    const float startGain = alreadyPlaying ? ma_sound_get_current_fade_volume(&sound) : 0.0f;
    ma_sound_reset_stop_time_and_fade(&sound);
    ma_sound_set_start_time_in_milliseconds(&sound, 0);
    ma_sound_set_looping(&sound, MA_TRUE);
    if (!alreadyPlaying) {
        ma_sound_seek_to_pcm_frame(&sound, 0);
    }
    ma_sound_set_volume(&sound, musicVolume_ * tracks[static_cast<size_t>(target)].volume);
    ma_sound_set_fade_in_milliseconds(&sound, startGain, 1.0f, musicCrossfadeMilliseconds);
    ma_sound_start(&sound);
}

void AudioSystem::setMusicVolume(float volume)
{
    musicVolume_ = std::clamp(volume, 0.0f, 1.0f);
    if (engine_->engineInitialized) {
        for (const int index : engine_->loadedMusic) {
            const auto slot = static_cast<std::size_t>(index);
            ma_sound_set_volume(&engine_->musicSounds[slot],
                musicVolume_ * manifest_->musicTracks()[slot].volume);
        }
    }
}

void AudioSystem::setFootstepVolume(float volume)
{
    footstepVolume_ = std::clamp(volume, 0.0f, 1.0f);
    if (engine_->engineInitialized) {
        setPoolVolume(engine_->footstepPool, soundVolume_ * footstepVolume_);
    }
}

void AudioSystem::setSoundVolume(float volume)
{
    soundVolume_ = std::clamp(volume, 0.0f, 1.0f);
#if SOKOBAN_ENABLE_DEBUG_UI
    if (engine_->previewInitialized) {
        ma_sound_set_volume(&engine_->previewSound, soundVolume_ * engine_->previewVolume);
    }
#endif
    if (engine_->engineInitialized) {
        for (const int index : engine_->loadedStoneDrags) {
            ma_sound_set_volume(&engine_->stoneDragSounds[static_cast<std::size_t>(index)],
                soundVolume_ * stoneDragVolume_);
        }
    }
    if (engine_->engineInitialized) {
        setPoolVolume(engine_->footstepPool, soundVolume_ * footstepVolume_);
        for (EngineHandle::OneShotSoundSet& set : engine_->oneShotSoundSets) {
            setPoolVolume(set.pool, soundVolume_ * set.volume);
            for (int index : set.loaded) {
                ma_sound& sound = set.sounds[static_cast<size_t>(index)];
                ma_sound_set_volume(
                    &sound,
                    soundVolume_ * set.volume *
                        (ma_sound_is_looping(&sound) ? set.loopGain : 1.0f));
            }
        }
    }
}

void AudioSystem::applyManifestVolumes()
{
    if (manifest_ == nullptr) {
        return;
    }
    footstepVolume_ =
        std::clamp(manifest_->soundSetVolume("footsteps"), 0.0f, 1.0f);
    stoneDragVolume_ =
        std::clamp(manifest_->soundSetVolume("stone-drag"), 0.0f, 1.0f);
    for (EngineHandle::OneShotSoundSet& set : engine_->oneShotSoundSets) {
        set.volume =
            std::clamp(manifest_->soundSetVolume(set.name), 0.0f, 1.0f);
        const auto updated = std::ranges::find(manifest_->soundSets(), set.name,
            &AssetManifest::SoundSet::name);
        const auto atmosphere = updated == manifest_->soundSets().end()
            ? std::nullopt : updated->atmosphere;
        if (set.atmosphere && !atmosphere) {
            setLoopingSound(set.name, false);
        }
        set.atmosphere = atmosphere;
    }
    setSoundVolume(soundVolume_);
    setMusicVolume(musicVolume_);
}

void AudioSystem::setStoneDragVolume(float volume)
{
    stoneDragVolume_ = std::clamp(volume, 0.0f, 1.0f);
    if (engine_->engineInitialized) {
        for (const int index : engine_->loadedStoneDrags) {
            ma_sound_set_volume(&engine_->stoneDragSounds[static_cast<std::size_t>(index)],
                soundVolume_ * stoneDragVolume_);
        }
    }
}

void AudioSystem::setMasterVolume(float volume)
{
    masterVolume_ = std::clamp(volume, 0.0f, 1.0f);
    if (engine_->engineInitialized) {
        ma_engine_set_volume(&engine_->engine, masterVolume_);
    }
}

void AudioSystem::setFootstepIntervalSeconds(float seconds)
{
    cadence_.intervalSeconds = std::clamp(seconds, 0.05f, 2.0f);
}

} // namespace sokoban
