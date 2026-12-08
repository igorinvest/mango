#include "FingerprintJob.hpp"

#include <fstream>
#include <sstream>
#include <system_error>

#include "../../file/File.hpp"
#include "../../log/Log.hpp"
#include "FingerprintTool.hpp"
#include "StreamSegments.hpp"

namespace FingerprintJob
{

namespace
{

constexpr std::string_view kPlaylistName = "skip-window.m3u8";

// A converted stream's last segment can end a little before the source's
// duration.
constexpr double kEndSlackSeconds = 2.0;

std::optional<std::string> ReadText(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary);
    if (!input)
    {
        return std::nullopt;
    }
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

std::optional<StreamSegments> ReadSegments(const StreamFolderSource& source)
{
    const auto manifest = ReadText(source.folder / source.manifestName);
    if (!manifest)
    {
        return std::nullopt;
    }
    return source.playlist == PlaylistType::DASH ? StreamSegmentReader::ReadDash(*manifest)
                                                 : StreamSegmentReader::ReadHls(*manifest);
}

bool Covers(const StreamSegments& segments, const SkipRange& window)
{
    return !segments.segments.empty() && segments.segments.front().startSeconds <= window.startSeconds + 0.5 &&
           segments.EndSeconds() >= window.endSeconds - kEndSlackSeconds;
}

bool WritePlaylist(const std::filesystem::path& file, const StreamSegments& window)
{
    std::ofstream output(file, std::ios::binary | std::ios::trunc);
    output << StreamSegmentReader::WindowPlaylist(window);
    return static_cast<bool>(output);
}

}  // namespace

std::optional<Fingerprint> Run(const StreamFolderSource& source, const SkipRange& window)
{
    const auto all = ReadSegments(source);
    if (!all || !Covers(*all, window))
    {
        return std::nullopt;
    }

    const auto segments = StreamSegmentReader::Window(*all, window.startSeconds, window.endSeconds);
    const auto playlist = source.folder / kPlaylistName;
    if (!WritePlaylist(playlist, segments))
    {
        return std::nullopt;
    }

    auto fingerprint = FingerprintTool::Run(playlist, source.folder);
    std::error_code error;
    std::filesystem::remove(playlist, error);
    if (!fingerprint || fingerprint->values.empty())
    {
        return std::nullopt;
    }
    // The tool's times count from the decoded audio's start: the first
    // segment's.
    fingerprint->startSeconds += segments.segments.front().startSeconds;
    return fingerprint;
}

}  // namespace FingerprintJob
