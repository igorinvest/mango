#pragma once

#include "receivers/CastCommands.hpp"

namespace mango
{

class Engine;

// CastCommands through the Engine's *CastDevice calls.
class EngineCastCommands final : public CastCommands
{
   public:
    explicit EngineCastCommands(const Engine& engine) : m_engine(engine) {}

    [[nodiscard]] CastDiscoveryResult DiscoverCastDevices() override;
    [[nodiscard]] CastPlaybackStatus QueryCastPlaybackStatus(
        const std::string& ipAddress, int port) override;
    CastCommandResult PlayCastDevice(const std::string& ipAddress, int port) override;
    CastCommandResult PauseCastDevice(const std::string& ipAddress, int port) override;
    CastCommandResult StopCastDevice(const std::string& ipAddress, int port) override;
    CastCommandResult SeekCastDevice(
        const std::string& ipAddress, int port, double positionSeconds) override;
    CastCommandResult SetCastSubtitleTrack(const std::string& ipAddress, int port,
        const std::string& fastHash, int subtitleTrackIndex) override;
    CastCommandResult LoadCastDevice(const std::string& ipAddress, int port,
        const std::string& contentUrl, const std::string& contentType, const std::string& title,
        const std::string& fastHash, std::vector<CastSubtitleTrackRef> subtitleTracks,
        int activeSubtitleTrackIndex, double startTimeSeconds) override;

   private:
    const Engine& m_engine;
};

}  // namespace mango
