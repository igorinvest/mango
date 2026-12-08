#include "EngineCastCommands.hpp"

#include "Engine.hpp"

namespace mango
{

CastDiscoveryResult EngineCastCommands::DiscoverCastDevices()
{
    return m_engine.DiscoverCastDevices();
}

CastPlaybackStatus EngineCastCommands::QueryCastPlaybackStatus(
    const std::string& ipAddress, int port)
{
    return m_engine.QueryCastPlaybackStatus(ipAddress, port);
}

CastCommandResult EngineCastCommands::PlayCastDevice(const std::string& ipAddress, int port)
{
    return m_engine.PlayCastDevice(ipAddress, port);
}

CastCommandResult EngineCastCommands::PauseCastDevice(const std::string& ipAddress, int port)
{
    return m_engine.PauseCastDevice(ipAddress, port);
}

CastCommandResult EngineCastCommands::StopCastDevice(const std::string& ipAddress, int port)
{
    return m_engine.StopCastDevice(ipAddress, port);
}

CastCommandResult EngineCastCommands::SeekCastDevice(
    const std::string& ipAddress, int port, double positionSeconds)
{
    return m_engine.SeekCastDevice(ipAddress, port, positionSeconds);
}

CastCommandResult EngineCastCommands::SetCastSubtitleTrack(
    const std::string& ipAddress, int port, const std::string& fastHash, int subtitleTrackIndex)
{
    return m_engine.SetCastSubtitleTrack(ipAddress, port, fastHash, subtitleTrackIndex);
}

CastCommandResult EngineCastCommands::LoadCastDevice(const std::string& ipAddress, int port,
    const std::string& contentUrl, const std::string& contentType, const std::string& title,
    const std::string& fastHash, std::vector<CastSubtitleTrackRef> subtitleTracks,
    int activeSubtitleTrackIndex, double startTimeSeconds)
{
    return m_engine.LoadCastDevice(ipAddress, port, contentUrl, contentType, title, fastHash,
        std::move(subtitleTracks), activeSubtitleTrackIndex, startTimeSeconds);
}

}  // namespace mango
