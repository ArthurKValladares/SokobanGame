#include "engine/AtomicFile.hpp"
#include "engine/ContentPipelineParts.hpp"
#include "engine/Paths.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <system_error>

namespace sokoban {
namespace fs = std::filesystem;

namespace contentPipeline {

std::string contentIndexText(
    const std::vector<ContentFile>& files, std::uintmax_t totalBytes, std::string_view gameVersion)
{
    std::string text = "format 1\n";
    text += "game-version " + std::string(gameVersion) + '\n';
    text += "file-count " + std::to_string(files.size()) + '\n';
    text += "total-bytes " + std::to_string(totalBytes) + '\n';
    for (const ContentFile& file : files) {
        const std::string relative = file.destination.generic_string();
        if (relative.empty() || relative.find_first_of("\r\n") != std::string::npos) {
            throw std::runtime_error(
                "content path cannot be represented in content.index: " + file.destination.string());
        }
        text += "file " + std::to_string(file.size) + ' ' + relative + '\n';
    }
    return text;
}

void forEachPackageFile(const fs::path& root,
    const std::function<void(const fs::directory_entry&, const fs::path&)>& visit)
{
    std::error_code error;
    // A failed increment ends the walk.
    for (fs::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
        const fs::directory_entry& entry = *it;
        if (entry.is_symlink(error) || error) {
            throw std::runtime_error(
                "runtime content package contains a symbolic link: " + entry.path().string());
        }
        if (entry.is_directory(error) && !error) continue;
        if (error || !entry.is_regular_file(error) || error) {
            throw std::runtime_error(
                "runtime content package contains an unsupported artifact: " + entry.path().string());
        }
        visit(entry, entry.path().lexically_relative(root));
    }
    if (error) throw std::runtime_error("cannot enumerate runtime content: " + error.message());
}

} // namespace contentPipeline

namespace {

using namespace contentPipeline;

// Reads a content.index from the top. Every error names the file.
class IndexReader {
public:
    explicit IndexReader(const fs::path& path) : path_(path), file_(path, std::ios::binary)
    {
        if (!file_) throw std::runtime_error("cannot read runtime content index: " + path.string());
    }

    [[noreturn]] void fail(std::string_view what) const
    {
        throw std::runtime_error(std::string(what) + ": " + path_.string());
    }

    // The two lines that every index starts with.
    std::string gameVersion()
    {
        const auto format = line("");
        const auto version = line("game-version ");
        if (format != "format 1" || !version || version->empty()) {
            fail("unsupported or corrupt runtime content index");
        }
        return *version;
    }

    std::uintmax_t number(std::string_view field)
    {
        const auto text = line(std::string(field) + ' ');
        if (!text) failField(field);
        return parsed(*text, field);
    }

    struct File {
        fs::path relative;
        std::uintmax_t size = 0;
    };

    File file()
    {
        const auto text = line("file ");
        if (!text) fail("truncated runtime content index");
        const std::size_t space = text->find(' ');
        if (space == std::string::npos || space + 1 == text->size()) {
            fail("invalid file entry in runtime content index");
        }
        const std::uintmax_t size = parsed(std::string_view(*text).substr(0, space), "file size");
        const fs::path listed(text->substr(space + 1));
        fs::path relative = normalizedRelativePath(listed, "content index path");
        if (relative.generic_string() != listed.generic_string()) {
            fail("non-canonical file path in runtime content index");
        }
        if (relative == contentIndexName) fail("runtime content index cannot list itself");
        return { std::move(relative), size };
    }

    void end()
    {
        std::string extra;
        if (std::getline(file_, extra) || !file_.eof()) {
            fail("runtime content index has unexpected trailing data");
        }
    }

private:
    // The next line without its prefix, or nothing if it has another one.
    std::optional<std::string> line(std::string_view prefix)
    {
        std::string text;
        if (!std::getline(file_, text) || !text.starts_with(prefix)) return std::nullopt;
        return text.substr(prefix.size());
    }

    [[noreturn]] void failField(std::string_view field) const
    {
        fail("invalid " + std::string(field) + " in runtime content index");
    }

    std::uintmax_t parsed(std::string_view text, std::string_view field) const
    {
        std::uintmax_t value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (text.empty() || error != std::errc {} || end != text.data() + text.size()) failField(field);
        return value;
    }

    const fs::path& path_;
    std::ifstream file_;
};

void addBytes(std::uintmax_t& total, std::uintmax_t size, const fs::path& indexPath)
{
    if (total > std::numeric_limits<std::uintmax_t>::max() - size) {
        throw std::runtime_error("runtime content byte total overflows: " + indexPath.string());
    }
    total += size;
}

} // namespace

void validateContentPackage(const fs::path& root, std::string_view expectedGameVersion)
{
    const fs::path packageRoot = canonicalRoot(root, "runtime content");
    const fs::path indexPath = packageRoot / contentIndexName;
    const fs::path manifestPath = packageRoot / "manifest.json";
    std::error_code error;
    if (!fs::is_regular_file(indexPath, error) || error) {
        throw std::runtime_error("runtime content is missing or was not staged: " + indexPath.string());
    }
    if (!fs::is_regular_file(manifestPath, error) || error) {
        throw std::runtime_error("runtime asset manifest is missing: " + manifestPath.string());
    }

    IndexReader index(indexPath);
    if (index.gameVersion() != expectedGameVersion) index.fail("unsupported or corrupt runtime content index");
    const std::uintmax_t declaredCount = index.number("file-count");
    const std::uintmax_t declaredTotal = index.number("total-bytes");
    std::map<std::string, IndexReader::File> remaining;
    std::uintmax_t total = 0;
    for (std::uintmax_t i = 0; i < declaredCount; ++i) {
        IndexReader::File file = index.file();
        addBytes(total, file.size, indexPath);
        if (!remaining.try_emplace(pathKey(file.relative), std::move(file)).second) {
            index.fail("duplicate file entry in runtime content index");
        }
    }
    index.end();
    if (total != declaredTotal) index.fail("runtime content byte total does not match index");

    // Match entries as we walk the package. The iterator supplies the actual
    // paths and can reuse metadata gathered during directory enumeration.
    forEachPackageFile(packageRoot, [&](const fs::directory_entry& entry, const fs::path& relative) {
        if (relative == contentIndexName) return;
        const auto expected = remaining.find(pathKey(relative));
        if (expected == remaining.end()) {
            throw std::runtime_error("runtime content file is missing from index: " + relative.string());
        }
        // Windows keys fold case, but a directory can enable case-sensitive
        // names. A differently spelled index path must still resolve there.
        const auto& [listed, size] = expected->second;
        std::error_code entryError;
        if (relative != listed &&
            (!fs::equivalent(entry.path(), packageRoot / listed, entryError) || entryError)) {
            throw std::runtime_error("runtime content file is missing or invalid: " + listed.string());
        }
        if (entry.file_size(entryError) != size || entryError) {
            throw std::runtime_error("runtime content file size does not match index: " + relative.string());
        }
        remaining.erase(expected);
    });
    if (!remaining.empty()) {
        throw std::runtime_error("runtime content file is missing or invalid: " +
            remaining.begin()->second.relative.string());
    }
}

bool refreshContentPackageIndex(const fs::path& root)
{
    std::error_code error;
    const fs::path requested = root / contentIndexName;
    const bool exists = fs::exists(requested, error);
    if (error) {
        throw std::runtime_error(
            "cannot inspect runtime content index: " + requested.string() + ": " + error.message());
    }
    if (!exists) return false;
    if (!fs::is_regular_file(requested, error) || error) {
        throw std::runtime_error("runtime content index is not a regular file: " + requested.string());
    }

    const fs::path packageRoot = canonicalRoot(root, "runtime content");
    const fs::path indexPath = packageRoot / contentIndexName;
    const std::string gameVersion = [&] {
        IndexReader index(indexPath);
        std::string version = index.gameVersion();
        if (version.find('\r') != std::string::npos) index.fail("invalid game version in runtime content index");
        return version;
    }();
    fs::remove(packageRoot / (std::string(contentIndexName) + ".tmp"), error);
    if (error) {
        throw std::runtime_error("cannot clean temporary runtime content index: " + error.message());
    }

    std::vector<ContentFile> files;
    std::uintmax_t total = 0;
    forEachPackageFile(packageRoot, [&](const fs::directory_entry& entry, const fs::path& relative) {
        if (relative == contentIndexName) return;
        const std::uintmax_t size = entry.file_size();
        addBytes(total, size, indexPath);
        files.push_back({ .source = {}, .destination = relative, .size = size });
    });
    std::ranges::sort(files, {}, [](const ContentFile& file) { return pathKey(file.destination); });
    atomicFile::write(indexPath, contentIndexText(files, total, gameVersion));
    validateContentPackage(packageRoot, gameVersion);
    return true;
}

} // namespace sokoban
