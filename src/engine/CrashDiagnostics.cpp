#include "engine/CrashDiagnostics.hpp"
#include "engine/PathText.hpp"
#include "engine/text/ShellText.hpp"

#include <SDL3/SDL.h>

#include <chrono>
#include <cstdio>
#include <exception>
#include <string>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
#endif

namespace sokoban::crash {
namespace {

std::filesystem::path dumpDirectory;

#ifdef _WIN32
std::filesystem::path unhandledDumpPath;

[[nodiscard]] bool writeDump(
    const std::filesystem::path& path,
    EXCEPTION_POINTERS* exceptionPointers) noexcept
{
    const HANDLE file = CreateFileW(
        path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    MINIDUMP_EXCEPTION_INFORMATION exceptionInformation {};
    exceptionInformation.ThreadId = GetCurrentThreadId();
    exceptionInformation.ExceptionPointers = exceptionPointers;
    exceptionInformation.ClientPointers = FALSE;
    const BOOL written = MiniDumpWriteDump(
        GetCurrentProcess(),
        GetCurrentProcessId(),
        file,
        static_cast<MINIDUMP_TYPE>(
            MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules),
        exceptionPointers ? &exceptionInformation : nullptr,
        nullptr,
        nullptr);
    CloseHandle(file);
    return written != FALSE;
}

LONG WINAPI unhandledExceptionFilter(EXCEPTION_POINTERS* exceptionPointers)
{
    if (!unhandledDumpPath.empty()) {
        (void)writeDump(unhandledDumpPath, exceptionPointers);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void terminateHandler()
{
    if (!unhandledDumpPath.empty()) {
        (void)writeDump(unhandledDumpPath, nullptr);
    }
    std::abort();
}
#endif

} // namespace

void install(const std::filesystem::path& directory) noexcept
{
    try {
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (error) {
            return;
        }
        dumpDirectory = directory;
#ifdef _WIN32
        unhandledDumpPath = dumpDirectory / "unhandled.dmp";
        SetUnhandledExceptionFilter(unhandledExceptionFilter);
        std::set_terminate(terminateHandler);
#endif
    } catch (...) {
        // Crash reporting must never make startup less reliable.
        (void)0;
    }
}

std::optional<std::filesystem::path> writeMinidump() noexcept
{
#ifdef _WIN32
    try {
        if (dumpDirectory.empty()) {
            return std::nullopt;
        }
        const auto milliseconds = std::chrono::duration_cast<
            std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const std::filesystem::path path = dumpDirectory /
            ("fatal-" + std::to_string(GetCurrentProcessId()) + '-' +
                std::to_string(milliseconds) + ".dmp");
        return writeDump(path, nullptr) ? std::optional(path) : std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
#else
    return std::nullopt;
#endif
}

#ifdef _WIN32
namespace {

[[nodiscard]] std::wstring wideText(std::string_view utf8)
{
    if (utf8.empty()) return {};
    const int length = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    (void)MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), length);
    return wide;
}

} // namespace
#endif

std::string fatalErrorMessage(
    std::string_view cause,
    const std::filesystem::path& logPath,
    const std::optional<std::filesystem::path>& dumpPath)
{
    // Composed from whole sentences in the active language. The cause is
    // an exception's text and stays as it was thrown.
    std::string message(tr(ShellText::FatalIntro));
    message += "\n\n";
    message += cause.empty() ? tr(ShellText::FatalNoDetail) : cause;
    if (!logPath.empty()) {
        message += "\n\n";
        message += tr(ShellText::FatalLog);
        message += '\n' + pathText(logPath);
    }
    if (dumpPath) {
        message += "\n\n";
        message += tr(ShellText::FatalDump);
        message += '\n' + pathText(*dumpPath);
    }
    message += "\n\n";
    message += tr(ShellText::FatalAdvice);
    return message;
}

void showFatalErrorDialog(
    std::string_view cause,
    const std::filesystem::path& logPath,
    const std::optional<std::filesystem::path>& dumpPath) noexcept
{
    try {
        const std::string message = fatalErrorMessage(cause, logPath, dumpPath);
        const std::string title(tr(ShellText::FatalTitle));
#ifdef _WIN32
        // The text is UTF-8, which MessageBoxA would read in the system
        // code page and garble in any language but English.
        (void)MessageBoxW(
            nullptr, wideText(message).c_str(), wideText(title).c_str(),
            MB_OK | MB_ICONERROR | MB_TASKMODAL);
#else
        (void)SDL_ShowSimpleMessageBox(
            SDL_MESSAGEBOX_ERROR, title.c_str(),
            message.c_str(), nullptr);
#endif
    } catch (...) {
        // A secondary reporting failure cannot be surfaced safely from this
        // noexcept boundary.
        (void)0;
    }
}

} // namespace sokoban::crash
