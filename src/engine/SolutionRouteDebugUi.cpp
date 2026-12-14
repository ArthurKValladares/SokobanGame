#include "engine/SolutionRouteDebugUi.hpp"

#include "engine/AnimationCatalog.hpp"
#include "engine/PathText.hpp"
#include "engine/SolutionRoute.hpp"

#include <algorithm>
#include <chrono>
#include <future>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#if SOKOBAN_ENABLE_DEBUG_UI
#include "engine/DebugUiColors.hpp"
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>
#endif

namespace sokoban {
namespace {

#if SOKOBAN_ENABLE_DEBUG_UI
std::string puzzleLabel(PuzzleId location)
{
    return "Puzzle " + std::to_string(location.value);
}

bool locationLess(PuzzleId left, PuzzleId right)
{
    return left < right;
}

std::string routeSlug(const std::filesystem::path& file)
{
    return pathText(file.stem());
}

void showHelp(std::string_view text)
{
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%.*s", static_cast<int>(text.size()), text.data());
    }
}

void nextToolbarButton(const char* label)
{
    const auto& style = ImGui::GetStyle();
    const float buttonWidth = ImGui::CalcTextSize(label, nullptr, true).x +
        style.FramePadding.x * 2.0f;
    const float contentRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    // Window layout state survives a tooltip drawn after the previous button.
    const float nextRight = ImGui::GetCurrentWindow()->DC.CursorPosPrevLine.x +
        style.ItemSpacing.x + buttonWidth;
    if (nextRight <= contentRight) ImGui::SameLine();
}

struct CatalogSnapshot {
    std::vector<SolutionRouteSource> sources;
    std::vector<SolutionRouteDocument> routes;
};
#endif

} // namespace

struct SolutionRouteDebugUi::Impl {
#if SOKOBAN_ENABLE_DEBUG_UI
    std::filesystem::path campaignRoot;
    std::filesystem::path solutionsRoot;
    std::filesystem::path routesRoot;
    std::vector<SolutionRouteSource> sources;
    std::vector<SolutionRouteDocument> routes;
    std::future<CatalogSnapshot> scan;
    bool scanned = false;
    bool selectFirstAfterScan = true;
    SolutionRoute draft;
    SolutionRoute saved;
    std::filesystem::path selectedFile;
    std::string documentError;
    std::string status;
    bool statusError = false;
    std::string saveAsName;
    std::filesystem::path deleteTarget;
    std::string popupError;

    [[nodiscard]] bool dirty() const { return draft != saved; }
    [[nodiscard]] bool scanning() const { return scan.valid(); }

    void setStatus(std::string text, bool error = false)
    {
        status = std::move(text);
        statusError = error;
    }

    void loadDocument(const SolutionRouteDocument& document)
    {
        selectedFile = document.file;
        documentError = document.error;
        draft = document.route.value_or(SolutionRoute { routeSlug(document.file), {}, 0x534f4b4fU });
        saved = draft;
        selectFirstAfterScan = false;
    }

    void newDocument()
    {
        draft = SolutionRoute {};
        saved = draft;
        selectedFile.clear();
        documentError.clear();
        selectFirstAfterScan = false;
    }

    void beginScan(const Context& context)
    {
        if (scanning()) return;
        const std::optional<AnimationCatalog> animations = context.animations
            ? std::optional<AnimationCatalog>(*context.animations) : std::nullopt;
        const auto root = campaignRoot;
        const auto solutions = solutionsRoot;
        const auto directory = routesRoot;
        try {
            scan = std::async(std::launch::async,
                [root, solutions, directory, animations] {
                    CatalogSnapshot result;
                    result.sources = scanSolutionRouteSources(root, solutions,
                        animations ? &*animations : nullptr);
                    std::ranges::sort(result.sources, [](const auto& left, const auto& right) {
                        return locationLess(left.location, right.location);
                    });
                    result.routes = listSolutionRoutes(directory);
                    return result;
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
        try {
            auto snapshot = scan.get();
            sources = std::move(snapshot.sources);
            routes = std::move(snapshot.routes);
            scanned = true;
            if (selectFirstAfterScan && !dirty() && selectedFile.empty() && !routes.empty()) {
                loadDocument(routes.front());
            } else if (!selectedFile.empty() && !dirty()) {
                const auto found = std::ranges::find(routes, selectedFile, &SolutionRouteDocument::file);
                if (found != routes.end()) {
                    loadDocument(*found);
                } else {
                    newDocument();
                }
            }
            const auto available = std::ranges::count_if(sources, &SolutionRouteSource::available);
            setStatus("Checked " + std::to_string(sources.size()) + " puzzles; " +
                std::to_string(available) + " solutions available.");
        } catch (const std::exception& error) {
            scanned = true;
            setStatus("Could not refresh routes: " + std::string(error.what()), true);
        }
    }

    [[nodiscard]] const SolutionRouteSource* findSource(PuzzleId location) const
    {
        const auto found = std::ranges::find(sources, location, &SolutionRouteSource::location);
        return found == sources.end() ? nullptr : &*found;
    }

    [[nodiscard]] bool selected(PuzzleId location) const
    {
        return std::ranges::find(draft.puzzles, location) != draft.puzzles.end();
    }

    void select(PuzzleId location, bool value)
    {
        if (value) {
            if (!selected(location) && draft.puzzles.size() < solutionRouteMaximumPuzzles) {
                draft.puzzles.push_back(location);
            }
        } else {
            std::erase(draft.puzzles, location);
        }
    }

    [[nodiscard]] std::string validationErrorForName(std::string_view name) const
    {
        if (!validSolutionRouteSlug(name)) {
            return "Use 1-64 letters, digits, '-' or '_' for the route name; start with a letter or digit.";
        }
        if (draft.puzzles.empty()) return "Select at least one puzzle with an available solution.";
        if (draft.puzzles.size() > solutionRouteMaximumPuzzles) return "A route can contain at most 256 puzzles.";
        for (const auto location : draft.puzzles) {
            const auto* source = findSource(location);
            if (source == nullptr || !source->available()) {
                return puzzleLabel(location) + " has no available solution. Remove it or refresh the catalog.";
            }
        }
        return {};
    }

    [[nodiscard]] std::string validationError() const
    {
        return validationErrorForName(draft.name);
    }

    void refreshLibrary()
    {
        try {
            routes = listSolutionRoutes(routesRoot);
        } catch (const std::exception& error) {
            setStatus(status + " Could not refresh the saved list: " + error.what(), true);
        }
    }

    bool saveDraft(std::string name, bool saveAs)
    {
        const auto error = validationErrorForName(name);
        if (!error.empty()) {
            setStatus(error, true);
            return false;
        }
        auto output = draft;
        output.name = std::move(name);
        const auto oldFile = selectedFile;
        const auto oldSlug = oldFile.empty() ? std::string {} : routeSlug(oldFile);
        const bool rename = !saveAs && !oldFile.empty() && oldSlug != output.name;
        const bool overwrite = !saveAs && !oldFile.empty() && !rename;
        try {
            const auto file = saveSolutionRoute(routesRoot, output.name, output, overwrite);
            selectedFile = file;
            draft = std::move(output);
            saved = draft;
            documentError.clear();
            setStatus("Saved " + draft.name + '.');
            if (rename) {
                try {
                    removeSolutionRoute(routesRoot, oldSlug);
                } catch (const std::exception& removeError) {
                    setStatus("Saved " + draft.name + "; the previous route " + oldSlug +
                        " could not be removed: " + removeError.what(), true);
                }
            }
            refreshLibrary();
            return true;
        } catch (const std::exception& saveError) {
            setStatus("Could not save route: " + std::string(saveError.what()), true);
            return false;
        }
    }

    void drawLibrary(const Context& context)
    {
        ImGui::SeparatorText("Saved routes");
        ImGui::BeginDisabled(scanning() || context.runPending || dirty());
        if (ImGui::Button("New route")) {
            newDocument();
            setStatus("New route: choose a name and puzzles.");
        }
        ImGui::EndDisabled();
        showHelp("Save or revert changes before opening another route.");
        nextToolbarButton("Refresh");
        ImGui::BeginDisabled(scanning() || context.runPending);
        if (ImGui::Button("Refresh")) beginScan(context);
        ImGui::EndDisabled();
        showHelp("Refresh saved routes and campaign solution availability.");
        if (ImGui::BeginChild("SavedRouteList", { 0.0f, 135.0f }, ImGuiChildFlags_Borders)) {
            if (routes.empty()) ImGui::TextDisabled("No saved routes. Create one below.");
            for (const auto& document : routes) {
                const auto name = document.route ? document.route->name : routeSlug(document.file);
                const auto label = name + (document.error.empty() ? "" : " (unavailable)");
                ImGui::PushID(pathText(document.file).c_str());
                ImGui::BeginDisabled(scanning() || context.runPending || dirty());
                if (ImGui::Selectable(label.c_str(), selectedFile == document.file)) loadDocument(document);
                ImGui::EndDisabled();
                if (!document.error.empty()) showHelp(document.error);
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        if (dirty()) ImGui::TextDisabled("Save or revert changes before switching routes.");
        ImGui::TextDisabled("%s", pathText(routesRoot).c_str());
    }

    void drawDraftActions(const Context& context)
    {
        ImGui::SeparatorText("Route");
        ImGui::BeginDisabled(scanning() || context.runPending);
        ImGui::InputText("Name", &draft.name);
        if (ImGui::TreeNode("Playback settings")) {
            ImGui::InputScalar("Random seed", ImGuiDataType_U32, &draft.randomSeed);
            ImGui::TreePop();
        }
        const auto error = validationError();
        ImGui::BeginDisabled(!error.empty() || (!dirty() && !selectedFile.empty()));
        if (ImGui::Button("Save route")) (void)saveDraft(draft.name, false);
        ImGui::EndDisabled();
        nextToolbarButton("Save as...");
        bool puzzlesUsable = !draft.puzzles.empty();
        for (const auto location : draft.puzzles) {
            const auto* source = findSource(location);
            puzzlesUsable = puzzlesUsable && source != nullptr && source->available();
        }
        ImGui::BeginDisabled(!puzzlesUsable);
        if (ImGui::Button("Save as...")) {
            saveAsName = draft.name.empty() ? "new-route" : draft.name + "-copy";
            popupError.clear();
            ImGui::OpenPopup("Save route as");
        }
        ImGui::EndDisabled();
        nextToolbarButton("Revert changes");
        ImGui::BeginDisabled(!dirty());
        if (ImGui::Button("Revert changes")) {
            draft = saved;
            setStatus("Reverted unsaved changes.");
        }
        ImGui::EndDisabled();
        nextToolbarButton("Delete...");
        ImGui::BeginDisabled(selectedFile.empty() || dirty());
        if (ImGui::Button("Delete...")) {
            deleteTarget = selectedFile;
            popupError.clear();
            ImGui::OpenPopup("Delete saved route");
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        if (!error.empty()) ImGui::TextWrapped("%s", error.c_str());
        if (!documentError.empty()) ImGui::TextWrapped("Saved file: %s", documentError.c_str());
        if (dirty()) {
            ImGui::TextColored(debugUiColors::warning(), "Unsaved changes");
        } else if (!selectedFile.empty()) {
            ImGui::TextDisabled("Saved");
        }
    }

    void drawPuzzleCatalog(const Context& context)
    {
        ImGui::SeparatorText("Choose puzzles");
        const auto available = static_cast<std::size_t>(std::ranges::count_if(sources,
            &SolutionRouteSource::available));
        ImGui::Text("%zu selected / %zu available / %zu total", draft.puzzles.size(), available, sources.size());
        ImGui::BeginDisabled(scanning() || context.runPending);
        ImGui::BeginDisabled(available == 0 || available > solutionRouteMaximumPuzzles);
        if (ImGui::Button("All available")) {
            draft.puzzles.clear();
            for (const auto& source : sources) {
                if (source.available()) draft.puzzles.push_back(source.location);
            }
        }
        ImGui::EndDisabled();
        if (available > solutionRouteMaximumPuzzles) showHelp("Choose up to 256 puzzles per route.");
        nextToolbarButton("None");
        ImGui::BeginDisabled(draft.puzzles.empty());
        if (ImGui::Button("None")) draft.puzzles.clear();
        ImGui::EndDisabled();
        if (ImGui::BeginChild("RoutePuzzleCatalog", { 0.0f, 270.0f }, ImGuiChildFlags_Borders)) {
            for (const auto& source : sources) {
                ImGui::PushID(source.location.value);
                bool checked = selected(source.location);
                const bool capacity = draft.puzzles.size() >= solutionRouteMaximumPuzzles && !checked;
                ImGui::BeginDisabled((!source.available() && !checked) || capacity);
                const auto label = source.label.empty() ? puzzleLabel(source.location) : source.label;
                if (ImGui::Checkbox("##Puzzle", &checked)) select(source.location, checked);
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::TextUnformatted(label.c_str());
                ImGui::SameLine();
                if (source.available()) {
                    ImGui::TextDisabled("%zu inputs", source.inputs);
                    showHelp(pathText(source.solutionFile));
                } else {
                    ImGui::TextColored(debugUiColors::warning(), "Unavailable");
                    showHelp(source.error);
                }
                if (capacity) showHelp("A route can contain at most 256 puzzles.");
                ImGui::PopID();
            }
            if (sources.empty()) ImGui::TextDisabled("No campaign puzzles found. Check the catalog status and refresh.");
        }
        ImGui::EndChild();
        ImGui::EndDisabled();
    }

    void drawPlaybackOrder(const Context& context)
    {
        ImGui::SeparatorText("Playback order");
        if (draft.puzzles.empty()) ImGui::TextDisabled("Select puzzles above to build a route.");
        ImGui::BeginDisabled(scanning() || context.runPending);
        std::optional<std::size_t> remove;
        std::optional<std::pair<std::size_t, int>> reorder;
        for (std::size_t index = 0; index < draft.puzzles.size(); ++index) {
            ImGui::PushID(static_cast<int>(index));
            ImGui::BeginDisabled(index == 0);
            const bool moveUp = ImGui::SmallButton("Up");
            ImGui::EndDisabled();
            nextToolbarButton("Down");
            ImGui::BeginDisabled(index + 1 == draft.puzzles.size());
            const bool moveDown = ImGui::SmallButton("Down");
            ImGui::EndDisabled();
            nextToolbarButton("Remove");
            if (ImGui::SmallButton("Remove")) remove = index;
            ImGui::SameLine();
            const auto* source = findSource(draft.puzzles[index]);
            const auto label = source && !source->label.empty() ? source->label : puzzleLabel(draft.puzzles[index]);
            ImGui::Text("%zu. %s%s", index + 1, label.c_str(),
                source && source->available() ? "" : " (unavailable)");
            if (moveUp) reorder = std::pair { index, -1 };
            if (moveDown) reorder = std::pair { index, 1 };
            ImGui::PopID();
        }
        if (remove) draft.puzzles.erase(draft.puzzles.begin() + static_cast<std::ptrdiff_t>(*remove));
        else if (reorder) {
            const auto [index, direction] = *reorder;
            const auto next = direction < 0 ? index - 1 : index + 1;
            std::swap(draft.puzzles[index], draft.puzzles[next]);
        }
        ImGui::EndDisabled();
    }

    void drawDialogs(const Context& context)
    {
        if (ImGui::BeginPopupModal("Save route as", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::InputText("New name", &saveAsName);
            const bool valid = validSolutionRouteSlug(saveAsName);
            ImGui::TextDisabled("Letters, digits, '-' and '_'; at most 64 characters.");
            const auto selectionError = validationErrorForName(saveAsName);
            if (!selectionError.empty()) ImGui::TextWrapped("%s", selectionError.c_str());
            if (!popupError.empty()) ImGui::TextWrapped("%s", popupError.c_str());
            ImGui::BeginDisabled(!valid || !selectionError.empty() || context.runPending || scanning());
            if (ImGui::Button("Save copy")) {
                if (saveDraft(saveAsName, true)) ImGui::CloseCurrentPopup();
                else popupError = status;
            }
            ImGui::EndDisabled();
            nextToolbarButton("Cancel");
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupModal("Delete saved route", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Delete saved route '%s'?", routeSlug(deleteTarget).c_str());
            if (!popupError.empty()) ImGui::TextWrapped("%s", popupError.c_str());
            ImGui::BeginDisabled(deleteTarget.empty() || context.runPending || scanning());
            if (ImGui::Button("Delete route")) {
                try {
                    const auto slug = routeSlug(deleteTarget);
                    removeSolutionRoute(routesRoot, slug);
                    newDocument();
                    setStatus("Deleted " + slug + '.');
                    refreshLibrary();
                    ImGui::CloseCurrentPopup();
                } catch (const std::exception& error) {
                    setStatus("Could not delete route: " + std::string(error.what()), true);
                    popupError = status;
                }
            }
            ImGui::EndDisabled();
            nextToolbarButton("Cancel");
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
#endif
};

SolutionRouteDebugUi::SolutionRouteDebugUi()
    : impl_(std::make_unique<Impl>())
{
}

SolutionRouteDebugUi::~SolutionRouteDebugUi() = default;

void SolutionRouteDebugUi::draw(const Context& context)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    impl_->collectScan();
    const bool rootsChanged = impl_->campaignRoot != context.campaignRoot ||
        impl_->solutionsRoot != context.solutionsRoot || impl_->routesRoot != context.routesRoot;
    if (rootsChanged) {
        if (impl_->scanning()) {
            ImGui::TextDisabled("Waiting for the previous catalog refresh...");
            return;
        }
        impl_->campaignRoot = context.campaignRoot;
        impl_->solutionsRoot = context.solutionsRoot;
        impl_->routesRoot = context.routesRoot;
        impl_->sources.clear();
        impl_->routes.clear();
        impl_->newDocument();
        impl_->scanned = false;
        impl_->selectFirstAfterScan = true;
    }
    if (!impl_->scanned && !impl_->scanning()) impl_->beginScan(context);
    ImGui::PushID(this);
    ImGui::TextWrapped("Create a saved performance route from campaign solutions. "
        "Run closes this editor and starts an isolated performance run.");
    impl_->drawLibrary(context);
    impl_->drawDraftActions(context);
    impl_->drawPuzzleCatalog(context);
    impl_->drawPlaybackOrder(context);
    ImGui::Separator();
    const bool canRun = !impl_->scanning() && !context.runPending && context.runAvailable && !impl_->dirty() &&
        !impl_->selectedFile.empty() && impl_->documentError.empty() &&
        impl_->validationError().empty() && static_cast<bool>(context.run);
    ImGui::BeginDisabled(!canRun);
    if (ImGui::Button("Run saved route")) {
        try {
            context.run(impl_->selectedFile);
            impl_->setStatus("Starting isolated performance run...");
        } catch (const std::exception& error) {
            impl_->setStatus("Could not start route: " + std::string(error.what()), true);
        }
    }
    ImGui::EndDisabled();
    if (impl_->dirty()) showHelp("Save the route before running it.");
    if (!context.runAvailable && !context.status.empty()) showHelp(context.status);
    if (context.runPending && context.status.empty()) ImGui::TextDisabled("Preparing performance run...");
    if (!context.status.empty()) ImGui::TextWrapped("%s", context.status.c_str());
    if (!impl_->status.empty()) {
        if (impl_->statusError) {
            ImGui::PushStyleColor(ImGuiCol_Text, debugUiColors::warning());
        }
        ImGui::TextWrapped("%s", impl_->status.c_str());
        if (impl_->statusError) ImGui::PopStyleColor();
    }
    impl_->drawDialogs(context);
    ImGui::PopID();
#else
    (void)context;
#endif
}

} // namespace sokoban
