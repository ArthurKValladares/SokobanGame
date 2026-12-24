#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

namespace sokoban {

// The one absolute way to write a path, whatever `.` and `..` it came with.
// Nothing is looked up on disk except the working directory.
[[nodiscard]] inline std::filesystem::path normalizedPath(const std::filesystem::path& path)
{
    return std::filesystem::absolute(path).lexically_normal();
}

[[nodiscard]] inline bool samePath(const std::filesystem::path& left, const std::filesystem::path& right)
{
    return normalizedPath(left) == normalizedPath(right);
}

// Whether `path` is `folder` or somewhere in it.
[[nodiscard]] inline bool isInFolder(const std::filesystem::path& path, const std::filesystem::path& folder)
{
    const auto inner = normalizedPath(path);
    const auto outer = normalizedPath(folder);
    return std::mismatch(outer.begin(), outer.end(), inner.begin(), inner.end()).first == outer.end();
}

// Only the letters of ASCII change.
[[nodiscard]] inline std::string lowercase(std::string text)
{
    std::ranges::transform(text, text.begin(),
        [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return text;
}

// The same for every spelling of a relative path, to compare it with others or
// look it up: Windows does not tell `Rock.png` from `rock.png`.
[[nodiscard]] inline std::string pathKey(const std::filesystem::path& path)
{
    std::string key = path.lexically_normal().generic_string();
#ifdef _WIN32
    key = lowercase(std::move(key));
#endif
    return key;
}

// A path from a file that may have been written on Windows, with `\` in it.
[[nodiscard]] inline std::filesystem::path portablePath(std::string text)
{
    std::ranges::replace(text, '\\', '/');
    return std::filesystem::path(std::move(text)).lexically_normal();
}

} // namespace sokoban
