#include "EngineJson.hpp"

#include <glaze/glaze.hpp>

#include "file/Json.hpp"

namespace mango
{

namespace
{

template <typename T>
std::string Write(const T& value, std::string_view fallback)
{
    return glz::write_json(value).value_or(std::string(fallback));
}

// The names tables hold string literals, so data() is a static,
// null-terminated string.
const char* NameOf(CastCommandResult result) { return CastCommandResults::Name(result).data(); }

const char* NameOf(PlaybackEndKind kind) { return PlaybackEndKinds::Name(kind).data(); }

}  // namespace

// ---- Library ---------------------------------------------------------------

std::string EngineJson::GetLibraryEntriesJson() const { return Write(m_engine.GetLibraryEntries(), "[]"); }

std::string EngineJson::GetLibraryFoldersJson() const { return Write(m_engine.GetLibraryFolders(), "[]"); }

std::string EngineJson::GetLibraryScanStatusJson() const
{
    return Write(m_engine.GetLibraryScanStatus(), R"({"scanning":false})");
}

// ---- Chromecast ------------------------------------------------------------

std::string EngineJson::DiscoverCastDevicesJson(int timeoutMs) const
{
    return Write(m_engine.DiscoverCastDevices(timeoutMs), R"({"devices":[],"succeeded":false})");
}

std::string EngineJson::QueryCastPlaybackStatusJson(const std::string& ipAddress, int port, int timeoutMs) const
{
    return Write(m_engine.QueryCastPlaybackStatus(ipAddress, port, timeoutMs), "{}");
}

const char* EngineJson::PlayCastDevice(const std::string& ipAddress, int port, int timeoutMs) const
{
    return NameOf(m_engine.PlayCastDevice(ipAddress, port, timeoutMs));
}

const char* EngineJson::PauseCastDevice(const std::string& ipAddress, int port, int timeoutMs) const
{
    return NameOf(m_engine.PauseCastDevice(ipAddress, port, timeoutMs));
}

const char* EngineJson::StopCastDevice(const std::string& ipAddress, int port, int timeoutMs) const
{
    return NameOf(m_engine.StopCastDevice(ipAddress, port, timeoutMs));
}

const char* EngineJson::SeekCastDevice(
    const std::string& ipAddress, int port, double positionSeconds, int timeoutMs) const
{
    return NameOf(m_engine.SeekCastDevice(ipAddress, port, positionSeconds, timeoutMs));
}

const char* EngineJson::LoadCastDevice(const std::string& ipAddress, int port,
    const std::string& contentUrl, const std::string& contentType, const std::string& title,
    const std::string& fastHash, const std::string& subtitleTracksJson,
    int activeSubtitleTrackIndex, double startTimeSeconds, int timeoutMs) const
{
    auto subtitleTracks = Json::ReadLenient<std::vector<CastSubtitleTrackRef>>(subtitleTracksJson)
                              .value_or(std::vector<CastSubtitleTrackRef>{});
    return NameOf(m_engine.LoadCastDevice(ipAddress, port, contentUrl, contentType, title, fastHash,
        std::move(subtitleTracks), activeSubtitleTrackIndex, startTimeSeconds, timeoutMs));
}

const char* EngineJson::SetCastSubtitleTrack(const std::string& ipAddress, int port,
    const std::string& fastHash, int subtitleTrackIndex, int timeoutMs) const
{
    return NameOf(m_engine.SetCastSubtitleTrack(ipAddress, port, fastHash, subtitleTrackIndex, timeoutMs));
}

// ---- Streaming -------------------------------------------------------------

std::string EngineJson::InitiateStreamJson(const std::string& fastHash, const TrackRequest& tracks,
    PlaylistType playlist, const std::string& deviceKey, const StreamDevice& device) const
{
    return Write(m_engine.InitiateStream(fastHash, tracks, playlist, deviceKey, device), "{}");
}

std::string EngineJson::GetTranscodeStatusJson() const
{
    return Write(m_engine.GetTranscodeStatus(), R"({"fastHash":"","percent":-1})");
}

// ---- Settings --------------------------------------------------------------

std::string EngineJson::GetLanguagesJson() const { return Write(m_engine.GetLanguages(), "[]"); }

std::string EngineJson::GetSupportedFormatsJson(PlaylistType playlist) const
{
    // Not-supported codecs must come out as "maxResolution": null, not be
    // dropped.
    const auto json = glz::write<glz::opts{.skip_null_members = false}>(m_engine.GetSupportedFormats(playlist));
    return json ? *json : "{}";
}

// ---- Playback end ----------------------------------------------------------

const char* EngineJson::ClassifyCastPlaybackEnd(
    const std::string& fastHash, const std::string& statusJson) const
{
    const auto status = Json::ReadLenient<CastPlaybackStatus>(statusJson);
    return NameOf(status ? m_engine.ClassifyCastPlaybackEnd(fastHash, *status) : PlaybackEndKind::Unknown);
}

const char* EngineJson::ClassifyLocalPlaybackEnd(
    const std::string& fastHash, double positionSeconds, const std::string& endReason) const
{
    return NameOf(m_engine.ClassifyLocalPlaybackEnd(fastHash, positionSeconds, endReason));
}

}  // namespace mango
