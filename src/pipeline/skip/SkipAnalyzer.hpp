#pragma once

#include <condition_variable>
#include <mutex>
#include <set>
#include <stop_token>
#include <string>
#include <thread>

#include "../library/FileRecord.hpp"
#include "../stream/StreamManager.hpp"
#include "Fingerprint.hpp"

// Finds the intros and end credits of folders' episodes, while "skip intros
// and end credits" is on (see SkipSetting):
//
//   1. On each progress event of a folder's episode it looks at the
//      conversions (StreamManager). Once one has written an episode's start
//      window, or has finished (the end window), that window is
//      fingerprinted from the stream folder (see FingerprintJob) and stored
//      in the file's metadata folder.
//   2. Each new fingerprint compares the folder again (see FolderPieces),
//      and every episode of it gets its intro or credits, or none, in the
//      library (FileRecord::intro, FileRecord::credits).
//
// Source files are never read, and unwatched folders cost nothing. One file
// at a time, at the lowest priority, on its own thread.
class SkipAnalyzer
{
   public:
    SkipAnalyzer();
    ~SkipAnalyzer();

    SkipAnalyzer(const SkipAnalyzer&) = delete;
    SkipAnalyzer& operator=(const SkipAnalyzer&) = delete;

    // Looks at the conversions now instead of at the next check.
    void Wake();

    // Where a file's fingerprint of kind is stored.
    [[nodiscard]] static std::filesystem::path FingerprintFile(const FileRecord& record, SkipKind kind);

    // Compares the folders record is in again, and stores the results.
    static void AnalyzeFolders(const FileRecord& record, SkipKind kind);

   private:
    void Run(const std::stop_token& stop);
    void CheckStreams();
    void CheckWindow(const StreamProgress& stream, SkipKind kind);
    [[nodiscard]] bool Attempted(const StreamProgress& stream, SkipKind kind);

    std::mutex m_mutex;
    std::condition_variable_any m_wake;
    bool m_woken = false;

    // "<streamId>/<kind>" already tried and failed: not again for that
    // conversion.
    std::set<std::string> m_failed;

    // StreamManager's id for the listener that wakes it.
    int m_progressListenerId = 0;

    std::jthread m_thread;
};
