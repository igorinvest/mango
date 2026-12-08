#include "FfmpegProgressReader.hpp"

#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>

#include "../../../platform/PipeReader.hpp"

namespace
{
constexpr std::string_view kBlockEndKey = "progress=";

// Parses ffmpeg's "HH:MM:SS.micro" timestamp into seconds.
std::optional<double> ParseTimestamp(const std::string& value)
{
    const char* cursor = value.c_str();
    char* end = nullptr;

    const long hours = std::strtol(cursor, &end, 10);
    if (end == cursor || *end != ':')
    {
        return std::nullopt;
    }

    cursor = end + 1;
    const long minutes = std::strtol(cursor, &end, 10);
    if (end == cursor || *end != ':')
    {
        return std::nullopt;
    }

    cursor = end + 1;
    const double seconds = std::strtod(cursor, &end);
    if (end == cursor)
    {
        return std::nullopt;
    }

    return static_cast<double>(hours) * 3600.0 + static_cast<double>(minutes) * 60.0 + seconds;
}
}  // namespace

struct FfmpegProgressReader::State
{
    State(const std::filesystem::path& progressFilePath, ConversionProgressCallback onProgressCallback)
        : progressFile(progressFilePath, std::ios::binary | std::ios::trunc),
          onProgress(std::move(onProgressCallback))
    {
    }

    // The reader's thread.
    void Run();
    // Splits text into lines, handing each finished block to HandleBlock.
    void Consume(std::string_view text);
    void HandleBlock(const std::string& block);
    void Report(double seconds);
    void MarkEnded();

    // Reader thread only.
    std::unique_ptr<PipeReader> pipe;
    std::ofstream progressFile;
    std::string pendingLine;
    std::string block;

    // Held while onProgress runs, so giving up waits for a call in flight.
    std::mutex callbackMutex;
    ConversionProgressCallback onProgress;
    bool givenUp = false;

    mutable std::mutex mutex;
    std::condition_variable endedChanged;
    std::optional<double> latestSeconds;
    bool ended = false;
};

void FfmpegProgressReader::State::Run()
{
    if (pipe)
    {
        for (auto text = pipe->Read(); !text.empty(); text = pipe->Read())
        {
            Consume(text);
        }
    }
    MarkEnded();
}

void FfmpegProgressReader::State::Consume(std::string_view text)
{
    for (auto lineEnd = text.find('\n'); lineEnd != std::string_view::npos; lineEnd = text.find('\n'))
    {
        pendingLine.append(text.substr(0, lineEnd + 1));
        text.remove_prefix(lineEnd + 1);

        block += pendingLine;
        const bool blockEnds = pendingLine.starts_with(kBlockEndKey);
        pendingLine.clear();
        if (blockEnds)
        {
            HandleBlock(block);
            block.clear();
        }
    }
    pendingLine.append(text);
}

void FfmpegProgressReader::State::HandleBlock(const std::string& finished)
{
    progressFile << finished;
    progressFile.flush();

    if (const auto seconds = ParseLatestOutTime(finished))
    {
        {
            std::lock_guard lock(mutex);
            latestSeconds = seconds;
        }
        Report(*seconds);
    }
}

void FfmpegProgressReader::State::Report(double seconds)
{
    std::lock_guard lock(callbackMutex);
    if (!givenUp && onProgress)
    {
        onProgress(seconds);
    }
}

void FfmpegProgressReader::State::MarkEnded()
{
    {
        std::lock_guard lock(mutex);
        ended = true;
    }
    endedChanged.notify_all();
}

FfmpegProgressReader::FfmpegProgressReader(
    const std::filesystem::path& progressFile, ConversionProgressCallback onProgress)
    : m_state(std::make_shared<State>(progressFile, std::move(onProgress)))
{
}

FfmpegProgressReader::~FfmpegProgressReader()
{
    if (!m_thread.joinable())
    {
        return;
    }
    bool givenUp = false;
    {
        std::lock_guard lock(m_state->callbackMutex);
        givenUp = m_state->givenUp;
    }
    if (givenUp)
    {
        m_thread.detach();
        return;
    }
    m_thread.join();
}

void FfmpegProgressReader::Start(std::unique_ptr<PipeReader> pipe)
{
    m_state->pipe = std::move(pipe);
    m_thread = std::thread([state = m_state] { state->Run(); });
}

std::optional<double> FfmpegProgressReader::LatestSeconds() const
{
    std::lock_guard lock(m_state->mutex);
    return m_state->latestSeconds;
}

bool FfmpegProgressReader::FinishReading(std::chrono::milliseconds timeout)
{
    {
        std::unique_lock lock(m_state->mutex);
        if (m_state->endedChanged.wait_for(lock, timeout, [this] { return m_state->ended; }))
        {
            return true;
        }
    }
    std::lock_guard lock(m_state->callbackMutex);
    m_state->givenUp = true;
    return false;
}

std::optional<double> FfmpegProgressReader::ParseLatestOutTime(std::string_view progress)
{
    constexpr std::string_view key = "out_time=";
    const auto keyPos = progress.rfind(key);
    if (keyPos == std::string_view::npos)
    {
        return std::nullopt;
    }

    const auto valueStart = keyPos + key.size();
    const auto lineEnd = progress.find('\n', valueStart);
    const std::string value(progress.substr(
        valueStart, (lineEnd == std::string_view::npos ? progress.size() : lineEnd) - valueStart));

    return ParseTimestamp(value);
}
