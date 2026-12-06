#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "LogLevel.hpp"

struct LoggerOptions
{
    // A file stops growing here, with a final "log truncated" line.
    std::size_t maxFileBytes = 20 * 1024 * 1024;

    // Info+ lines kept in memory and written at the top of the next file
    // opened (the "carry-over").
    std::size_t carryOverLines = 200;

    // Lines waiting for the writer thread. On overflow Debug lines are
    // dropped first, and a "N lines dropped" marker is written.
    std::size_t queueCapacity = 10'000;

    bool debugEnabled = false;
    bool mirrorToStderr = false;
};

// One line of the log: local time with milliseconds, level letter,
// category, message. Newlines in the message become spaces.
std::string FormatLogLine(std::chrono::system_clock::time_point time, LogLevel level,
    std::string_view category, std::string_view message);

char LogLevelLetter(LogLevel level);

// Writes log lines into files, from a background thread: callers only take
// a short lock to push. Each file has a key (a stream's ID); a line with a
// key goes to that file only, a line without one (or whose key has no open
// file) to every open file. The main file (OpenMain) gets every line.
// Open/Close go through the same queue, so every line lands in the files
// that were open when it was logged.
class Logger
{
   public:
    explicit Logger(LoggerOptions options = {});
    ~Logger();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    [[nodiscard]] bool IsEnabled(LogLevel level) const;

    // key: the file it's for; empty for every open file.
    void Write(LogLevel level, std::string_view category, std::string_view message, std::string_view key = {});

    // Opens path for appending as key's file, closing key's previous one.
    // The header lines come first, then the carry-over buffer.
    void Open(const std::string& key, const std::filesystem::path& path, std::vector<std::string> headerLines);

    // Opens path, emptied, as the file every line goes to, keyed ones
    // included. The carry-over stays for the next Open.
    void OpenMain(const std::filesystem::path& path, std::vector<std::string> headerLines);

    // Writes everything logged so far, then closes key's file. Returns once
    // it's closed, so its folder can be deleted.
    void Close(const std::string& key);

    // Returns once everything logged so far has been written.
    void Flush();

   private:
    enum class EntryKind
    {
        Line,
        Open,
        OpenMain,
        Close,
    };

    struct Entry
    {
        EntryKind kind = EntryKind::Line;
        LogLevel level = LogLevel::Info;
        std::string key;
        std::string text;
        std::filesystem::path path;
        std::vector<std::string> lines;
    };

    // Queue side, under m_mutex.
    void Enqueue(Entry entry);
    bool MakeRoomLocked(LogLevel level);
    void RememberLocked(LogLevel level, const std::string& line);
    std::vector<std::string> TakeCarryOverLocked();

    // Writer side, on m_writer only.
    void WriterLoop();
    void WriteBatch(std::vector<Entry>& batch, std::size_t dropped);
    void Process(Entry& entry);
    struct OpenFileState
    {
        std::ofstream stream;
        std::size_t bytes = 0;
        bool truncated = false;
    };

    [[nodiscard]] bool OpenStream(
        OpenFileState& file, const std::filesystem::path& path, std::ios::openmode mode) const;
    void OpenFile(const Entry& entry);
    void OpenMainFile(const Entry& entry);
    void CloseFile(const std::string& key);
    void WriteLine(std::string_view line, const std::string& key);
    void WriteToFile(OpenFileState& file, std::string_view line);

    const LoggerOptions m_options;

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::condition_variable m_idle;
    std::deque<Entry> m_queue;
    std::deque<std::string> m_carryOver;
    std::size_t m_queuedLines = 0;
    std::size_t m_dropped = 0;
    bool m_writing = false;
    bool m_stop = false;

    // Writer thread only. By key.
    std::map<std::string, OpenFileState> m_files;
    std::unique_ptr<OpenFileState> m_mainFile;

    std::thread m_writer;
};
