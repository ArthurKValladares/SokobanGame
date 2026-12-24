#include "engine/Log.hpp"

#include "engine/LogQueue.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <deque>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace sokoban::log {

std::string_view levelName(Level level)
{
    switch (level) {
    case Level::Debug: return "DEBUG";
    case Level::Info: return "INFO";
    case Level::Warning: return "WARN";
    case Level::Error: return "ERROR";
    }
    return "?";
}

std::string_view categoryName(Category category)
{
    switch (category) {
    case Category::General: return "GENERAL";
    case Category::Application: return "APP";
    case Category::Gameplay: return "GAMEPLAY";
    case Category::Rendering: return "RENDER";
    case Category::Assets: return "ASSETS";
    case Category::Audio: return "AUDIO";
    case Category::Persistence: return "SAVE";
    case Category::Input: return "INPUT";
    case Category::Editor: return "EDITOR";
    case Category::Tasks: return "TASKS";
    case Category::Logging: return "LOG";
    case Category::Count: break;
    }
    return "?";
}

namespace {

[[nodiscard]] std::string timestamp(
    std::chrono::system_clock::time_point time)
{
    const std::time_t seconds =
        std::chrono::system_clock::to_time_t(time);
    std::tm local {};
#if defined(_WIN32)
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    std::array<char, 16> clock {};
    const std::size_t written = std::strftime(
        clock.data(), clock.size(), "%H:%M:%S", &local);
    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            time.time_since_epoch()) %
        std::chrono::seconds(1);
    std::array<char, 24> result {};
    std::snprintf(
        result.data(),
        result.size(),
        "%.*s.%03lld",
        static_cast<int>(written),
        clock.data(),
        static_cast<long long>(milliseconds.count()));
    return result.data();
}

[[nodiscard]] std::string formatRecord(
    const detail::Record& record)
{
    return "[" + timestamp(record.timestamp) + "] [" +
        std::string(levelName(record.level)) + "] [" +
        std::string(categoryName(record.category)) + "] " +
        record.message + '\n';
}

[[nodiscard]] bool openLogFile(
    std::ofstream& file,
    const std::filesystem::path& path,
    std::uintmax_t& size)
{
    file.open(path, std::ios::out | std::ios::app);
    if (!file) {
        return false;
    }
    std::error_code error;
    size = std::filesystem::file_size(path, error);
    if (error) {
        // The stream is usable even when a filesystem provider cannot report
        // its size. Start counting new output rather than abandoning logging.
        size = 0;
    }
    return true;
}

[[nodiscard]] bool rotateLogFile(
    const std::filesystem::path& path,
    std::size_t archiveCount)
{
    std::error_code error;
    const auto archivePath = [&path](std::size_t index) {
        return std::filesystem::path(
            path.string() + '.' + std::to_string(index));
    };

    std::filesystem::remove(archivePath(archiveCount), error);
    if (error) {
        return false;
    }
    for (std::size_t index = archiveCount; index > 1; --index) {
        const std::filesystem::path source = archivePath(index - 1);
        const std::filesystem::path destination = archivePath(index);
        const bool exists = std::filesystem::exists(source, error);
        if (error) {
            return false;
        }
        if (exists) {
            std::filesystem::rename(source, destination, error);
            if (error) {
                return false;
            }
        }
    }
    std::filesystem::rename(path, archivePath(1), error);
    return !error;
}

// The file that the writer thread adds to. A new one is begun when it is full.
class LogFile {
public:
    // What went wrong and what was done since the last time it was asked.
    struct Events {
        bool failed = false;
        uint64_t rotations = 0;
        uint64_t rotationFailures = 0;
    };

    [[nodiscard]] bool isOpen() const { return stream_.is_open(); }
    [[nodiscard]] Events takeEvents() { return std::exchange(events_, {}); }

    // Moves on to another file, or to none when the path is empty.
    void open(const std::filesystem::path& path)
    {
        close();
        path_ = path;
        size_ = 0;
        if (path.empty()) return;
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        if (error || !openLogFile(stream_, path, size_)) events_.failed = true;
    }

    void write(const std::string& line, const Configuration& configuration)
    {
        if (!isOpen()) return;
        const std::uintmax_t most = configuration.maxFileBytes;
        if (most != 0 && size_ != 0 && line.size() > most - std::min(size_, most)) {
            rotate(configuration.maxArchivedFiles);
        }
        if (stream_) stream_ << line;
        if (stream_) size_ += line.size();
        else events_.failed = true;
    }

    void flush()
    {
        if (!isOpen()) return;
        stream_.flush();
        if (!stream_) events_.failed = true;
    }

    void close()
    {
        if (isOpen()) stream_.close();
        stream_.clear();
    }

private:
    void rotate(std::size_t archiveCount)
    {
        stream_.flush();
        close();
        if (rotateLogFile(path_, archiveCount)) {
            ++events_.rotations;
            stream_.open(path_, std::ios::out | std::ios::trunc);
            size_ = 0;
        } else {
            ++events_.rotationFailures;
            (void)openLogFile(stream_, path_, size_);
        }
    }

    std::ofstream stream_;
    std::filesystem::path path_;
    std::uintmax_t size_ = 0;
    Events events_;
};

class ProcessLogger {
public:
    ProcessLogger()
        : queue_(std::make_unique<detail::BoundedQueue>(
              configuration_.queueCapacity))
    {
    }

    ~ProcessLogger()
    {
        shutdown();
    }

    bool enabled(Level level)
    {
        if (static_cast<int>(level) >=
            minimumLevel_.load(std::memory_order_relaxed)) {
            return true;
        }
        filteredMessages_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    void enqueue(
        Level level,
        Category category,
        std::string message) noexcept
    {
        try {
            detail::Record record {
                .timestamp = std::chrono::system_clock::now(),
                .level = level,
                .category = category,
                .message = std::move(message),
            };
            std::lock_guard lock(mutex_);
            if (historyEnabled_) {
                try {
                    appendHistoryLocked(record);
                } catch (...) {
                    // The optional debug history must not interfere with the
                    // primary asynchronous sinks under memory pressure.
                    (void)0;
                }
            }
            if (stopping_) {
                noteDropLocked(category);
                return;
            }
            ensureWriterLocked();
            const detail::PushResult pushed =
                queue_->push(std::move(record));
            if (pushed.droppedCategory) {
                noteDropLocked(*pushed.droppedCategory);
            }
            if (pushed.accepted) {
                ++diagnostics_.enqueuedMessages;
            }
            wake_.notify_one();
        } catch (...) {
            // Logging must never terminate the process. Allocation failures
            // are intentionally invisible to the caller.
            (void)0;
        }
    }

    void configure(Configuration configuration)
    {
        configuration.queueCapacity =
            std::max<std::size_t>(configuration.queueCapacity, 1);
        configuration.flushInterval = std::max(
            configuration.flushInterval,
            std::chrono::milliseconds(1));
        if (configuration.maxFileBytes != 0) {
            configuration.maxArchivedFiles = std::max<std::size_t>(
                configuration.maxArchivedFiles, 1);
        }
        shutdown();
        std::lock_guard lock(mutex_);
        configuration_ = configuration;
        queue_ = std::make_unique<detail::BoundedQueue>(
            configuration_.queueCapacity);
        diagnostics_.queueCapacity = configuration_.queueCapacity;
    }

    void setMinimumLevel(Level level)
    {
        minimumLevel_.store(
            static_cast<int>(level),
            std::memory_order_relaxed);
    }

    void addFileSink(const std::filesystem::path& path)
    {
        std::lock_guard lock(mutex_);
        if (requestedFilePath_ == path &&
            diagnostics_.fileSinkOpen) {
            return;
        }
        requestedFilePath_ = path;
        ++fileConfigurationGeneration_;
        ensureWriterLocked();
        wake_.notify_one();
    }

    void flush()
    {
        std::unique_lock lock(mutex_);
        drained_.wait(lock, [this] { return !stopping_; });
        ensureWriterLocked();
        const uint64_t request = ++flushRequestGeneration_;
        wake_.notify_one();
        drained_.wait(lock, [&] {
            return flushCompletedGeneration_ >= request &&
                queue_->empty() &&
                pendingDroppedMessages_ == 0 &&
                !writerActive_;
        });
    }

    void shutdown()
    {
        std::thread writer;
        {
            std::unique_lock lock(mutex_);
            if (stopping_) {
                drained_.wait(lock, [this] { return !stopping_; });
                return;
            }
            if (!writer_.joinable()) {
                return;
            }
            stopping_ = true;
            wake_.notify_one();
            writer = std::move(writer_);
        }
        writer.join();
        {
            std::lock_guard lock(mutex_);
            stopping_ = false;
            drained_.notify_all();
        }
    }

    void reset()
    {
        shutdown();
        std::lock_guard lock(mutex_);
        configuration_ = {};
        queue_ = std::make_unique<detail::BoundedQueue>(
            configuration_.queueCapacity);
        requestedFilePath_.clear();
        fileConfigurationGeneration_ = 0;
        flushRequestGeneration_ = 0;
        flushCompletedGeneration_ = 0;
        pendingDroppedMessages_ = 0;
        diagnostics_ = {};
        diagnostics_.queueCapacity = configuration_.queueCapacity;
        historyEnabled_ = false;
        history_.clear();
        ++historyRevision_;
        filteredMessages_.store(0, std::memory_order_relaxed);
        minimumLevel_.store(
            static_cast<int>(Level::Info),
            std::memory_order_relaxed);
    }

    Diagnostics diagnostics()
    {
        std::lock_guard lock(mutex_);
        Diagnostics result = diagnostics_;
        result.filteredMessages =
            filteredMessages_.load(std::memory_order_relaxed);
        result.queuedMessages = queue_->size();
        result.queueCapacity = queue_->capacity();
        result.writerRunning = writer_.joinable();
        result.writerActive = writerActive_;
        return result;
    }

    void setHistoryEnabled(bool enabled)
    {
        std::lock_guard lock(mutex_);
        historyEnabled_ = enabled;
        if (!enabled && !history_.empty()) {
            history_.clear();
            ++historyRevision_;
        }
    }

    HistorySnapshot historySnapshot(
        std::optional<uint64_t> knownRevision)
    {
        std::lock_guard lock(mutex_);
        HistorySnapshot result { .revision = historyRevision_ };
        if (!knownRevision || *knownRevision != historyRevision_) {
            result.entries.assign(history_.begin(), history_.end());
        }
        return result;
    }

    bool updateHistory(HistorySnapshot& snapshot)
    {
        std::lock_guard lock(mutex_);
        if (snapshot.revision == historyRevision_) return false;
        snapshot.revision = historyRevision_;
        snapshot.entries.assign(history_.begin(), history_.end());
        return true;
    }

    void clearHistory()
    {
        std::lock_guard lock(mutex_);
        history_.clear();
        ++historyRevision_;
    }

private:
    void appendHistoryLocked(const detail::Record& record)
    {
        history_.push_back({
            .sequence = ++nextHistorySequence_,
            .timestamp = record.timestamp,
            .level = record.level,
            .category = record.category,
            .message = record.message,
        });
        if (history_.size() > historyCapacity) {
            history_.pop_front();
        }
        ++historyRevision_;
    }

    void ensureWriterLocked()
    {
        if (writer_.joinable() || stopping_) {
            return;
        }
        stopping_ = false;
        writer_ = std::thread([this] { writerMain(); });
    }

    void noteDropLocked(Category category)
    {
        ++diagnostics_.droppedMessages;
        ++pendingDroppedMessages_;
        const std::size_t index = static_cast<std::size_t>(category);
        if (index < diagnostics_.droppedByCategory.size()) {
            ++diagnostics_.droppedByCategory[index];
        }
    }

    // What the writer thread takes from the others for one round.
    struct Work {
        std::vector<detail::Record> records;
        uint64_t dropped = 0;
        uint64_t requestedFlush = 0;
        uint64_t fileConfiguration = 0;
        std::filesystem::path path;
        Configuration configuration;
        // Something asks for a flush: its time, a request or the end.
        bool flush = false;
    };

    Work waitForWork(uint64_t appliedFileConfiguration, std::chrono::steady_clock::time_point nextFlush)
    {
        std::unique_lock lock(mutex_);
        wake_.wait_until(lock, nextFlush, [&] {
            return stopping_ || !queue_->empty() || pendingDroppedMessages_ != 0 ||
                fileConfigurationGeneration_ != appliedFileConfiguration ||
                flushRequestGeneration_ > flushCompletedGeneration_;
        });
        const bool flushNow = std::chrono::steady_clock::now() >= nextFlush ||
            flushRequestGeneration_ > flushCompletedGeneration_;
        Work work {
            .records = queue_->takeAll(),
            .dropped = std::exchange(pendingDroppedMessages_, 0),
            .requestedFlush = flushRequestGeneration_,
            .fileConfiguration = fileConfigurationGeneration_,
            .path = requestedFilePath_,
            .configuration = configuration_,
            .flush = flushNow || stopping_,
        };
        writerActive_ = !work.records.empty() || work.dropped != 0 ||
            work.fileConfiguration != appliedFileConfiguration || flushNow;
        return work;
    }

    // Tells the others what was done. True when the writer is to stop.
    bool finishWork(const Work& work, LogFile& file)
    {
        const LogFile::Events events = file.takeEvents();
        std::lock_guard lock(mutex_);
        diagnostics_.writtenMessages += work.records.size();
        if (work.dropped != 0) ++diagnostics_.droppedMessageReports;
        if (work.flush) {
            ++diagnostics_.flushes;
            flushCompletedGeneration_ = std::max(flushCompletedGeneration_, work.requestedFlush);
        }
        if (events.failed) ++diagnostics_.fileSinkFailures;
        diagnostics_.fileRotations += events.rotations;
        diagnostics_.fileRotationFailures += events.rotationFailures;
        diagnostics_.fileSinkOpen = file.isOpen();
        writerActive_ = false;
        drained_.notify_all();
        return stopping_ && queue_->empty() && pendingDroppedMessages_ == 0;
    }

    void writerMain()
    {
        LogFile file;
        uint64_t appliedFileConfiguration = 0;
        auto nextFlush = std::chrono::steady_clock::now() + configuration_.flushInterval;
        bool stop = false;
        while (!stop) {
            Work work = waitForWork(appliedFileConfiguration, nextFlush);
            const bool echo = work.configuration.stderrEnabled;
            if (work.fileConfiguration != appliedFileConfiguration) {
                file.open(work.path);
                if (echo && !work.path.empty() && !file.isOpen()) {
                    std::cerr << "Log: could not open log file " << work.path.string() << '\n';
                }
                appliedFileConfiguration = work.fileConfiguration;
            }
            const auto write = [&](const detail::Record& record) {
                const std::string line = formatRecord(record);
                if (echo) std::cerr << line;
                file.write(line, work.configuration);
                work.flush |= record.level == Level::Error;
            };
            if (work.dropped != 0) {
                write({
                    .timestamp = std::chrono::system_clock::now(),
                    .level = Level::Warning,
                    .category = Category::Logging,
                    .message = "Dropped " + std::to_string(work.dropped) + " log message" +
                        (work.dropped == 1 ? "" : "s") + " because the queue was full",
                });
            }
            std::ranges::for_each(work.records, write);
            if (work.flush) {
                if (echo) std::cerr.flush();
                file.flush();
                nextFlush = std::chrono::steady_clock::now() + work.configuration.flushInterval;
            }
            stop = finishWork(work, file);
        }
        file.close();
        std::lock_guard lock(mutex_);
        diagnostics_.fileSinkOpen = false;
        writerActive_ = false;
        drained_.notify_all();
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable drained_;
    Configuration configuration_;
    std::unique_ptr<detail::BoundedQueue> queue_;
    std::thread writer_;
    std::filesystem::path requestedFilePath_;
    std::deque<Entry> history_;
    bool historyEnabled_ = false;
    uint64_t nextHistorySequence_ = 0;
    uint64_t historyRevision_ = 0;
    uint64_t fileConfigurationGeneration_ = 0;
    uint64_t flushRequestGeneration_ = 0;
    uint64_t flushCompletedGeneration_ = 0;
    uint64_t pendingDroppedMessages_ = 0;
    Diagnostics diagnostics_ {
        .queueCapacity = configuration_.queueCapacity,
    };
    std::atomic<int> minimumLevel_ {
        static_cast<int>(Level::Info) };
    std::atomic<uint64_t> filteredMessages_ { 0 };
    bool writerActive_ = false;
    bool stopping_ = false;
};

ProcessLogger& processLogger()
{
    static ProcessLogger logger;
    return logger;
}

} // namespace

void configure(Configuration configuration)
{
    processLogger().configure(configuration);
}

void setMinimumLevel(Level level)
{
    processLogger().setMinimumLevel(level);
}

void addFileSink(const std::filesystem::path& path)
{
    processLogger().addFileSink(path);
}

void flush()
{
    processLogger().flush();
}

void shutdown()
{
    processLogger().shutdown();
}

void reset()
{
    processLogger().reset();
}

Diagnostics diagnostics()
{
    return processLogger().diagnostics();
}

void setHistoryEnabled(bool enabled)
{
    processLogger().setHistoryEnabled(enabled);
}

HistorySnapshot historySnapshot(
    std::optional<uint64_t> knownRevision)
{
    return processLogger().historySnapshot(knownRevision);
}

bool updateHistory(HistorySnapshot& snapshot)
{
    return processLogger().updateHistory(snapshot);
}

void clearHistory()
{
    processLogger().clearHistory();
}

Message::Message(Level level, Category category)
    : level_(level)
    , category_(category)
    , enabled_(processLogger().enabled(level))
{
}

Message::~Message() noexcept
{
    if (!enabled_) {
        return;
    }
    try {
        processLogger().enqueue(
            level_, category_, stream_.str());
    } catch (...) {
        // A logging failure cannot escape a noexcept destructor.
        (void)0;
    }
}

} // namespace sokoban::log
