#include "engine/AllocationTracker.hpp"

#if SOKOBAN_TRACK_ALLOCATIONS

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
#include <malloc.h>
#endif

namespace sokoban::allocationTracker {
namespace {

constexpr std::size_t maximumDepth = 40;
constexpr std::size_t maximumSites = 8192;

// One distinct call stack. Fixed storage throughout: the tracker cannot
// allocate from inside the allocation operator.
struct Site {
    std::uint64_t hash = 0;
    std::array<void*, maximumDepth> stack {};
    std::uint32_t depth = 0;
    bool frameThread = false;
    std::uint64_t count = 0;
    std::uint64_t bytes = 0;
    std::uint64_t frames = 0;
    std::uint64_t lastFrame = 0;
};

std::array<Site, maximumSites> sites;
std::mutex sitesMutex;
std::atomic_bool measuring = false;
std::uint64_t currentFrame = 0;
constexpr std::uint64_t warmupFromEnvironment = ~std::uint64_t {};
std::uint64_t warmupFrames = warmupFromEnvironment;
std::uint64_t measuredFrames = 0;
std::uint64_t framesThatAllocated = 0;
std::uint64_t lastAllocatingFrame = 0;
std::uint64_t lostSites = 0;
thread_local bool isFrameThread = false;
thread_local int paused = 0;

[[nodiscard]] std::uint64_t environmentNumber(const char* name, std::uint64_t fallback)
{
    char text[32] {};
#ifdef _WIN32
    const DWORD length = GetEnvironmentVariableA(name, text, sizeof(text));
    if (length == 0 || length >= sizeof(text)) return fallback;
#else
    const char* const value = std::getenv(name);
    if (!value) return fallback;
    std::snprintf(text, sizeof(text), "%s", value);
#endif
    return std::strtoull(text, nullptr, 10);
}

void record(std::size_t size) noexcept
{
    if (!measuring.load(std::memory_order_relaxed) || paused != 0) return;
#if defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL != 0
    // MSVC's checked iterators allocate one of these for every container,
    // even an empty one. Optimized builds have none and count every size.
    if (size == sizeof(std::_Container_proxy)) return;
#endif
    std::array<void*, maximumDepth> stack {};
    std::uint32_t depth = 0;
#ifdef _WIN32
    depth = CaptureStackBackTrace(2, static_cast<DWORD>(stack.size()), stack.data(), nullptr);
#endif
    std::uint64_t hash = isFrameThread ? 1469598103934665603ULL : 1099511628211ULL;
    for (std::uint32_t index = 0; index < depth; ++index) {
        hash = (hash ^ reinterpret_cast<std::uintptr_t>(stack[index])) * 1099511628211ULL;
    }
    hash |= 1;
    const std::scoped_lock lock(sitesMutex);
    if (isFrameThread && lastAllocatingFrame != currentFrame) {
        lastAllocatingFrame = currentFrame;
        ++framesThatAllocated;
    }
    for (std::size_t probe = 0; probe < maximumSites; ++probe) {
        Site& site = sites[(hash + probe) % maximumSites];
        if (site.hash != 0 && site.hash != hash) continue;
        if (site.hash == 0) {
            site.hash = hash;
            site.stack = stack;
            site.depth = depth;
            site.frameThread = isFrameThread;
        }
        ++site.count;
        site.bytes += size;
        if (site.lastFrame != currentFrame) {
            site.lastFrame = currentFrame;
            ++site.frames;
        }
        return;
    }
    ++lostSites;
}

void writeStack(std::FILE* file, const Site& site)
{
#ifdef _WIN32
    const HANDLE process = GetCurrentProcess();
    for (std::uint32_t index = 0; index < site.depth; ++index) {
        // A return address belongs to the call before it.
        const DWORD64 address = reinterpret_cast<DWORD64>(site.stack[index]) - 1;
        const DWORD inlined = SymAddrIncludeInlineTrace(process, address);
        DWORD context = 0;
        DWORD unused = 0;
        if (inlined != 0) {
            (void)SymQueryInlineTrace(process, address, 0, address, address, &context, &unused);
        }
        for (DWORD level = 0; level <= inlined; ++level) {
            alignas(SYMBOL_INFO) std::array<char, sizeof(SYMBOL_INFO) + 512> storage {};
            auto* const symbol = reinterpret_cast<SYMBOL_INFO*>(storage.data());
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
            symbol->MaxNameLen = 511;
            IMAGEHLP_LINE64 line {};
            line.SizeOfStruct = sizeof(line);
            DWORD64 symbolOffset = 0;
            DWORD lineOffset = 0;
            const bool last = level == inlined;
            const BOOL named = last
                ? SymFromAddr(process, address, &symbolOffset, symbol)
                : SymFromInlineContext(process, address, context + level, &symbolOffset, symbol);
            const BOOL placed = last
                ? SymGetLineFromAddr64(process, address, &lineOffset, &line)
                : SymGetLineFromInlineContext(
                      process, address, context + level, 0, &lineOffset, &line);
            std::fprintf(file, "    %.180s", named ? symbol->Name : "?");
            if (placed) std::fprintf(file, "  %s:%lu", line.FileName, line.LineNumber);
            std::fputc('\n', file);
        }
    }
#else
    (void)file;
    (void)site;
#endif
}

} // namespace

void beginFrame(std::uint64_t frameIndex)
{
    if (warmupFrames == warmupFromEnvironment) {
        warmupFrames = environmentNumber("SOKOBAN_ALLOCATION_WARMUP", 600);
    }
    isFrameThread = true;
    if (frameIndex <= warmupFrames) return;
    currentFrame = frameIndex;
    ++measuredFrames;
    measuring.store(true, std::memory_order_release);
}

void endFrame() { measuring.store(false, std::memory_order_release); }

Pause::Pause() { ++paused; }
Pause::~Pause() { --paused; }

std::uint64_t frameLimit()
{
    static const std::uint64_t limit = environmentNumber("SOKOBAN_ALLOCATION_FRAMES", 0);
    return limit;
}

Totals totals()
{
    const std::scoped_lock lock(sitesMutex);
    Totals result;
    for (const Site& site : sites) {
        result.count += site.count;
        result.bytes += site.bytes;
    }
    return result;
}

void reset()
{
    const std::scoped_lock lock(sitesMutex);
    std::ranges::fill(sites, Site {});
    measuredFrames = framesThatAllocated = lastAllocatingFrame = lostSites = 0;
}

void setWarmup(std::uint64_t frames) { warmupFrames = frames; }

void writeReport()
{
    endFrame();
    const char* path = "frame-allocations.txt";
#ifdef _WIN32
    static std::array<char, 1024> configured {};
    const DWORD length = GetEnvironmentVariableA("SOKOBAN_ALLOCATION_REPORT",
        configured.data(), static_cast<DWORD>(configured.size()));
    if (length != 0 && length < configured.size()) path = configured.data();
    std::FILE* file = nullptr;
    if (fopen_s(&file, path, "w") != 0) return;
#else
    std::FILE* const file = std::fopen(path, "w");
    if (!file) return;
#endif
    writeReport(file);
    std::fclose(file);
}

void writeReport(std::FILE* file)
{
    endFrame();
#ifdef _WIN32
    static const bool symbolsReady = [] {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS);
        return SymInitialize(GetCurrentProcess(), nullptr, TRUE) != FALSE;
    }();
    (void)symbolsReady;
#endif
    const std::scoped_lock lock(sitesMutex);
    const auto end = std::partition(sites.begin(), sites.end(),
        [](const Site& site) { return site.hash != 0; });
    std::sort(sites.begin(), end, [](const Site& left, const Site& right) {
        if (left.frameThread != right.frameThread) return left.frameThread;
        if (left.frames != right.frames) return left.frames > right.frames;
        return left.count > right.count;
    });
    std::uint64_t count = 0;
    std::uint64_t bytes = 0;
    for (auto site = sites.begin(); site != end; ++site) {
        if (!site->frameThread) continue;
        count += site->count;
        bytes += site->bytes;
    }
    std::fprintf(file,
        "frames=%llu allocating_frames=%llu frame_thread_count=%llu frame_thread_bytes=%llu lost=%llu\n",
        static_cast<unsigned long long>(measuredFrames),
        static_cast<unsigned long long>(framesThatAllocated),
        static_cast<unsigned long long>(count),
        static_cast<unsigned long long>(bytes),
        static_cast<unsigned long long>(lostSites));
    for (auto site = sites.begin(); site != end; ++site) {
        std::fprintf(file, "\n%s frames=%llu count=%llu bytes=%llu\n",
            site->frameThread ? "FRAME" : "OTHER-THREAD",
            static_cast<unsigned long long>(site->frames),
            static_cast<unsigned long long>(site->count),
            static_cast<unsigned long long>(site->bytes));
        writeStack(file, *site);
    }
}

} // namespace sokoban::allocationTracker

namespace {

void* trackedAllocate(std::size_t size) noexcept
{
    sokoban::allocationTracker::record(size);
    return std::malloc(size == 0 ? 1 : size);
}

void* trackedAllocate(std::size_t size, std::align_val_t alignment) noexcept
{
    sokoban::allocationTracker::record(size);
    const std::size_t boundary = static_cast<std::size_t>(alignment);
#ifdef _WIN32
    return _aligned_malloc(size == 0 ? 1 : size, boundary);
#else
    return std::aligned_alloc(boundary, (std::max<std::size_t>(size, 1) + boundary - 1) & ~(boundary - 1));
#endif
}

void alignedFree(void* pointer) noexcept
{
#ifdef _WIN32
    _aligned_free(pointer);
#else
    std::free(pointer);
#endif
}

template <typename... Alignment>
void* allocateOrThrow(std::size_t size, Alignment... alignment)
{
    void* const result = trackedAllocate(size, alignment...);
    if (!result) throw std::bad_alloc();
    return result;
}

} // namespace

// The array and nothrow forms of the standard library forward to these.
void* operator new(std::size_t size) { return allocateOrThrow(size); }
void* operator new(std::size_t size, std::align_val_t alignment)
{
    return allocateOrThrow(size, alignment);
}
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::align_val_t) noexcept { alignedFree(pointer); }
void operator delete(void* pointer, std::size_t, std::align_val_t) noexcept { alignedFree(pointer); }

#endif
