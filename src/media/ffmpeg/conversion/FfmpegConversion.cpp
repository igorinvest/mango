#include "FfmpegConversion.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <utility>

#include "../../../platform/PipeReader.hpp"
#include "../../../log/Log.hpp"
#include "FFmpegArgumentFormatter.hpp"

namespace
{
// ffmpeg's verbose log is long, but the error that ended a run is at its
// end.
constexpr std::size_t kLogTailBytes = 16384;

// A process's exit waits this long at most for the end of its progress
// pipe, which normally comes right after it. Longer only when another
// process inherited the pipe's write end (see ChildProcess_Windows.cpp).
constexpr auto kProgressEndTimeout = std::chrono::seconds(2);

struct LogPattern
{
    std::string_view text;
    ConversionError error;
};

// First match wins, so the more specific causes come first.
constexpr std::array kLogPatterns = {
    LogPattern{"Unknown encoder", ConversionError::NoVideoEncoder},
    LogPattern{"Encoder not found", ConversionError::NoVideoEncoder},
    LogPattern{"Error while opening encoder", ConversionError::NoVideoEncoder},
    LogPattern{"Could not open encoder", ConversionError::NoVideoEncoder},
    LogPattern{"Decoder not found", ConversionError::UnsupportedCodec},
    LogPattern{"Unknown decoder", ConversionError::UnsupportedCodec},
    LogPattern{"Unsupported codec", ConversionError::UnsupportedCodec},
    LogPattern{"Could not find codec parameters", ConversionError::UnsupportedCodec},
    LogPattern{"Error opening input", ConversionError::FileUnreadable},
    LogPattern{"Invalid data found when processing input", ConversionError::FileUnreadable},
    LogPattern{"Error opening output", ConversionError::OutputFailed},
    LogPattern{"Could not write header", ConversionError::OutputFailed},
    LogPattern{"No space left on device", ConversionError::OutputFailed},
    LogPattern{"Permission denied", ConversionError::OutputFailed},
    LogPattern{"failed to rename", ConversionError::OutputFailed},
};
}  // namespace

std::unique_ptr<FfmpegConversion> FfmpegConversion::Start(const FFmpegInstall& install,
    const std::vector<std::string>& arguments, const std::filesystem::path& outputFolder,
    ConversionProgressCallback onProgress, ConversionExitCallback onExit)
{
    auto exitState = std::make_shared<ExitState>();
    auto progress = std::make_shared<FfmpegProgressReader>(
        outputFolder / FFmpegArgumentFormatter::kProgressFileName, std::move(onProgress));

    auto process = FFmpegProcess::Start(install, arguments,
        ExitHandler(exitState, progress, outputFolder, std::move(onExit)), outputFolder, true);
    if (!process)
    {
        return nullptr;
    }
    progress->Start(process->TakeStdoutPipe());

    auto conversion =
        std::unique_ptr<FfmpegConversion>(new FfmpegConversion(std::move(exitState), std::move(progress)));
    conversion->m_process = std::move(process);
    return conversion;
}

std::function<void(bool)> FfmpegConversion::ExitHandler(std::shared_ptr<ExitState> exitState,
    std::shared_ptr<FfmpegProgressReader> progress, const std::filesystem::path& outputFolder,
    ConversionExitCallback onExit)
{
    return [exitState = std::move(exitState), progress = std::move(progress), outputFolder,
               onExit = std::move(onExit)](bool completedSuccessfully)
    {
        // The last progress first, then the end.
        if (!progress->FinishReading(kProgressEndTimeout))
        {
            Log::Warning(LogCategory::Transcode,
                "ffmpeg's progress pipe didn't end with it: another process holds it, progress stops here");
        }
        if (!onExit)
        {
            return;
        }
        if (completedSuccessfully)
        {
            onExit({});
            return;
        }
        onExit(std::unexpected(FailureReason(*exitState, outputFolder)));
    };
}

FfmpegConversion::FfmpegConversion(
    std::shared_ptr<ExitState> exitState, std::shared_ptr<FfmpegProgressReader> progress)
    : m_exitState(std::move(exitState)), m_progress(std::move(progress))
{
}

void FfmpegConversion::Stop()
{
    m_exitState->stopRequested = true;
    m_process->Stop();
}

void FfmpegConversion::Wait() { m_process->Wait(); }

std::optional<double> FfmpegConversion::ProgressSeconds() const { return m_progress->LatestSeconds(); }

ConversionError FfmpegConversion::ClassifyLog(std::string_view logTail)
{
    const auto match = std::ranges::find_if(
        kLogPatterns, [logTail](const LogPattern& pattern) { return logTail.contains(pattern.text); });
    return match != kLogPatterns.end() ? match->error : ConversionError::Unknown;
}

ConversionError FfmpegConversion::FailureReason(
    const ExitState& exitState, const std::filesystem::path& outputFolder)
{
    if (exitState.stopRequested)
    {
        return ConversionError::Cancelled;
    }
    return ClassifyLog(ReadTail(outputFolder / FFmpegProcess::kLogFileName, kLogTailBytes));
}

std::string FfmpegConversion::ReadTail(const std::filesystem::path& path, std::size_t maxBytes)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return {};
    }

    file.seekg(0, std::ios::end);
    const auto size = static_cast<std::streamoff>(file.tellg());
    if (size <= 0)
    {
        return {};
    }

    const auto readSize = std::min<std::streamoff>(static_cast<std::streamoff>(maxBytes), size);
    file.seekg(-readSize, std::ios::end);

    std::string tail(static_cast<std::size_t>(readSize), '\0');
    file.read(tail.data(), readSize);
    tail.resize(static_cast<std::size_t>(file.gcount()));
    return tail;
}
