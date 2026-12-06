#pragma once

#include "MediaBackend.hpp"

// The backend of a build without conversion (MANGO_CONVERSION=OFF): iPhone
// and Apple TV, which only play what another Mango serves. Nothing can be
// probed or converted, so no file can join the library; pairing, the peer
// link, forwarding and the HTTP server don't need a backend.
class NoMediaBackend final : public MediaBackend
{
   public:
    [[nodiscard]] std::optional<MediaInfo> Probe(const std::filesystem::path& file) override;
    [[nodiscard]] std::optional<AudioFileInfo> ProbeAudioFile(const std::filesystem::path& file) override;
    bool BackfillMediaInfo(const FileRecord& file, MediaInfo& info) override;

    [[nodiscard]] std::expected<std::unique_ptr<Conversion>, ConversionError> StartConversion(
        const ConversionRequest& request, ConversionExitCallback onExit) override;
    [[nodiscard]] std::unique_ptr<MediaJob> StartSubtitleExtraction(
        const FileRecord& file, const std::vector<SubtitleOutput>& outputs, JobExitCallback onExit) override;
    [[nodiscard]] std::unique_ptr<MediaJob> StartSubtitleFileConversion(const std::filesystem::path& input,
        const std::filesystem::path& output, JobExitCallback onExit) override;
    bool ExtractCover(
        const FileRecord& file, const CoverSource& source, const std::filesystem::path& output) override;

    [[nodiscard]] std::vector<std::string> DescribeTools() override;

    // Nothing is missing: this build runs no tools, on purpose. (False
    // would show the "ffmpeg is missing" notice.)
    [[nodiscard]] bool HasTools() override { return true; }

    [[nodiscard]] std::optional<VideoEncoderOption> VideoEncoder(const StreamProfile& profile) override;
    [[nodiscard]] std::vector<VideoEncoderOption> ConversionOptions(PlaylistType playlist) override;
};
