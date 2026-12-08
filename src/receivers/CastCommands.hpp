#pragma once

#include <string>
#include <vector>

#include "chromecast/CastCommandResult.hpp"
#include "chromecast/CastDevice.hpp"
#include "chromecast/ChromecastControl.hpp"

namespace mango
{

// What ChromecastReceiver needs to find and drive Chromecasts, with the
// engine's usual timeouts. The engine provides it (see EngineCastCommands):
// besides the CastV2 command, its calls keep the stream's session alive,
// prepare the cover and resume point for a load, and log each command.
class CastCommands
{
   public:
    virtual ~CastCommands() = default;

    [[nodiscard]] virtual CastDiscoveryResult DiscoverCastDevices() = 0;
    [[nodiscard]] virtual CastPlaybackStatus QueryCastPlaybackStatus(
        const std::string& ipAddress, int port) = 0;
    virtual CastCommandResult PlayCastDevice(const std::string& ipAddress, int port) = 0;
    virtual CastCommandResult PauseCastDevice(const std::string& ipAddress, int port) = 0;
    virtual CastCommandResult StopCastDevice(const std::string& ipAddress, int port) = 0;
    virtual CastCommandResult SeekCastDevice(
        const std::string& ipAddress, int port, double positionSeconds) = 0;
    virtual CastCommandResult SetCastSubtitleTrack(const std::string& ipAddress, int port,
        const std::string& fastHash, int subtitleTrackIndex) = 0;
    virtual CastCommandResult LoadCastDevice(const std::string& ipAddress, int port,
        const std::string& contentUrl, const std::string& contentType, const std::string& title,
        const std::string& fastHash, std::vector<CastSubtitleTrackRef> subtitleTracks,
        int activeSubtitleTrackIndex, double startTimeSeconds) = 0;
};

}  // namespace mango
