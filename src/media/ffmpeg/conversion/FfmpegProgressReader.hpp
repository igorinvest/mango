#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>
#include <thread>

#include "../../MediaJob.hpp"

class PipeReader;

// Reads the progress ffmpeg writes to its stdout ("-progress pipe:1"), on
// its own thread until the pipe ends. ffmpeg sends a block of "key=value"
// lines about every 0.5 s, each ending with a "progress=" line. After each
// block, the latest "out_time=" goes to onProgress.
//
// Each block is also appended to progressFile, so a stream folder shows the
// progress later. That file is written in place, never renamed (Windows
// can't rename over a file something else has open), and only for people
// looking: a write that fails changes nothing.
class FfmpegProgressReader
{
   public:
    FfmpegProgressReader(const std::filesystem::path& progressFile, ConversionProgressCallback onProgress);
    // Joins the reader's thread, unless FinishReading gave up on it.
    ~FfmpegProgressReader();

    FfmpegProgressReader(const FfmpegProgressReader&) = delete;
    FfmpegProgressReader& operator=(const FfmpegProgressReader&) = delete;
    FfmpegProgressReader(FfmpegProgressReader&&) = delete;
    FfmpegProgressReader& operator=(FfmpegProgressReader&&) = delete;

    // Starts reading pipe on the reader's thread. Once only.
    void Start(std::unique_ptr<PipeReader> pipe);

    // The latest out_time, in seconds; std::nullopt before the first.
    [[nodiscard]] std::optional<double> LatestSeconds() const;

    // After ffmpeg exited: waits for the pipe to end, so every block is
    // handled (also for a Start still to come). True when it ended within
    // timeout. Otherwise something else holds the pipe's write end, and
    // reading is given up: once this returns, onProgress is never called
    // again, and the thread is left to end with the pipe on its own.
    bool FinishReading(std::chrono::milliseconds timeout);

    // The latest "out_time=" (HH:MM:SS.micro) in a piece of ffmpeg's
    // progress output, in seconds.
    [[nodiscard]] static std::optional<double> ParseLatestOutTime(std::string_view progress);

   private:
    // Everything the thread uses: shared with it, so a thread given up on
    // can outlive this object.
    struct State;

    std::shared_ptr<State> m_state;
    std::thread m_thread;
};
