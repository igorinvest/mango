#include "DlnaReceiver.hpp"

#include <algorithm>
#include <format>

#include "dlna/DlnaDeviceName.hpp"
#include "dlna/DlnaDiscovery.hpp"
#include "dlna/DlnaUrl.hpp"
#include "log/Log.hpp"
#include "pipeline/StreamId.hpp"
#include "pipeline/stream/StreamManager.hpp"
#include "server/NetworkUtils.hpp"

namespace mango
{

namespace
{

constexpr std::string_view kKind = "dlna";
constexpr std::string_view kStreamMarker = "/stream/";

std::string Key(const DlnaDevice& device) { return std::string(kKind) + ":" + device.udn; }

ReceiverDevice ToDevice(const DlnaDevice& device)
{
    return ReceiverDevice{
        .receiverId = Key(device),
        .kind = std::string(kKind),
        .name = DlnaDeviceName(device.name, device.ipAddress),
        .ipAddress = device.ipAddress,
        .port = 0,
        .start = ReceiverStart::LoadUrl,
        .playlist = PlaylistType::Progressive,
        .profileKey = Key(device),
    };
}

std::string ToString(DlnaCommandResult result)
{
    switch (result)
    {
        case DlnaCommandResult::Success: return "Success";
        case DlnaCommandResult::Refused: return "NoActiveMedia";
        case DlnaCommandResult::Unreachable: break;
    }
    return "Unreachable";
}

// The app's stream behind url, when this server handed it out. Another
// owner's (the same TV browsing Mango itself) is someone else's playback.
std::optional<FileRecord> StreamOf(const std::string& url)
{
    const auto parts = DlnaUrl::Split(url);
    const auto streamId = StreamId::FromStreamUrl(url);
    if (!parts || !streamId || !NetworkUtils::IsThisMachine(parts->host))
    {
        return std::nullopt;
    }
    const auto stream = StreamManager::GetInstance().FindStream(*streamId);
    return stream && stream->owner == StreamOwner::App() ? std::optional(stream->record) : std::nullopt;
}

// "http://ip:port/cover/<id>" for "http://ip:port/stream/<id>/stream.ts".
std::string CoverUrl(const std::string& contentUrl)
{
    const auto marker = contentUrl.find(kStreamMarker);
    const auto streamId = StreamId::FromStreamUrl(contentUrl);
    return marker == std::string::npos || !streamId ? std::string()
                                                    : contentUrl.substr(0, marker) + "/cover/" + *streamId;
}

std::string WithStart(const std::string& url, double startSeconds)
{
    return startSeconds > 0.0 ? std::format("{}?start={:.3f}", url, startSeconds) : url;
}

// The TV's URL without ?start=.
std::string WithoutQuery(const std::string& url) { return url.substr(0, url.find('?')); }

std::string StateOf(const std::string& transportState)
{
    if (transportState.empty()) return "Unreachable";
    if (transportState == "PLAYING") return "Playing";
    if (transportState == "PAUSED_PLAYBACK") return "Paused";
    if (transportState == "TRANSITIONING") return "Buffering";
    // STOPPED and NO_MEDIA_PRESENT: a stop or the end alike. The end
    // detector tells them apart by the last position.
    return "Idle";
}

}  // namespace

std::string_view DlnaReceiver::Kind() const { return kKind; }

ReceiverDiscovery DlnaReceiver::Discover()
{
    const auto found = DlnaDiscovery::Discover();

    ReceiverDiscovery discovery;
    discovery.succeeded = found.succeeded;
    std::lock_guard lock(m_mutex);
    for (const auto& device : found.devices)
    {
        m_devices[Key(device)] = device;
        discovery.devices.push_back(ToDevice(device));
    }
    return discovery;
}

std::optional<DlnaDevice> DlnaReceiver::Find(const ReceiverDevice& device)
{
    std::lock_guard lock(m_mutex);
    const auto it = m_devices.find(device.receiverId);
    if (it == m_devices.end())
    {
        Log::Warning(LogCategory::Cast, "DLNA: {} not found by a scan yet", device.receiverId);
        return std::nullopt;
    }
    return it->second;
}

std::optional<DlnaReceiver::Loaded> DlnaReceiver::LoadedOn(const ReceiverDevice& device)
{
    std::lock_guard lock(m_mutex);
    const auto it = m_loaded.find(device.receiverId);
    return it == m_loaded.end() ? std::nullopt : std::optional(it->second);
}

CastPlaybackStatus DlnaReceiver::QueryStatus(const ReceiverDevice& device)
{
    const auto dlna = Find(device);
    if (!dlna)
    {
        CastPlaybackStatus unreachable;
        unreachable.state = "Unreachable";
        return unreachable;
    }
    return ToStatus(DlnaControl::QueryStatus(*dlna), LoadedOn(device));
}

// The TV's position counts from where the last load started (assumed until
// checked on real TVs, see the scope).
CastPlaybackStatus DlnaReceiver::ToStatus(const DlnaTransportStatus& transport, const std::optional<Loaded>& loaded)
{
    CastPlaybackStatus status;
    status.state = StateOf(transport.state);
    status.tvDurationSeconds = transport.durationSeconds;
    status.durationSeconds = transport.durationSeconds;
    status.currentTimeSeconds = transport.positionSeconds;

    // Some TVs leave TrackURI empty: then it's what Mango loaded.
    const auto url = !transport.trackUri.empty() ? WithoutQuery(transport.trackUri)
                     : loaded                   ? loaded->media.url
                                                : std::string();
    const auto stream = StreamOf(url);
    status.isFromThisServer = stream.has_value();
    status.hasMediaInfo = !url.empty();
    if (!stream)
    {
        return status;
    }

    status.fastHash = stream->fastHash;
    status.mediaTitle = loaded ? loaded->media.title : std::string();
    if (stream->mediaInfo.durationSec > 0)
    {
        status.durationSeconds = static_cast<double>(stream->mediaInfo.durationSec);
    }
    if (loaded && loaded->media.url == url)
    {
        status.currentTimeSeconds = loaded->startSeconds + transport.positionSeconds;
    }
    if (status.durationSeconds > 0.0)
    {
        status.currentTimeSeconds = std::min(status.currentTimeSeconds, status.durationSeconds);
    }
    return status;
}

std::string DlnaReceiver::Play(const ReceiverDevice& device)
{
    const auto dlna = Find(device);
    return dlna ? ToString(DlnaControl::Play(*dlna)) : "Unreachable";
}

std::string DlnaReceiver::Pause(const ReceiverDevice& device)
{
    const auto dlna = Find(device);
    return dlna ? ToString(DlnaControl::Pause(*dlna)) : "Unreachable";
}

std::string DlnaReceiver::Stop(const ReceiverDevice& device)
{
    const auto dlna = Find(device);
    return dlna ? ToString(DlnaControl::Stop(*dlna)) : "Unreachable";
}

// Reloads the stream at the position: the route starts at the segment that
// contains it. Works on every TV, with a short black screen.
std::string DlnaReceiver::Seek(const ReceiverDevice& device, double positionSeconds)
{
    const auto loaded = LoadedOn(device);
    if (!loaded)
    {
        return "NoActiveMedia";
    }
    return LoadAt(device, loaded->media, positionSeconds);
}

std::string DlnaReceiver::SetSubtitleTrack(const ReceiverDevice&, const std::string&, int)
{
    return "TrackNotAvailable";
}

std::string DlnaReceiver::Load(const ReceiverDevice& device, const ReceiverLoadRequest& request)
{
    const auto stream = StreamOf(request.contentUrl);
    DlnaMedia media{
        .title = request.title,
        .url = WithoutQuery(request.contentUrl),
        .coverUrl = stream && stream->coverFileName ? CoverUrl(request.contentUrl) : std::string(),
        .durationSeconds = stream ? static_cast<double>(stream->mediaInfo.durationSec) : 0.0,
    };
    return LoadAt(device, std::move(media), request.startTimeSeconds);
}

std::string DlnaReceiver::LoadAt(const ReceiverDevice& device, DlnaMedia media, double startSeconds)
{
    const auto dlna = Find(device);
    if (!dlna)
    {
        return "Unreachable";
    }

    {
        std::lock_guard lock(m_mutex);
        m_loaded[device.receiverId] = Loaded{.media = media, .startSeconds = startSeconds};
    }

    auto request = media;
    request.url = WithStart(media.url, startSeconds);
    const auto result = DlnaControl::Load(*dlna, request);
    Log::Info(LogCategory::Cast, "DLNA load on {} at {:.1f} s: {}", dlna->name, startSeconds, ToString(result));
    return ToString(result);
}

}  // namespace mango
