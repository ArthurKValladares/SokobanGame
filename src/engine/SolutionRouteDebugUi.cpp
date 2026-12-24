#include "engine/SolutionRouteDebugUi.hpp"

#include "engine/AnimationCatalog.hpp"
#include "engine/DebugUiColors.hpp"
#include "engine/DebugUiWidgets.hpp"
#include "engine/Lookup.hpp"
#include "engine/PathText.hpp"
#include "engine/SolutionRoute.hpp"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <future>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sokoban {
namespace {

using debugUi::button;
using debugUi::Label;
using debugUi::paragraph;

constexpr const char* tooManyPuzzles = "A route can contain at most 256 puzzles.";
constexpr const char* saveAsPopup = "Save route as";
constexpr const char* deletePopup = "Delete saved route";

void help(std::string_view explanation)
{
    debugUi::tooltip(explanation, ImGuiHoveredFlags_AllowWhenDisabled);
}

// Puts the button that comes next on the same line if it fits there.
void nextToolbarButton(const char* label)
{
    const ImGuiStyle& style = ImGui::GetStyle();
    const float width = ImGui::CalcTextSize(label, nullptr, true).x + style.FramePadding.x * 2.0f;
    const float contentRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    // Window layout state survives a tooltip drawn after the previous button.
    const float lineRight = ImGui::GetCurrentWindow()->DC.CursorPosPrevLine.x;
    if (lineRight + style.ItemSpacing.x + width <= contentRight) ImGui::SameLine();
}

// A puzzle of the campaign, with the text its line shows.
struct RoutePuzzle {
    PuzzleId id;
    std::string label;
    std::size_t inputs = 0;
    bool available = false;
    // Where its solution is, or why there is none.
    std::string detail;
};

struct SavedRoute {
    std::filesystem::path file;
    // The name of the file, which a route is saved under.
    std::string slug;
    std::string label;
    std::optional<SolutionRoute> route;
    std::string error;
};

struct Catalog {
    std::vector<RoutePuzzle> puzzles;
    std::vector<SavedRoute> routes;
};

std::vector<SavedRoute> savedRoutes(const std::filesystem::path& directory)
{
    std::vector<SavedRoute> routes;
    for (SolutionRouteDocument& document : listSolutionRoutes(directory)) {
        SavedRoute& route = routes.emplace_back(SavedRoute {
            .file = document.file,
            .slug = pathText(document.file.stem()),
            .route = std::move(document.route),
            .error = std::move(document.error),
        });
        route.label = route.route ? route.route->name : route.slug;
        if (!route.error.empty()) route.label += " (unavailable)";
    }
    return routes;
}

std::vector<RoutePuzzle> campaignPuzzles(const std::filesystem::path& campaignRoot,
    const std::filesystem::path& solutionsRoot, const AnimationCatalog& animations)
{
    std::vector<RoutePuzzle> puzzles;
    for (SolutionRouteSource& source : scanSolutionRouteSources(campaignRoot, solutionsRoot, &animations)) {
        const bool available = source.available();
        puzzles.push_back({
            .id = source.location,
            .label = std::move(source.label),
            .inputs = source.inputs,
            .available = available,
            .detail = available ? pathText(source.solutionFile) : std::move(source.error),
        });
    }
    std::ranges::sort(puzzles, {}, &RoutePuzzle::id);
    return puzzles;
}

} // namespace

struct SolutionRouteDebugUi::Impl {
    explicit Impl(const std::filesystem::path& campaign)
        : campaignRoot(campaign)
        , solutionsRoot(campaign.parent_path() / "solutions")
        , routesRoot(campaign.parent_path() / "profiling" / "routes")
        , routesRootText(pathText(routesRoot))
    {
    }

    const std::filesystem::path campaignRoot;
    const std::filesystem::path solutionsRoot;
    const std::filesystem::path routesRoot;
    const std::string routesRootText;

    Catalog catalog;
    std::future<Catalog> scan;
    bool scanned = false;
    bool selectFirstAfterScan = true;

    SolutionRoute draft;
    SolutionRoute saved;
    // Where the draft was loaded from or saved to; both are empty for a new
    // route.
    std::filesystem::path selectedFile;
    std::string selectedSlug;
    std::string documentError;

    std::string status;
    bool statusError = false;
    std::string saveAsName;
    std::string popupError;

    [[nodiscard]] bool dirty() const { return draft != saved; }
    [[nodiscard]] bool scanning() const { return scan.valid(); }
    [[nodiscard]] bool busy(const Context& context) const { return scanning() || context.runPending; }

    void setStatus(std::string text, bool error = false)
    {
        status = std::move(text);
        statusError = error;
    }

    void open(const SavedRoute& route)
    {
        selectedFile = route.file;
        selectedSlug = route.slug;
        documentError = route.error;
        draft = route.route.value_or(SolutionRoute { .name = route.slug });
        saved = draft;
        selectFirstAfterScan = false;
    }

    void openNew()
    {
        draft = {};
        saved = {};
        selectedFile.clear();
        selectedSlug.clear();
        documentError.clear();
        selectFirstAfterScan = false;
    }

    void beginScan(const AnimationCatalog& animations)
    {
        try {
            scan = std::async(std::launch::async,
                [campaign = campaignRoot, solutions = solutionsRoot, routes = routesRoot, animations] {
                    return Catalog { campaignPuzzles(campaign, solutions, animations), savedRoutes(routes) };
                });
            setStatus("Checking campaign solutions...");
        } catch (const std::exception& error) {
            scanned = true;
            setStatus("Could not refresh routes: " + std::string(error.what()), true);
        }
    }

    void collectScan()
    {
        if (!scanning() || scan.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        scanned = true;
        try {
            catalog = scan.get();
            if (!dirty()) {
                if (!selectedFile.empty()) {
                    const SavedRoute* route = findIn(catalog.routes, selectedFile, &SavedRoute::file);
                    if (route != nullptr) open(*route);
                    else openNew();
                } else if (selectFirstAfterScan && !catalog.routes.empty()) {
                    open(catalog.routes.front());
                }
            }
            setStatus("Checked " + std::to_string(catalog.puzzles.size()) + " puzzles; " +
                std::to_string(availableCount()) + " solutions available.");
        } catch (const std::exception& error) {
            setStatus("Could not refresh routes: " + std::string(error.what()), true);
        }
    }

    [[nodiscard]] std::size_t availableCount() const
    {
        return static_cast<std::size_t>(std::ranges::count(catalog.puzzles, true, &RoutePuzzle::available));
    }

    [[nodiscard]] const RoutePuzzle* findPuzzle(PuzzleId id) const
    {
        return findIn(catalog.puzzles, id, &RoutePuzzle::id);
    }

    // Why the puzzles that were chosen do not make a route, or nothing.
    [[nodiscard]] Label puzzlesError() const
    {
        if (draft.puzzles.empty()) return Label("%s", "Select at least one puzzle with an available solution.");
        if (draft.puzzles.size() > solutionRouteMaximumPuzzles) return Label("%s", tooManyPuzzles);
        for (const PuzzleId id : draft.puzzles) {
            const RoutePuzzle* puzzle = findPuzzle(id);
            if (puzzle == nullptr || !puzzle->available) {
                return Label("Puzzle %d has no available solution. Remove it or refresh the catalog.", id.value);
            }
        }
        return {};
    }

    // Why the draft cannot be saved under a name, or nothing.
    [[nodiscard]] Label saveError(std::string_view name) const
    {
        return validSolutionRouteSlug(name) ? puzzlesError() : Label("%s",
            "Use 1-64 letters, digits, '-' or '_' for the route name; start with a letter or digit.");
    }

    void refreshLibrary()
    {
        try {
            catalog.routes = savedRoutes(routesRoot);
        } catch (const std::exception& error) {
            setStatus(status + " Could not refresh the saved list: " + error.what(), true);
        }
    }

    // Saves the draft as `name`, in a new file or over the one that is open. A
    // name that changed moves the file, unless the old one is to be kept.
    bool save(const std::string& name, bool keepOld)
    {
        if (const Label error = saveError(name); !error.empty()) {
            setStatus(std::string(error), true);
            return false;
        }
        const std::string oldSlug = keepOld ? std::string {} : selectedSlug;
        const bool overwrite = oldSlug == name;
        try {
            SolutionRoute output = draft;
            output.name = name;
            selectedFile = saveSolutionRoute(routesRoot, name, output, overwrite);
            selectedSlug = name;
            draft = std::move(output);
            saved = draft;
            documentError.clear();
            setStatus("Saved " + name + '.');
        } catch (const std::exception& error) {
            setStatus("Could not save route: " + std::string(error.what()), true);
            return false;
        }
        if (!oldSlug.empty() && !overwrite) {
            try {
                removeSolutionRoute(routesRoot, oldSlug);
            } catch (const std::exception& error) {
                setStatus("Saved " + name + "; the previous route " + oldSlug +
                    " could not be removed: " + error.what(), true);
            }
        }
        refreshLibrary();
        return true;
    }

    bool removeSelected()
    {
        try {
            removeSolutionRoute(routesRoot, selectedSlug);
        } catch (const std::exception& error) {
            setStatus("Could not delete route: " + std::string(error.what()), true);
            return false;
        }
        setStatus("Deleted " + selectedSlug + '.');
        openNew();
        refreshLibrary();
        return true;
    }

    void openPopup(const char* name)
    {
        popupError.clear();
        ImGui::OpenPopup(name);
    }

    void drawLibrary(const Context& context)
    {
        const bool canOpen = !busy(context) && !dirty();
        ImGui::SeparatorText("Saved routes");
        if (button("New route", canOpen)) {
            openNew();
            setStatus("New route: choose a name and puzzles.");
        }
        help("Save or revert changes before opening another route.");
        nextToolbarButton("Refresh");
        if (button("Refresh", !busy(context))) beginScan(context.animations);
        help("Refresh saved routes and campaign solution availability.");
        if (ImGui::BeginChild("SavedRouteList", { 0.0f, 135.0f }, ImGuiChildFlags_Borders)) {
            if (catalog.routes.empty()) ImGui::TextDisabled("No saved routes. Create one below.");
            ImGui::BeginDisabled(!canOpen);
            for (const SavedRoute& route : catalog.routes) {
                ImGui::PushID(route.slug.c_str());
                if (ImGui::Selectable(route.label.c_str(), selectedSlug == route.slug)) open(route);
                if (!route.error.empty()) help(route.error);
                ImGui::PopID();
            }
            ImGui::EndDisabled();
        }
        ImGui::EndChild();
        if (dirty()) ImGui::TextDisabled("Save or revert changes before switching routes.");
        debugUi::note(routesRootText);
    }

    void drawDraft(const Context& context)
    {
        ImGui::SeparatorText("Route");
        ImGui::BeginDisabled(busy(context));
        ImGui::InputText("Name", &draft.name);
        if (ImGui::TreeNode("Playback settings")) {
            ImGui::InputScalar("Random seed", ImGuiDataType_U32, &draft.randomSeed);
            ImGui::TreePop();
        }
        const Label error = saveError(draft.name);
        const bool opened = !selectedFile.empty();
        if (button("Save route", error.empty() && (dirty() || !opened))) save(draft.name, false);
        nextToolbarButton("Save as...");
        if (button("Save as...", puzzlesError().empty())) {
            saveAsName = draft.name.empty() ? "new-route" : draft.name + "-copy";
            openPopup(saveAsPopup);
        }
        nextToolbarButton("Revert changes");
        if (button("Revert changes", dirty())) {
            draft = saved;
            setStatus("Reverted unsaved changes.");
        }
        nextToolbarButton("Delete...");
        if (button("Delete...", opened && !dirty())) openPopup(deletePopup);
        ImGui::EndDisabled();
        if (!error.empty()) paragraph(error);
        if (!documentError.empty()) ImGui::TextWrapped("Saved file: %s", documentError.c_str());
        if (dirty()) {
            ImGui::TextColored(debugUiColors::warning(), "Unsaved changes");
        } else if (opened) {
            ImGui::TextDisabled("Saved");
        }
    }

    void drawPuzzle(const RoutePuzzle& puzzle)
    {
        bool chosen = contains(draft.puzzles, puzzle.id);
        const bool full = !chosen && draft.puzzles.size() >= solutionRouteMaximumPuzzles;
        ImGui::BeginDisabled((!puzzle.available && !chosen) || full);
        if (ImGui::Checkbox("##Puzzle", &chosen)) {
            if (chosen) draft.puzzles.push_back(puzzle.id);
            else std::erase(draft.puzzles, puzzle.id);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        debugUi::text(puzzle.label);
        ImGui::SameLine();
        if (puzzle.available) {
            ImGui::TextDisabled("%zu inputs", puzzle.inputs);
        } else {
            ImGui::TextColored(debugUiColors::warning(), "Unavailable");
        }
        help(full ? std::string_view(tooManyPuzzles) : puzzle.detail);
    }

    void drawPuzzles(const Context& context)
    {
        const std::size_t available = availableCount();
        ImGui::SeparatorText("Choose puzzles");
        ImGui::Text("%zu selected / %zu available / %zu total", draft.puzzles.size(), available,
            catalog.puzzles.size());
        ImGui::BeginDisabled(busy(context));
        if (button("All available", available != 0 && available <= solutionRouteMaximumPuzzles)) {
            draft.puzzles.clear();
            for (const RoutePuzzle& puzzle : catalog.puzzles) {
                if (puzzle.available) draft.puzzles.push_back(puzzle.id);
            }
        }
        if (available > solutionRouteMaximumPuzzles) help("Choose up to 256 puzzles per route.");
        nextToolbarButton("None");
        if (button("None", !draft.puzzles.empty())) draft.puzzles.clear();
        if (ImGui::BeginChild("RoutePuzzleCatalog", { 0.0f, 270.0f }, ImGuiChildFlags_Borders)) {
            for (const RoutePuzzle& puzzle : catalog.puzzles) {
                ImGui::PushID(puzzle.id.value);
                drawPuzzle(puzzle);
                ImGui::PopID();
            }
            if (catalog.puzzles.empty()) {
                ImGui::TextDisabled("No campaign puzzles found. Check the catalog status and refresh.");
            }
        }
        ImGui::EndChild();
        ImGui::EndDisabled();
    }

    void drawPlaybackOrder(const Context& context)
    {
        auto& puzzles = draft.puzzles;
        ImGui::SeparatorText("Playback order");
        if (puzzles.empty()) ImGui::TextDisabled("Select puzzles above to build a route.");
        ImGui::BeginDisabled(busy(context));
        std::optional<std::size_t> removed;
        // The later one of two puzzles to swap.
        std::optional<std::size_t> swapped;
        for (std::size_t index = 0; index < puzzles.size(); ++index) {
            ImGui::PushID(static_cast<int>(index));
            if (debugUi::smallButton("Up", index != 0)) swapped = index;
            nextToolbarButton("Down");
            if (debugUi::smallButton("Down", index + 1 != puzzles.size())) swapped = index + 1;
            nextToolbarButton("Remove");
            if (ImGui::SmallButton("Remove")) removed = index;
            ImGui::SameLine();
            const RoutePuzzle* puzzle = findPuzzle(puzzles[index]);
            ImGui::Text("%zu. %s%s", index + 1,
                puzzle != nullptr ? puzzle->label.c_str() : Label("Puzzle %d", puzzles[index].value),
                puzzle != nullptr && puzzle->available ? "" : " (unavailable)");
            ImGui::PopID();
        }
        if (removed) {
            puzzles.erase(puzzles.begin() + static_cast<std::ptrdiff_t>(*removed));
        } else if (swapped) {
            std::swap(puzzles[*swapped - 1], puzzles[*swapped]);
        }
        ImGui::EndDisabled();
    }

    // The end of a popup: a button that does what it is for and one that does
    // not. The popup stays open to show the error if that fails.
    void drawPopupButtons(const char* label, bool enabled, const auto& act)
    {
        if (!popupError.empty()) paragraph(popupError);
        if (button(label, enabled)) {
            if (act()) ImGui::CloseCurrentPopup();
            else popupError = status;
        }
        nextToolbarButton("Cancel");
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    }

    void drawPopups(const Context& context)
    {
        if (ImGui::BeginPopupModal(saveAsPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::InputText("New name", &saveAsName);
            ImGui::TextDisabled("Letters, digits, '-' and '_'; at most 64 characters.");
            const Label error = saveError(saveAsName);
            if (!error.empty()) paragraph(error);
            drawPopupButtons("Save copy", error.empty() && !busy(context), [&] { return save(saveAsName, true); });
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupModal(deletePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Delete saved route '%s'?", selectedSlug.c_str());
            drawPopupButtons("Delete route", !busy(context), [&] { return removeSelected(); });
            ImGui::EndPopup();
        }
    }

    [[nodiscard]] bool drawRun(const Context& context)
    {
        ImGui::Separator();
        const bool pressed = button("Run saved route",
            !busy(context) && context.runUnavailable.empty() && !dirty() && !selectedFile.empty() &&
                documentError.empty() && saveError(draft.name).empty());
        if (dirty()) help("Save the route before running it.");
        if (!context.runUnavailable.empty()) {
            help(context.runUnavailable);
            paragraph(context.runUnavailable);
        } else if (context.runPending) {
            ImGui::TextDisabled("Preparing performance run...");
        }
        return pressed;
    }

    void drawStatus() const
    {
        if (status.empty()) return;
        if (statusError) ImGui::PushStyleColor(ImGuiCol_Text, debugUiColors::warning());
        paragraph(status);
        if (statusError) ImGui::PopStyleColor();
    }
};

SolutionRouteDebugUi::SolutionRouteDebugUi(const std::filesystem::path& campaignRoot)
    : impl_(std::make_unique<Impl>(campaignRoot))
{
}

SolutionRouteDebugUi::~SolutionRouteDebugUi() = default;

const std::filesystem::path* SolutionRouteDebugUi::draw(const Context& context)
{
    impl_->collectScan();
    if (!impl_->scanned && !impl_->scanning()) impl_->beginScan(context.animations);
    ImGui::PushID(this);
    ImGui::TextWrapped("Create a saved performance route from campaign solutions. "
        "Run closes this editor and starts an isolated performance run.");
    impl_->drawLibrary(context);
    impl_->drawDraft(context);
    impl_->drawPuzzles(context);
    impl_->drawPlaybackOrder(context);
    const bool run = impl_->drawRun(context);
    if (run) impl_->setStatus("Starting isolated performance run...");
    impl_->drawStatus();
    impl_->drawPopups(context);
    ImGui::PopID();
    return run ? &impl_->selectedFile : nullptr;
}

} // namespace sokoban
