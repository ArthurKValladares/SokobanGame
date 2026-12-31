#include "engine/DemoMode.hpp"

#include "engine/AtomicFile.hpp"
#include "engine/Log.hpp"
#include "engine/PathText.hpp"
#include "engine/PlayerProfile.hpp"
#include "engine/RuntimeContent.hpp"
#include "engine/SaveStore.hpp"
#include "engine/text/ShellText.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>

#include <array>
#include <chrono>
#include <exception>
#include <format>
#include <mutex>
#include <string_view>
#include <system_error>
#include <utility>

namespace sokoban {
namespace {

std::filesystem::path pathFromUtf8(std::string_view text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

} // namespace

struct DemoMode::SaveDialog {
    std::mutex mutex;
    std::optional<std::filesystem::path> selected;
    std::string error;
    bool finished = false;
    // The dialog reads these until it is done.
    std::string filterName;
    std::array<SDL_DialogFileFilter, 1> filters {};
    std::string defaultLocation;

    // SDL may call this on another thread.
    static void SDLCALL complete(void* userData, const char* const* files, int)
    {
        const std::unique_ptr<std::shared_ptr<SaveDialog>> owner(static_cast<std::shared_ptr<SaveDialog>*>(userData));
        SaveDialog& dialog = **owner;
        const std::lock_guard lock(dialog.mutex);
        if (files == nullptr) dialog.error = SDL_GetError();
        else if (files[0] != nullptr) dialog.selected = pathFromUtf8(files[0]);
        dialog.finished = true;
    }
};

bool runtimeContentIsDemo()
{
    std::error_code error;
    return std::filesystem::is_regular_file(demoListPath(runtimeContentRootPath() / "campaign"), error);
}

std::filesystem::path defaultSaveDirectory()
{
    return SaveStore::preferencePath("Sokoban3D", runtimeContentIsDemo() ? "Sokoban3D Demo" : "Sokoban3D");
}

DemoMode::DemoMode(DemoList levels, std::filesystem::path opinionsFile)
    : list(std::move(levels))
    , opinions(std::move(opinionsFile))
{
}

void DemoMode::refreshSolved(const PlayerProfile& profile)
{
    solved.clear();
    for (const DemoGroup& group : list.groups) {
        for (const DemoLevel& level : group.levels) {
            const auto* progress = profile.progressForPuzzle({ level.number });
            if (progress == nullptr || !progress->completed) continue;
            solved.push_back({ level.number, progress->bestMoves, progress->bestTimeSeconds });
        }
    }
}

void DemoMode::keepOpinion()
{
    const auto changed = screen.takeChangedOpinion();
    if (!changed) return;
    try {
        opinions.keep(*changed);
    } catch (const std::exception& error) {
        log::error(log::Category::Persistence) << "Could not save the opinions: " << error.what();
        screen.setNotice(trf(ShellText::DemoOpinionNotKept, { { "reason", error.what() } }), true);
    }
}

void DemoMode::share(SDL_Window* window)
{
    if (dialog_) return;
    dialog_ = std::make_shared<SaveDialog>();
    dialog_->filterName = tr(ShellText::DemoShareFileType);
    dialog_->filters = { { { dialog_->filterName.c_str(), "json" } } };
    if (const char* downloads = SDL_GetUserFolder(SDL_FOLDER_DOWNLOADS)) dialog_->defaultLocation = downloads;
    dialog_->defaultLocation += "sokoban-demo-opinions.json";
    SDL_ShowSaveFileDialog(SaveDialog::complete, new std::shared_ptr<SaveDialog>(dialog_), window,
        dialog_->filters.data(), static_cast<int>(dialog_->filters.size()), dialog_->defaultLocation.c_str());
}

void DemoMode::finishSharing()
{
    if (!dialog_) return;
    const auto dialog = dialog_;
    const std::lock_guard lock(dialog->mutex);
    if (!dialog->finished) return;
    dialog_.reset();
    std::string failure = dialog->error;
    if (failure.empty() && dialog->selected) {
        auto file = *dialog->selected;
        if (!file.has_extension()) file += ".json";
        try {
            const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
            atomicFile::write(file, sharedOpinionsText(list, opinions, solved, std::format("{:%FT%TZ}", now)));
            log::info(log::Category::Persistence) << "Shared the opinions as a file.";
            screen.setNotice(trf(ShellText::DemoShared, {
                { "file", pathText(file.filename()) },
                { "folder", pathText(file.parent_path().has_filename() ? file.parent_path().filename() : file.parent_path()) } }), false);
        } catch (const std::exception& error) {
            failure = error.what();
        }
    }
    if (!failure.empty()) {
        log::error(log::Category::Persistence) << "Could not share the opinions: " << failure;
        screen.setNotice(trf(ShellText::DemoShareFailed, { { "reason", failure } }), true);
    }
}

} // namespace sokoban
