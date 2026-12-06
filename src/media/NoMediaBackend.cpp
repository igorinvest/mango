#include "NoMediaBackend.hpp"

#include "../log/Log.hpp"

std::optional<MediaInfo> NoMediaBackend::Probe(const std::filesystem::path&) { return std::nullopt; }

std::optional<AudioFileInfo> NoMediaBackend::ProbeAudioFile(const std::filesystem::path&) { return std::nullopt; }

bool NoMediaBackend::BackfillMediaInfo(const FileRecord&, MediaInfo&) { return false; }

std::expected<std::unique_ptr<Conversion>, ConversionError> NoMediaBackend::StartConversion(
    const ConversionRequest&, ConversionExitCallback)
{
    Log::Warning(LogCategory::Transcode, "this build doesn't convert video");
    return std::unexpected(ConversionError::Unknown);
}

std::unique_ptr<MediaJob> NoMediaBackend::StartSubtitleExtraction(
    const FileRecord&, const std::vector<SubtitleOutput>&, JobExitCallback)
{
    return nullptr;
}

std::unique_ptr<MediaJob> NoMediaBackend::StartSubtitleFileConversion(
    const std::filesystem::path&, const std::filesystem::path&, JobExitCallback)
{
    return nullptr;
}

bool NoMediaBackend::ExtractCover(const FileRecord&, const CoverSource&, const std::filesystem::path&)
{
    return false;
}

std::vector<std::string> NoMediaBackend::DescribeTools() { return {"no conversion in this build"}; }

std::optional<VideoEncoderOption> NoMediaBackend::VideoEncoder(const StreamProfile&) { return std::nullopt; }

std::vector<VideoEncoderOption> NoMediaBackend::ConversionOptions(PlaylistType) { return {}; }
