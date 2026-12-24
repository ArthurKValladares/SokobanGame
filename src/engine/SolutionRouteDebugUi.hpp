#pragma once

#include <filesystem>
#include <memory>
#include <string_view>

namespace sokoban {

class AnimationCatalog;

// Developer editor for small saved routes assembled from campaign solutions.
// Catalog scans are cached; filesystem/model work is owned here, while running
// a route is deferred by Application until its current UI frame has ended.
class SolutionRouteDebugUi {
public:
    // The solutions and the saved routes are kept beside the campaign.
    explicit SolutionRouteDebugUi(const std::filesystem::path& campaignRoot);
    ~SolutionRouteDebugUi();
    SolutionRouteDebugUi(const SolutionRouteDebugUi&) = delete;
    SolutionRouteDebugUi& operator=(const SolutionRouteDebugUi&) = delete;

    struct Context {
        const AnimationCatalog& animations;
        // A route was asked for and has not started yet.
        bool runPending = false;
        // Why no route can be run now, or nothing.
        std::string_view runUnavailable;
    };
    // Returns the file of the route to run, if that was asked for.
    [[nodiscard]] const std::filesystem::path* draw(const Context& context);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sokoban
