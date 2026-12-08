#pragma once

#include <string>

#include "Engine.hpp"

namespace mango
{

// Engine's typed calls as JSON text and plain names, for the native apps'
// bridges (Swift, C#, QML) that hand strings across a language boundary.
// The C++ side of the engine never uses this: it calls Engine directly.
// Each method is the Engine call of the same name without "Json"; a value
// that can't be written comes out as its empty JSON shape. A result name
// (cast commands, playback end) is a static string: it is never freed.
class EngineJson
{
   public:
    explicit EngineJson(const Engine& engine) : m_engine(engine) {}

    // ---- Library: arrays of LibraryEntry / LibraryFolderEntry, and a
    // LibraryScanStatus.
    [[nodiscard]] std::string GetLibraryEntriesJson() const;
    [[nodiscard]] std::string GetLibraryFoldersJson() const;
    [[nodiscard]] std::string GetLibraryScanStatusJson() const;

    // ---- Chromecast: a CastDiscoveryResult, a CastPlaybackStatus, and each
    // command's CastCommandResult as its name ("Success", "Unreachable"...).
    [[nodiscard]] std::string DiscoverCastDevicesJson(int timeoutMs = 3000) const;
    [[nodiscard]] std::string QueryCastPlaybackStatusJson(
        const std::string& ipAddress, int port, int timeoutMs = 3000) const;
    [[nodiscard]] const char* PlayCastDevice(
        const std::string& ipAddress, int port, int timeoutMs = 3000) const;
    [[nodiscard]] const char* PauseCastDevice(
        const std::string& ipAddress, int port, int timeoutMs = 3000) const;
    [[nodiscard]] const char* StopCastDevice(
        const std::string& ipAddress, int port, int timeoutMs = 3000) const;
    [[nodiscard]] const char* SeekCastDevice(
        const std::string& ipAddress, int port, double positionSeconds, int timeoutMs = 3000) const;

    // subtitleTracksJson is an array of {index, contentUrl}; malformed or
    // empty input means no subtitle tracks to declare.
    [[nodiscard]] const char* LoadCastDevice(const std::string& ipAddress, int port,
        const std::string& contentUrl, const std::string& contentType, const std::string& title,
        const std::string& fastHash, const std::string& subtitleTracksJson,
        int activeSubtitleTrackIndex, double startTimeSeconds = 0.0, int timeoutMs = 6000) const;
    [[nodiscard]] const char* SetCastSubtitleTrack(const std::string& ipAddress, int port,
        const std::string& fastHash, int subtitleTrackIndex, int timeoutMs = 3000) const;

    // ---- Streaming: a StreamInitiation and a TranscodeStatus.
    [[nodiscard]] std::string InitiateStreamJson(const std::string& fastHash, const TrackRequest& tracks,
        PlaylistType playlist = PlaylistType::DASH, const std::string& deviceKey = {},
        const StreamDevice& device = {}) const;
    [[nodiscard]] std::string GetTranscodeStatusJson() const;

    // ---- Settings: [{code, name}] sorted by name, and a
    // SupportedFormatsInfo (a codec that isn't supported keeps its
    // "maxResolution": null).
    [[nodiscard]] std::string GetLanguagesJson() const;
    [[nodiscard]] std::string GetSupportedFormatsJson(PlaylistType playlist) const;

    // ---- Playback end, as the PlaybackEndKind's name. statusJson is a
    // CastPlaybackStatus as QueryCastPlaybackStatusJson wrote it; one that
    // doesn't parse is "Unknown".
    [[nodiscard]] const char* ClassifyCastPlaybackEnd(
        const std::string& fastHash, const std::string& statusJson) const;
    [[nodiscard]] const char* ClassifyLocalPlaybackEnd(
        const std::string& fastHash, double positionSeconds, const std::string& endReason) const;

   private:
    const Engine& m_engine;
};

}  // namespace mango
