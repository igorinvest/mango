#include "ChromecastReceiver.hpp"

#include <format>

#include "pipeline/stream/profiles/DeviceProfiles.hpp"
#include "pipeline/stream/target/DeviceKind.hpp"

namespace mango
{

namespace
{

constexpr std::string_view kKind = DeviceKind::Chromecast;

std::string ContentType(PlaylistType playlist)
{
    switch (playlist)
    {
        case PlaylistType::HLS: return "application/vnd.apple.mpegurl";
        case PlaylistType::Progressive: return "video/mp2t";
        case PlaylistType::DASH: break;
    }
    return "application/dash+xml";
}

}  // namespace

ChromecastReceiver::ChromecastReceiver(CastCommands& cast) : m_cast(cast) {}

std::string_view ChromecastReceiver::Kind() const { return kKind; }

ReceiverDevice ChromecastReceiver::ToDevice(const CastDevice& device)
{
    return ReceiverDevice{
        .receiverId = std::format("{}:{}", device.ipAddress, device.port),
        .kind = std::string(kKind),
        .name = device.name,
        .ipAddress = device.ipAddress,
        .port = device.port,
        .start = ReceiverStart::LoadUrl,
        .playlist = PlaylistType::DASH,
        .profileKey = DeviceProfiles::ChromecastKey(device.castId),
    };
}

ReceiverDiscovery ChromecastReceiver::Discover()
{
    const auto found = m_cast.DiscoverCastDevices();

    ReceiverDiscovery discovery;
    discovery.succeeded = found.succeeded;
    for (const auto& device : found.devices)
    {
        discovery.devices.push_back(ToDevice(device));
    }
    return discovery;
}

CastPlaybackStatus ChromecastReceiver::QueryStatus(const ReceiverDevice& device)
{
    return m_cast.QueryCastPlaybackStatus(device.ipAddress, device.port);
}

CastCommandResult ChromecastReceiver::Play(const ReceiverDevice& device)
{
    return m_cast.PlayCastDevice(device.ipAddress, device.port);
}

CastCommandResult ChromecastReceiver::Pause(const ReceiverDevice& device)
{
    return m_cast.PauseCastDevice(device.ipAddress, device.port);
}

CastCommandResult ChromecastReceiver::Stop(const ReceiverDevice& device)
{
    return m_cast.StopCastDevice(device.ipAddress, device.port);
}

CastCommandResult ChromecastReceiver::Seek(const ReceiverDevice& device, double positionSeconds)
{
    return m_cast.SeekCastDevice(device.ipAddress, device.port, positionSeconds);
}

CastCommandResult ChromecastReceiver::SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index)
{
    return m_cast.SetCastSubtitleTrack(device.ipAddress, device.port, fastHash, index);
}

CastCommandResult ChromecastReceiver::Load(const ReceiverDevice& device, const ReceiverLoadRequest& request)
{
    return m_cast.LoadCastDevice(device.ipAddress, device.port, request.contentUrl,
        ContentType(request.playlist), request.title, request.fastHash, request.subtitleTracks,
        request.activeSubtitleTrackIndex, request.startTimeSeconds);
}

}  // namespace mango
