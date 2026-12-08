#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../../MediaJob.hpp"
#include "../process/FFmpegProcess.hpp"
#include "FfmpegProgressReader.hpp"

// A stream conversion run by one ffmpeg process. Reads the progress ffmpeg
// writes to its stdout ("-progress pipe:1", see FFmpegArgumentFormatter) as
// it comes (see FfmpegProgressReader), and on failure reads ffmpeg.log to
// say why.
class FfmpegConversion final : public Conversion
{
   public:
    // Runs install's ffmpeg. nullptr when it can't be launched (onExit
    // never fires then). onProgress fires on the reader's thread after each
    // progress block; onExit only once the last block has been read.
    [[nodiscard]] static std::unique_ptr<FfmpegConversion> Start(const FFmpegInstall& install,
        const std::vector<std::string>& arguments, const std::filesystem::path& outputFolder,
        ConversionProgressCallback onProgress, ConversionExitCallback onExit);

    void Stop() override;
    void Wait() override;
    [[nodiscard]] std::optional<double> ProgressSeconds() const override;

    // Maps the end of ffmpeg's log to the reason it failed.
    [[nodiscard]] static ConversionError ClassifyLog(std::string_view logTail);

   private:
    // Shared with the exit callback, which can fire before Start returns.
    struct ExitState
    {
        std::atomic<bool> stopRequested{false};
    };

    FfmpegConversion(std::shared_ptr<ExitState> exitState, std::shared_ptr<FfmpegProgressReader> progress);

    // The process's exit, reported once its progress has all been read.
    [[nodiscard]] static std::function<void(bool)> ExitHandler(std::shared_ptr<ExitState> exitState,
        std::shared_ptr<FfmpegProgressReader> progress, const std::filesystem::path& outputFolder,
        ConversionExitCallback onExit);

    // The reason a run that didn't complete ended.
    [[nodiscard]] static ConversionError FailureReason(
        const ExitState& exitState, const std::filesystem::path& outputFolder);

    // The last maxBytes of a file; empty when it can't be read.
    [[nodiscard]] static std::string ReadTail(const std::filesystem::path& path, std::size_t maxBytes);

    std::shared_ptr<ExitState> m_exitState;
    // Before m_process: destroyed after it, once ffmpeg is gone.
    std::shared_ptr<FfmpegProgressReader> m_progress;
    std::unique_ptr<FFmpegProcess> m_process;
};
