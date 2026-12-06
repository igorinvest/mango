#pragma once

#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "LogLevel.hpp"

// The engine-wide log. Each running stream has its own mango.log in its
// folder (next to ffmpeg.log, see StreamFolders). A line written for a
// stream - inside a StreamScope - goes to that stream's log only; any other
// line to every open stream log. With no stream open, lines only reach the
// carry-over buffer that's written at the top of the next stream's log.
// The app's log (OpenAppLog) gets every line, streams' included. Debug
// builds also mirror every line to stderr. Never blocks on I/O.
//
// Messages are formatted at the call site:
//   Log::Info(LogCategory::Cast, "LOAD sent to {}: {}", device, title);
// The formatting overloads skip building a disabled (Debug) line entirely.
namespace Log
{

[[nodiscard]] bool IsEnabled(LogLevel level);

void Write(LogLevel level, std::string_view category, std::string_view message);

inline void Error(std::string_view category, std::string_view message)
{
    Write(LogLevel::Error, category, message);
}
inline void Warning(std::string_view category, std::string_view message)
{
    Write(LogLevel::Warning, category, message);
}
inline void Info(std::string_view category, std::string_view message)
{
    Write(LogLevel::Info, category, message);
}
inline void Debug(std::string_view category, std::string_view message)
{
    Write(LogLevel::Debug, category, message);
}

template <typename... Args>
void Format(LogLevel level, std::string_view category, std::format_string<Args...> format, Args&&... args)
{
    if (IsEnabled(level))
    {
        Write(level, category, std::format(format, std::forward<Args>(args)...));
    }
}

template <typename... Args>
void Error(std::string_view category, std::format_string<Args...> format, Args&&... args)
{
    Format(LogLevel::Error, category, format, std::forward<Args>(args)...);
}
template <typename... Args>
void Warning(std::string_view category, std::format_string<Args...> format, Args&&... args)
{
    Format(LogLevel::Warning, category, format, std::forward<Args>(args)...);
}
template <typename... Args>
void Info(std::string_view category, std::format_string<Args...> format, Args&&... args)
{
    Format(LogLevel::Info, category, format, std::forward<Args>(args)...);
}
template <typename... Args>
void Debug(std::string_view category, std::format_string<Args...> format, Args&&... args)
{
    Format(LogLevel::Debug, category, format, std::forward<Args>(args)...);
}

// The engine, once per process: mango.log in folder, started over each
// launch; the previous launch's stays as mango.previous.log.
void OpenAppLog(const std::filesystem::path& folder);

// StreamManager::StartStream, once the folder exists. streamDescription
// (title, fastHash, tracks) goes into the file's header.
void OpenStreamLog(
    const std::string& streamId, const std::filesystem::path& streamFolder, std::string_view streamDescription);

// StreamManager, when it stops the stream, before cleaning its folder.
// Returns once the file is closed.
void CloseStreamLog(const std::string& streamId);

// While one lives, this thread's lines go to streamId's log only (see the
// top of this file). Nests: the previous scope comes back after it. An
// empty streamId means "no stream".
class StreamScope
{
   public:
    explicit StreamScope(std::string streamId);
    ~StreamScope();

    StreamScope(const StreamScope&) = delete;
    StreamScope& operator=(const StreamScope&) = delete;

   private:
    std::string m_previous;
};

// This thread's StreamScope's stream ID; empty outside one. For work
// handed to another thread, which opens its own StreamScope with it.
[[nodiscard]] std::string CurrentStream();

// Returns once everything logged so far is written.
void Flush();

// Shown in each stream log's header; set by the native app at startup.
void SetAppVersion(std::string_view version);

// "error", "warning", "info", "debug" (any case); std::nullopt otherwise.
// For Engine::Log, whose callers pass the level as a string.
[[nodiscard]] std::optional<LogLevel> LevelFromString(std::string_view level);

inline constexpr std::string_view kStreamLogFileName = "mango.log";
inline constexpr std::string_view kAppLogFileName = "mango.log";
inline constexpr std::string_view kPreviousAppLogFileName = "mango.previous.log";

}  // namespace Log
