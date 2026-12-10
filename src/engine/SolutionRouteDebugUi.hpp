#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace sokoban {

class AnimationCatalog;

// Developer editor for small saved routes assembled from campaign solutions.
// Catalog scans are cached; filesystem/model work is owned here, while running
// a route is deferred by Application until its current UI frame has ended.
class SolutionRouteDebugUi {
public:
    struct Context {
        std::filesystem::path campaignRoot;
        std::filesystem::path solutionsRoot;
        std::filesystem::path routesRoot;
        const AnimationCatalog* animations = nullptr;
        std::function<void(std::filesystem::path)> run;
        bool runPending = false;
        bool runAvailable = true;
        std::string status;
    };

    SolutionRouteDebugUi();
    ~SolutionRouteDebugUi();
    SolutionRouteDebugUi(const SolutionRouteDebugUi&) = delete;
    SolutionRouteDebugUi& operator=(const SolutionRouteDebugUi&) = delete;

    void draw(const Context& context);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sokoban
