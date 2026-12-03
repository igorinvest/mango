#include "ChromecastReceiver.hpp"

#include <format>
#include <glaze/glaze.hpp>

#include "pipeline/stream/profiles/DeviceProfiles.hpp"

namespace mango
{

namespace
{

constexpr std::string_view kKind = "chromecast";

// Engine's JSON into T; fallback when it doesn't parse.
template <typename T>
T Parse(const std::string& json, T fallback)
{
    constexpr glz::opts lenient{.error_on_unknown_keys = false};
    T value{};
    return glz::read<lenient>(value, json) ? fallback : value;
}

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

ChromecastReceiver::ChromecastReceiver(Engine& engine) : m_engine(engine) {}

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
    CastDiscoveryResult failed;
    failed.succeeded = false;
    const auto found = Parse<CastDiscoveryResult>(m_engine.DiscoverCastDevicesJson(), failed);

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
    CastPlaybackStatus unreachable;
    unreachable.state = "Unreachable";
    return Parse<CastPlaybackStatus>(m_engine.QueryCastPlaybackStatusJson(device.ipAddress, device.port), unreachable);
}

std::string ChromecastReceiver::Play(const ReceiverDevice& device)
{
    return m_engine.PlayCastDevice(device.ipAddress, device.port);
}

std::string ChromecastReceiver::Pause(const ReceiverDevice& device)
{
    return m_engine.PauseCastDevice(device.ipAddress, device.port);
}

std::string ChromecastReceiver::Stop(const ReceiverDevice& device)
{
    return m_engine.StopCastDevice(device.ipAddress, device.port);
}

std::string ChromecastReceiver::Seek(const ReceiverDevice& device, double positionSeconds)
{
    return m_engine.SeekCastDevice(device.ipAddress, device.port, positionSeconds);
}

std::string ChromecastReceiver::SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index)
{
    return m_engine.SetCastSubtitleTrack(device.ipAddress, device.port, fastHash, index);
}

std::string ChromecastReceiver::Load(const ReceiverDevice& device, const ReceiverLoadRequest& request)
{
    return m_engine.LoadCastDevice(device.ipAddress, device.port, request.contentUrl, ContentType(request.playlist),
        request.title, request.fastHash, request.subtitleTracksJson, request.activeSubtitleTrackIndex,
        request.startTimeSeconds);
}

}  // namespace mango
