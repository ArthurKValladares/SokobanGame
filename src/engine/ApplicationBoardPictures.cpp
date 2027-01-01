#include "engine/Application.hpp"

#include "engine/ApplicationBoardPictures.hpp"
#include "engine/BoardSketch.hpp"
#include "engine/Log.hpp"
#include "engine/render/PngWriter.hpp"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>

// A run that plays a list of moves on one board and saves pictures of it, for
// whoever makes levels without the Maker. See docs/level-tools.md.

namespace sokoban {
namespace {

// Loading goes on over many frames. These many in a row have to need nothing.
constexpr int framesToBeLoaded = 10;
constexpr std::chrono::seconds longestLoad { 180 };

// Without a place for a picture in the moves, one before and one after them.
MoveScript scriptOf(const std::string& moves)
{
    auto keys = MoveScript::parse(moves);
    if (!keys) throw std::invalid_argument("--play can only have the moves U D L R A G C Z S, ., * and !");
    if (keys->find_first_of("*!") == std::string::npos) *keys = keys->empty() ? "*" : "*" + *keys + "*";
    return MoveScript(std::move(*keys));
}

} // namespace

void Application::openPicturedBoard()
{
    boardPictures_ = std::make_unique<BoardPictures>(scriptOf(options_.boardMoves));
    std::filesystem::create_directories(options_.evidenceOutputDirectory);
    log::info(log::Category::Application) << "Taking pictures of " << options_.boardFile << '.';
    const auto& puzzles = campaign_.puzzles();
    if (puzzles.empty() || !campaign_.startPuzzle(playerProfile_, puzzles.front())) {
        throw std::runtime_error("The campaign has no puzzle for the board to stand in for");
    }
    loadCurrentWorld();
}

// The scene stands still until all of it is there, and then moves in fixed
// steps, so that the same moves always give the same pictures.
float Application::advanceBoardPictures(GameplayLoop::InputFrame& input)
{
    BoardPictures& run = *boardPictures_;
    if (run.loadedFrames < framesToBeLoaded) {
        const auto loading = renderer_.assetLoadingStats();
        const bool loaded = loading.visiblePendingAssets == 0 && loading.pendingModels == 0 &&
            loading.pendingTextures == 0 && loading.activeCpuJobs == 0;
        run.loadedFrames = loaded ? run.loadedFrames + 1 : 0;
        if (std::chrono::steady_clock::now() - run.started > longestLoad)
            throw std::runtime_error("The board's models and textures did not finish loading");
        return 0.0f;
    }
    if (run.waitingForAssets) return 0.0f;
    run.step = run.script.advance(played_.session, input);
    return 1.0f / 60.0f;
}

bool Application::boardPictureDue() const
{
    const BoardPictures& run = *boardPictures_;
    return run.step == MoveScript::Step::Picture || (run.loadedFrames >= framesToBeLoaded && run.script.filming());
}

// Also while the board loads, as a frame has to be drawn to ask for what it needs.
bool Application::drawsBoardPictureFrame() const
{
    const BoardPictures& run = *boardPictures_;
    return run.loadedFrames < framesToBeLoaded || boardPictureDue() || run.script.nearPicture();
}

void Application::takeBoardPictureIfDue()
{
    BoardPictures& run = *boardPictures_;
    if (boardPictureDue()) {
        if (!visibleAssetsLoaded()) {
            if (!run.waitingForAssets) run.started = std::chrono::steady_clock::now();
            if (std::chrono::steady_clock::now() - run.started > longestLoad)
                throw std::runtime_error("What a picture shows did not finish loading");
            run.waitingForAssets = true;
            return;
        }
        run.waitingForAssets = false;
        const std::string number = std::to_string(++run.taken);
        const auto path = options_.evidenceOutputDirectory /
            ("picture-" + std::string(number.size() < 2 ? "0" : "") + number + ".png");
        writeRgbaPng(path, renderer_.captureRenderedFrame());
        log::info(log::Category::Application) << "Saved " << path.string() << ", after " << run.script.pressed()
                                              << (run.script.pressed() == 1 ? " key." : " keys.");
    }
    if (run.step == MoveScript::Step::Done) running_ = false;
    run.step = MoveScript::Step::Wait;
}

} // namespace sokoban
