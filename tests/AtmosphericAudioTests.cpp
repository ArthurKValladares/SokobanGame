#include "ScopedTestDirectory.hpp"
#include "TestHarness.hpp"

#include "engine/AtmosphericAudio.hpp"
#include "engine/AudioSystem.hpp"
#include "engine/GameplayLoop.hpp"
#include "engine/Log.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <vector>

namespace {

using namespace sokoban;

void testDistanceAndTuning()
{
    TEST("distanceAndTuning");
    AssetManifest::Atmosphere settings;
    CHECK(AtmosphericAudio::distanceGain(0.0f, settings) == 1.0f);
    CHECK(AtmosphericAudio::distanceGain(1.0f, settings) == 0.5f);
    CHECK(AtmosphericAudio::distanceGain(1.99f, settings) > 0.0f);
    CHECK(AtmosphericAudio::distanceGain(2.0f, settings) == 0.0f);
    CHECK(AtmosphericAudio::distanceGain(3.0f, settings) == 0.0f);
    CHECK(AtmosphericAudio::distanceGain(std::numeric_limits<float>::quiet_NaN(), settings) == 0.0f);
    settings.audibleDistanceTiles = 3.0f;
    settings.fullVolumeDistanceTiles = 1.0f;
    settings.falloffExponent = 2.0f;
    CHECK(AtmosphericAudio::distanceGain(0.5f, settings) == 1.0f);
    CHECK(AtmosphericAudio::distanceGain(1.0f, settings) == 1.0f);
    CHECK(AtmosphericAudio::distanceGain(2.0f, settings) == 0.25f);
    CHECK(AtmosphericAudio::distanceGain(3.0f, settings) == 0.0f);
}

void testNearestTileMixingAndReset()
{
    TEST("nearestTileMixingAndReset");
    const Puzzle::Definition shortBelt {
        .layers = { { "............" }, { "C >         " } },
    };
    auto longBelt = shortBelt;
    for (int x = 3; x < 12; ++x) {
        longBelt.layers[1][0][static_cast<std::size_t>(x)] = '<';
    }
    longBelt.layers[1][0][10] = '^';
    // A second nearby belt must not stack another copy of the same loop.
    longBelt.layers[0].push_back("............");
    longBelt.layers[1].push_back("  v         ");
    AtmosphericAudio mixer;
    AssetManifest::Atmosphere conveyor { .source = AssetManifest::AtmosphericSource::Conveyor };
    mixer.reset(Puzzle::loadFromDefinition(shortBelt, "short belt audio"));
    const float single = mixer.gain({ 2.5f, -1.0f, 1.0f }, conveyor);
    CHECK(single > 0.0f && single < 0.5f);
    mixer.reset(Puzzle::loadFromDefinition(longBelt, "long belt audio"));
    CHECK(approximately(mixer.gain({ 2.5f, -1.0f, 1.0f }, conveyor), single));
    CHECK(mixer.gain({ 8, 0, 1 }, conveyor) == 1.0f);
    CHECK(mixer.gain({ 2, 0, 3 }, conveyor) == 0.0f);
    CHECK(mixer.gain({ 2, 0, 2 }, conveyor) == 0.5f);
    CHECK(mixer.gain({ 8, 0, 1 }, {}) == 0.0f);
    mixer.reset(Puzzle::loadFromDefinition({
        .layers = { { "............" }, { "C           " } },
    }, "empty audio"));
    CHECK(mixer.gain({ 8, 0, 1 }, conveyor) == 0.0f);
}

void testCoveredSourcesAndPortals()
{
    TEST("coveredSourcesAndPortals");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "Co>R" } },
        .plates = { { { 0, 0, 1 }, TileType::PortalNorth },
                    { { 3, 0, 1 }, TileType::PortalWest } },
    }, "covered audio emitters");
    AtmosphericAudio mixer;
    mixer.reset(puzzle);
    CHECK(mixer.gain({ 2, 0, 1 },
        { .source = AssetManifest::AtmosphericSource::Conveyor }) == 1.0f);
    CHECK(mixer.gain({ 0, 0, 1 }, {}) == 1.0f);
    CHECK(mixer.gain({ 1, 0, 1 }, {}) == 1.0f);
    CHECK(mixer.gain({ 3, 0, 1 }, {}) == 1.0f);
    CHECK(mixer.gain({ 2, 0, 1 }, {}) == 0.5f);
    CHECK(approximately(mixer.gain({ 1.5f, 0.5f, 1 }, {}),
        1.0f - std::sqrt(0.5f) / 2.0f));
}

void testListenerUsesAnimatedControlledHero()
{
    TEST("listenerUsesAnimatedControlledHero");
    const auto puzzle = Puzzle::loadFromDefinition({
        .layers = { { "...." }, { "C   " } },
    }, "listener motion");
    GameplaySession session;
    session.reset(puzzle);
    session.setStepDurationSeconds(0.2f);
    GameplayPresentation presentation;
    presentation.resetEntities(session.state());
    static_cast<void>(GameplayLoop::update(puzzle, session, presentation,
        { .right = { .pressed = true } }, 0.1f, false));
    const auto listener = AtmosphericAudio::listenerPosition(
        session.state(), presentation, session.activeHeroController());
    CHECK(listener.has_value());
    CHECK(listener->x > 0.0f && listener->x < 1.0f);
    CHECK(*listener == presentation.players()[0].motion.renderPosition);
    CHECK(session.state().players[0].cell.x == 0);

    GameState heroes;
    heroes.players = {
        { .id = 33, .cell = { 7, 0, 1 }, .controller = 11 },
        { .id = 22, .cell = { 5, 0, 1 }, .controller = 22 },
        { .id = 11, .cell = { 1, 0, 1 }, .controller = 11 },
    };
    presentation.resetEntities(heroes);
    CHECK(AtmosphericAudio::listenerPosition(heroes, presentation, 11) == Vec3({ 1, 0, 1 }));
    CHECK(AtmosphericAudio::listenerPosition(heroes, presentation, 22) == Vec3({ 5, 0, 1 }));
    heroes.players[2].dead = true;
    CHECK(AtmosphericAudio::listenerPosition(heroes, presentation, 11) == Vec3({ 7, 0, 1 }));
    heroes.players[0].dead = true;
    CHECK(!AtmosphericAudio::listenerPosition(heroes, presentation, 11));
    CHECK(!AtmosphericAudio::listenerPosition({}, presentation, invalidEntityId));
}

void testStartupAudioUsesUnicodePaths()
{
    TEST("startupAudioUsesUnicodePaths");
    const ScopedTestDirectory temp("sokoban-startup-audio");
    const auto root = temp.path() / u8"audio-\U0001f50a";
    constexpr std::u8string_view present = u8"note-\u97f3.wav";
    constexpr std::u8string_view missing = u8"missing-\u97f3.wav";
    std::filesystem::create_directory(root);
    // Two silent frames of mono 16-bit PCM at 8 kHz.
    constexpr std::array<unsigned char, 48> wave {
        'R', 'I', 'F', 'F', 40, 0, 0, 0, 'W', 'A', 'V', 'E',
        'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
        0x40, 0x1f, 0, 0, 0x80, 0x3e, 0, 0, 2, 0, 16, 0,
        'd', 'a', 't', 'a', 4, 0, 0, 0, 0, 0, 0, 0,
    };
    {
        std::ofstream file(root / present, std::ios::binary);
        file.write(reinterpret_cast<const char*>(wave.data()),
            static_cast<std::streamsize>(wave.size()));
        CHECK(file.good());
    }

    const std::vector<std::string> files {
        { present.begin(), present.end() }, { missing.begin(), missing.end() },
    };
    log::configure({ .stderrEnabled = false });
    log::setHistoryEnabled(true);
    CHECK(audioTest::loadStartupSounds(root, files, false) == 1);
    CHECK(audioTest::loadStartupSounds(root, files, true) == 1);
    const std::u8string path = (root / missing).u8string();
    const std::string expected(path.begin(), path.end());
    const auto history = log::historySnapshot();
    CHECK(std::ranges::count_if(history.entries, [&](const log::Entry& entry) {
        return entry.category == log::Category::Audio &&
            entry.level == log::Level::Warning &&
            entry.message.find(expected) != std::string::npos;
    }) == 2);
    log::reset();
}

void writePlaybackFixture(const std::filesystem::path& path, std::int16_t amplitude = 2048)
{
    // A quarter second of quiet, nonzero PCM lets offline rendering verify
    // playback and scheduling without a device, wall-clock sleeps or assets.
    constexpr std::uint32_t sampleCount = 12000;
    std::vector<unsigned char> wave(44 + sampleCount * 2);
    const auto put16 = [&](std::size_t offset, std::uint16_t value) {
        wave[offset] = static_cast<unsigned char>(value);
        wave[offset + 1] = static_cast<unsigned char>(value >> 8);
    };
    const auto put32 = [&](std::size_t offset, std::uint32_t value) {
        put16(offset, static_cast<std::uint16_t>(value));
        put16(offset + 2, static_cast<std::uint16_t>(value >> 16));
    };
    const auto putText = [&](std::size_t offset, std::string_view value) {
        std::ranges::copy(value, wave.begin() + static_cast<std::ptrdiff_t>(offset));
    };
    putText(0, "RIFF"); put32(4, 36 + sampleCount * 2); putText(8, "WAVE");
    putText(12, "fmt "); put32(16, 16); put16(20, 1); put16(22, 1);
    put32(24, 48000); put32(28, 96000); put16(32, 2); put16(34, 16);
    putText(36, "data"); put32(40, sampleCount * 2);
    for (std::uint32_t index = 0; index < sampleCount; ++index) {
        const auto sample = static_cast<std::int16_t>(index % 48 < 24 ? amplitude : -amplitude);
        put16(44 + index * 2, static_cast<std::uint16_t>(sample));
    }
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(wave.data()),
        static_cast<std::streamsize>(wave.size()));
    CHECK(file.good());
}

AssetManifest playbackManifest(
    bool includeFootsteps = true, std::string_view musicEntries = {},
    std::string_view pulseFiles = R"("tone.wav")")
{
    const std::string footsteps = includeFootsteps
        ? R"({"name":"footsteps","files":["tone.wav"],"volume":0.4},)" : "";
    // The manifest validates gameplay bindings even though this fixture only
    // loads audio. These metadata paths are never opened by AudioSystem.
    return AssetManifest::parse(R"({"format":1,"textures":[],
        "models":[{"name":"Hero","path":"hero.glb","geometry":"skinned","role":"player"}],
        "animations":[
          {"name":"Idle","path":"hero.glb","role":"player-idle"},
          {"name":"Move","path":"hero.glb","role":"player-move"},
          {"name":"Push","path":"hero.glb","role":"player-push"},
          {"name":"Death","path":"hero.glb","role":"player-death"},
          {"name":"DeadIdle","path":"hero.glb","role":"player-dead-idle"}],
        "tiles":[],"sounds":[)" + footsteps + R"(
        {"name":"pulse","files":[)" + std::string(pulseFiles) + R"(],"volume":0.8},
        {"name":"stone-drag","files":["tone.wav"]},
        {"name":"minecart-travel","files":["tone.wav"]},
        {"name":"elevator-moving","files":["tone.wav"]},
        {"name":"robot-travel","files":["tone.wav"]},
        {"name":"ice-slide","files":["tone.wav"]},
        {"name":"lily-drift","files":["tone.wav"]}],"music":[)" +
        std::string(musicEntries) + "]}");
}

std::size_t occupiedVoices(const std::vector<audioTest::VoiceSnapshot>& voices)
{
    return static_cast<std::size_t>(std::ranges::count(voices, true,
        &audioTest::VoiceSnapshot::occupied));
}

float sampleEnergy(const std::vector<float>& samples)
{
    float energy = 0.0f;
    for (const float sample : samples) {
        energy += sample * sample;
    }
    return energy;
}

void testSeededVariationSelectionIsRepeatable()
{
    TEST("seededVariationSelectionIsRepeatable");
    const ScopedTestDirectory temp("sokoban-audio-seed");
    writePlaybackFixture(temp.path() / "tone.wav", 2048);
    writePlaybackFixture(temp.path() / "tone2.wav", 1024);
    writePlaybackFixture(temp.path() / "tone3.wav", 512);
    const auto manifest = playbackManifest(true, {},
        R"("tone.wav","tone2.wav","tone3.wav")");
    AudioSystem first(temp.path(), manifest, audioTest::NoDevice {});
    AudioSystem same(temp.path(), manifest, audioTest::NoDevice {});
    AudioSystem different(temp.path(), manifest, audioTest::NoDevice {});
    first.setRandomSeed(1);
    same.setRandomSeed(1);
    different.setRandomSeed(2);
    first.playOneShot("pulse");
    same.playOneShot("pulse");
    different.playOneShot("pulse");
    const auto samples = first.renderFramesForTest(1024);
    CHECK(sampleEnergy(samples) > 0.0f);
    CHECK(samples == same.renderFramesForTest(1024));
    CHECK(samples != different.renderFramesForTest(1024));
}

void testOneShotOverlapCapAndReuse()
{
    TEST("oneShotOverlapCapAndReuse");
    const ScopedTestDirectory temp("sokoban-audio-pool");
    writePlaybackFixture(temp.path() / "tone.wav");
    const auto manifest = playbackManifest();
    AudioSystem audio(temp.path(), manifest, audioTest::NoDevice {});
    audio.setMasterVolume(1.0f);
    CHECK(audio.available());
    audio.playOneShot("pulse");
    CHECK(sampleEnergy(audio.renderFramesForTest(512)) > 0.0f);
    const auto before = audio.voicesForTest("pulse");
    CHECK(before[0].cursorFrame > 0);
    audio.playOneShot("pulse");
    auto voices = audio.voicesForTest("pulse");
    CHECK(occupiedVoices(voices) == 2);
    CHECK(voices[0].request == before[0].request);
    CHECK(voices[0].cursorFrame == before[0].cursorFrame);
    CHECK(voices[1].cursorFrame == 0);
    for (int request = 2; request < config::maximumOneShotVoicesPerSet; ++request) {
        audio.playOneShot("pulse");
    }
    audio.playOneShot("pulse");
    voices = audio.voicesForTest("pulse");
    CHECK(occupiedVoices(voices) == config::maximumOneShotVoicesPerSet);
    CHECK(voices[0].request == config::maximumOneShotVoicesPerSet + 1);
    CHECK(voices[1].request == 2);
    static_cast<void>(audio.renderFramesForTest(24000));
    CHECK(occupiedVoices(audio.voicesForTest("pulse")) == 0);
    audio.playOneShot("pulse");
    CHECK(occupiedVoices(audio.voicesForTest("pulse")) == 1);
    CHECK(sampleEnergy(audio.renderFramesForTest(512)) > 0.0f);

    // Loop playback uses its own cursor: triggering a one-shot with the same
    // set must neither turn off nor reset the requested loop.
    audio.setLoopingSound("pulse", true, 0.5f);
    audio.playOneShot("pulse");
    CHECK(audio.loopRequestedForTest("pulse"));
    audio.setLoopingSound("pulse", false);
    CHECK(!audio.loopRequestedForTest("pulse"));
    CHECK(occupiedVoices(audio.voicesForTest("pulse")) == 2);
    // Destruction below releases active pooled cursors and a fading loop.
}

void testDelayedReservationsAndLiveVolumes()
{
    TEST("delayedReservationsAndLiveVolumes");
    const ScopedTestDirectory temp("sokoban-audio-delay");
    writePlaybackFixture(temp.path() / "tone.wav");
    const auto manifest = playbackManifest(false);
    AudioSystem audio(temp.path(), manifest, audioTest::NoDevice {});
    CHECK(audio.available()); // Availability must not depend on a footstep bank.
    audio.setMasterVolume(1.0f);
    const SoundSource source { .position = Vec3 { 2.0f, 3.0f, 1.0f },
        .material = SoundMaterial::Metal, .intensity = 0.25f };
    audio.playOneShot("pulse", 0.1f, source);
    audio.setSoundVolume(0.5f);
    auto voices = audio.voicesForTest("pulse");
    CHECK(occupiedVoices(voices) == 1);
    CHECK(std::abs(voices[0].volume - 0.1f) < 0.00001f);
    CHECK(voices[0].source.position == source.position);
    CHECK(voices[0].source.material == SoundMaterial::Metal);
    const auto silent = audio.renderFramesForTest(2400);
    CHECK(silent.size() == 4800);
    CHECK(sampleEnergy(silent) == 0.0f);
    audio.playOneShot("pulse");
    voices = audio.voicesForTest("pulse");
    CHECK(occupiedVoices(voices) == 2);
    CHECK(voices[0].request == 1);
    CHECK(voices[0].cursorFrame == 0);
    CHECK(voices[1].request == 2);
    CHECK(sampleEnergy(audio.renderFramesForTest(3000)) > 0.0f);
    CHECK(audio.voicesForTest("pulse")[0].cursorFrame > 0);
    for (int request = 2; request < config::maximumOneShotVoicesPerSet; ++request) {
        audio.playOneShot("pulse", 0.5f);
    }
    CHECK(occupiedVoices(audio.voicesForTest("pulse")) == config::maximumOneShotVoicesPerSet);
    audio.stopOneShots();
    CHECK(occupiedVoices(audio.voicesForTest("pulse")) == 0);
    CHECK(sampleEnergy(audio.renderFramesForTest(48000)) == 0.0f);
    audio.playOneShot("pulse", 0.5f);
    audio.setAtmosphericBoard(Puzzle::loadFromDefinition({
        .layers = { { "." }, { "C" } },
    }, "replacement audio world"));
    CHECK(occupiedVoices(audio.voicesForTest("pulse")) == 0);
    CHECK(sampleEnergy(audio.renderFramesForTest(48000)) == 0.0f);
    audio.playOneShot("pulse", 0.5f);
    // Tear down while a future request still owns a reservation.
}

void testFootstepPoolAndSuspendedMovement()
{
    TEST("footstepPoolAndSuspendedMovement");
    const ScopedTestDirectory temp("sokoban-audio-footsteps");
    writePlaybackFixture(temp.path() / "tone.wav");
    const auto manifest = playbackManifest();
    AudioSystem audio(temp.path(), manifest, audioTest::NoDevice {});
    audio.playFootstep({ .intensity = 0.5f });
    audio.playFootstep();
    audio.setSoundVolume(0.5f);
    audio.setFootstepVolume(0.2f);
    auto voices = audio.voicesForTest("footsteps");
    CHECK(occupiedVoices(voices) == 2);
    CHECK(std::abs(voices[0].volume - 0.05f) < 0.00001f);
    CHECK(std::abs(voices[1].volume - 0.1f) < 0.00001f);
    const ContinuousSounds moving {
        .walking = true,
        .stoneScraping = true,
        .movement = { .minecartTravel = true, .elevatorTravel = true },
    };
    audio.update(0.016f, moving);
    CHECK(audio.loopRequestedForTest("stone-drag"));
    CHECK(audio.loopRequestedForTest("minecart-travel"));
    CHECK(audio.loopRequestedForTest("elevator-moving"));
    const auto before = occupiedVoices(audio.voicesForTest("footsteps"));
    audio.update(0.0f, moving);
    CHECK(!audio.loopRequestedForTest("stone-drag"));
    CHECK(!audio.loopRequestedForTest("minecart-travel"));
    CHECK(!audio.loopRequestedForTest("elevator-moving"));
    CHECK(occupiedVoices(audio.voicesForTest("footsteps")) == before);
    audio.update(-0.1f, moving);
    CHECK(occupiedVoices(audio.voicesForTest("footsteps")) == before);
    audio.update(0.016f, { .walking = true });
    CHECK(occupiedVoices(audio.voicesForTest("footsteps")) == before + 1);
    audio.stopOneShots();
    CHECK(occupiedVoices(audio.voicesForTest("footsteps")) == 0);
}

void testRewardTailSurvivesWorldReplacement()
{
    TEST("rewardTailSurvivesWorldReplacement");
    const ScopedTestDirectory temp("sokoban-audio-reward-tail");
    writePlaybackFixture(temp.path() / "tone.wav");
    const auto manifest = playbackManifest();
    AudioSystem audio(temp.path(), manifest, audioTest::NoDevice {});
    audio.setMasterVolume(1.0f);
    const SoundSource worldSource { .position = Vec3 { 1.0f, 2.0f, 1.0f },
        .entity = EntityTarget { EntityKind::Movable, 11 },
        .material = SoundMaterial::Stone, .intensity = 0.5f };
    const SoundSource rewardSource { .position = Vec3 { 3.0f, 4.0f, 1.0f },
        .entity = EntityTarget { EntityKind::Player, 22 },
        .material = SoundMaterial::Crystal, .intensity = 0.75f,
        .survivesWorldChange = true };
    audio.playOneShot("pulse", 0.0f, worldSource);
    audio.playOneShot("pulse", 0.0f, rewardSource);
    audio.playOneShot("pulse", 0.1f, worldSource);
    audio.playOneShot("pulse", 0.1f, rewardSource);
    audio.playFootstep(worldSource);
    static_cast<void>(audio.renderFramesForTest(512));
    const auto before = audio.voicesForTest("pulse");
    CHECK(occupiedVoices(before) == 4);
    CHECK(before[0].cursorFrame > 0 && before[1].cursorFrame > 0);
    CHECK(before[2].cursorFrame == 0 && before[3].cursorFrame == 0);

    audio.setAtmosphericBoard(Puzzle::loadFromDefinition({
        .layers = { { "." }, { "C" } },
    }, "reward destination world"));
    const auto after = audio.voicesForTest("pulse");
    CHECK(!after[0].occupied && !after[2].occupied);
    CHECK(occupiedVoices(after) == 2);
    CHECK(occupiedVoices(audio.voicesForTest("footsteps")) == 0);
    for (const auto index : { 1U, 3U }) {
        CHECK(after[index].occupied);
        CHECK(after[index].source == rewardSource);
        CHECK(after[index].request == before[index].request);
        CHECK(after[index].startFrame == before[index].startFrame);
        CHECK(after[index].cursorFrame == before[index].cursorFrame);
        CHECK(after[index].volume == before[index].volume);
    }
    CHECK(sampleEnergy(audio.renderFramesForTest(512)) > 0.0f);
    const auto continued = audio.voicesForTest("pulse");
    CHECK(continued[1].cursorFrame > after[1].cursorFrame);
    CHECK(continued[3].cursorFrame == 0);
    CHECK(continued[1].source == rewardSource && continued[3].source == rewardSource);

    // Undo/restart cancellation still wins over the reward's transition flag,
    // including a reward that is reserved but has not begun playing yet.
    audio.stopOneShots();
    CHECK(occupiedVoices(audio.voicesForTest("pulse")) == 0);
    CHECK(sampleEnergy(audio.renderFramesForTest(9600)) == 0.0f);
}

void testMusicContextFallbackOverrideAndCursorContinuity()
{
    TEST("musicContextFallbackOverrideAndCursorContinuity");
    const ScopedTestDirectory temp("sokoban-audio-music-context");
    writePlaybackFixture(temp.path() / "tone.wav");
    const auto manifest = playbackManifest(false, R"(
        {"puzzle":5,"file":"tone.wav"},
        {"puzzle":0,"file":"tone.wav"},
        {"puzzle":2,"file":"tone.wav"},
        {"character":"bard","file":"tone.wav"},
        {"character":"cleric","file":"missing.wav"})");
    AudioSystem audio(temp.path(), manifest, audioTest::NoDevice {});
    CHECK(audio.activeMusicForTest() == -1);
    CHECK(audio.musicCursorForTest() == 0);
    audio.playMusicForPuzzle(PuzzleId { 2 });
    CHECK(audio.activeMusicForTest() == 2);
    static_cast<void>(audio.renderFramesForTest(1024));
    const auto puzzleCursor = audio.musicCursorForTest();
    CHECK(puzzleCursor > 0);
    audio.playMusicForPuzzle(PuzzleId { 2 });
    CHECK(audio.musicCursorForTest() == puzzleCursor);
    static_cast<void>(audio.renderFramesForTest(512));
    CHECK(audio.musicCursorForTest() > puzzleCursor);

    // An unscored puzzle uses the overworld soundtrack. Entering
    // that same overworld context must retain its current playback phase.
    audio.playMusicForPuzzle(PuzzleId { 99 });
    CHECK(audio.activeMusicForTest() == 1);
    static_cast<void>(audio.renderFramesForTest(1024));
    const auto overworldCursor = audio.musicCursorForTest();
    CHECK(overworldCursor > 0);
    audio.playMusicForPuzzle();
    CHECK(audio.activeMusicForTest() == 1);
    CHECK(audio.musicCursorForTest() == overworldCursor);

    audio.playMusicForPuzzle(std::nullopt, CharacterType::Bard);
    CHECK(audio.activeMusicForTest() == 3);
    static_cast<void>(audio.renderFramesForTest(1024));
    const auto bardCursor = audio.musicCursorForTest();
    CHECK(bardCursor > 0);
    audio.playMusicForPuzzle(PuzzleId { 2 }, CharacterType::Bard);
    CHECK(audio.activeMusicForTest() == 3);
    CHECK(audio.musicCursorForTest() == bardCursor);

    // An unreadable character override falls back to the puzzle's soundtrack.
    // Unscored puzzles use the general fallback.
    audio.playMusicForPuzzle(PuzzleId { 2 }, CharacterType::Cleric);
    CHECK(audio.activeMusicForTest() == 2);
    audio.playMusicForPuzzle(PuzzleId { 2 }, CharacterType::Knight);
    CHECK(audio.activeMusicForTest() == 2);
    audio.playMusicForPuzzle(PuzzleId { 99 }, CharacterType::Cleric);
    CHECK(audio.activeMusicForTest() == 1);
}

void testMusicFallbackSkipsMissingFilesAndCharacterOnlyTracks()
{
    TEST("musicFallbackSkipsMissingFilesAndCharacterOnlyTracks");
    const ScopedTestDirectory temp("sokoban-audio-music-fallback");
    writePlaybackFixture(temp.path() / "tone.wav");
    const auto manifest = playbackManifest(false, R"(
        {"character":"bard","file":"tone.wav"},
        {"puzzle":9,"file":"tone.wav"},
        {"puzzle":4,"file":"missing-puzzle.wav"},
        {"puzzle":0,"file":"missing-overworld.wav"},
        {"puzzle":2,"file":"tone.wav"})");
    AudioSystem audio(temp.path(), manifest, audioTest::NoDevice {});
    audio.playMusicForPuzzle(PuzzleId { 4 });
    CHECK(audio.activeMusicForTest() == 4); // The lowest available puzzle ID.
    static_cast<void>(audio.renderFramesForTest(1024));
    const auto cursor = audio.musicCursorForTest();
    CHECK(cursor > 0);
    audio.playMusicForPuzzle(PuzzleId { 99 }, CharacterType::Knight);
    CHECK(audio.activeMusicForTest() == 4);
    CHECK(audio.musicCursorForTest() == cursor);
    audio.playMusicForPuzzle(PuzzleId { 9 });
    CHECK(audio.activeMusicForTest() == 1);
    audio.playMusicForPuzzle(std::nullopt, CharacterType::Bard);
    CHECK(audio.activeMusicForTest() == 0);

    const auto characterOnly = playbackManifest(false,
        R"({"character":"bard","file":"tone.wav"})");
    AudioSystem only(temp.path(), characterOnly, audioTest::NoDevice {});
    only.playMusicForPuzzle(PuzzleId { 99 });
    CHECK(only.activeMusicForTest() == -1);
    CHECK(only.musicCursorForTest() == 0);
    only.playMusicForPuzzle(std::nullopt, CharacterType::Bard);
    CHECK(only.activeMusicForTest() == 0);
    static_cast<void>(only.renderFramesForTest(1024));
    CHECK(only.musicCursorForTest() > 0);
    only.playMusicForPuzzle(PuzzleId { 99 }, CharacterType::Knight);
    CHECK(only.activeMusicForTest() == -1);
    CHECK(only.musicCursorForTest() == 0);
}

void testMovementLoopsFollowRequestsAndSuspendTogether()
{
    TEST("movementLoopsFollowRequestsAndSuspendTogether");
    const ScopedTestDirectory temp("sokoban-audio-movement-loops");
    writePlaybackFixture(temp.path() / "tone.wav");
    const auto manifest = playbackManifest(false);
    AudioSystem audio(temp.path(), manifest, audioTest::NoDevice {});
    audio.setMasterVolume(1.0f);
    constexpr std::array<std::string_view, 3> names {
        "robot-travel", "ice-slide", "lily-drift",
    };
    const MovementLoopState all { .robotTravel = true, .iceSlide = true, .lilyDrift = true };
    audio.update(0.016f, { .movement = all });
    for (const auto name : names) CHECK(audio.loopRequestedForTest(name));
    CHECK(sampleEnergy(audio.renderFramesForTest(1024)) > 0.0f);
    audio.update(0.016f, { .movement = { .iceSlide = true, .lilyDrift = true } });
    CHECK(!audio.loopRequestedForTest("robot-travel"));
    CHECK(audio.loopRequestedForTest("ice-slide"));
    CHECK(audio.loopRequestedForTest("lily-drift"));
    for (const float dt : { 0.0f, -0.1f, std::numeric_limits<float>::quiet_NaN() }) {
        audio.update(dt, { .movement = all });
        for (const auto name : names) CHECK(!audio.loopRequestedForTest(name));
    }
    audio.update(0.016f, { .movement = all });
    for (const auto name : names) CHECK(audio.loopRequestedForTest(name));
    audio.update(0.016f);
    for (const auto name : names) CHECK(!audio.loopRequestedForTest(name));
    static_cast<void>(audio.renderFramesForTest(48000));
    CHECK(sampleEnergy(audio.renderFramesForTest(512)) == 0.0f);
}

} // namespace

int main()
{
    try {
        testDistanceAndTuning();
        testNearestTileMixingAndReset();
        testCoveredSourcesAndPortals();
        testListenerUsesAnimatedControlledHero();
        testStartupAudioUsesUnicodePaths();
        testSeededVariationSelectionIsRepeatable();
        testOneShotOverlapCapAndReuse();
        testDelayedReservationsAndLiveVolumes();
        testFootstepPoolAndSuspendedMovement();
        testRewardTailSurvivesWorldReplacement();
        testMusicContextFallbackOverrideAndCursorContinuity();
        testMusicFallbackSkipsMissingFilesAndCharacterOnlyTracks();
        testMovementLoopsFollowRequestsAndSuspendTogether();
    } catch (const std::exception& error) {
        std::cerr << "FAIL [" << currentTest << "]: " << error.what() << '\n';
        return 1;
    }
    if (failures != 0) {
        return 1;
    }
    std::cout << "AtmosphericAudioTests: " << checks << " checks passed\n";
    return 0;
}
