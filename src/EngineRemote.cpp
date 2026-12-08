#include "EngineRemote.hpp"

#include <algorithm>

#include "common/ErrorCode.hpp"
#include "configuration/Settings.hpp"
#include "log/Log.hpp"
#include "network/NetworkInterfaces.hpp"
#include "pipeline/StreamId.hpp"
#include "remote/RemoteCore.hpp"
#include "remote/RemoteStreaming.hpp"
#include "remote/streaming/DirectPath.hpp"
#include "remote/streaming/RemoteEntryId.hpp"
#include "server/StreamingSession.hpp"

namespace mango
{

namespace
{

constexpr std::string_view kRouteMarker = "/remote/";
constexpr std::string_view kStreamMarker = "/stream/";
constexpr std::size_t kPeerIdLength = 64;
constexpr auto kDirectSetting = "remoteDirectPlayback";

std::string RelayUrl(const std::string& serverUrl, const std::string& peerId)
{
    return serverUrl + std::string(kRouteMarker) + peerId;
}

std::string PairKey(const std::string& peerId, const std::string& deviceKey) { return peerId + " " + deviceKey; }

// "http://<ip>:<port>" of ".../stream/<streamId>/...".
std::string ServerOfUrl(std::string_view url)
{
    const auto stream = url.find(kStreamMarker);
    return stream == std::string_view::npos ? std::string() : std::string(url.substr(0, stream));
}

StreamInitiation FromResult(const remote::InitiateResult& result)
{
    StreamInitiation payload;
    payload.success = result.success;
    payload.error = result.success ? std::string() : (result.error.empty() ? ErrorCode::Unknown : result.error);
    payload.streamId = result.streamId;
    payload.streamAddress = result.streamAddress;
    payload.subtitleAddress = result.subtitleAddress;
    payload.startedNewTranscode = result.startedNewTranscode;
    payload.audioTrackId = result.audioTrackId;
    payload.subtitleTrackId = result.subtitleTrackId;
    return payload;
}

// The <peerId> of a ".../remote/<peerId>/..." URL.
std::optional<std::string> PeerOfUrl(std::string_view url)
{
    const auto start = url.find(kRouteMarker);
    if (start == std::string_view::npos)
    {
        return std::nullopt;
    }
    const auto peerId = url.substr(start + kRouteMarker.size(), kPeerIdLength);
    const auto after = start + kRouteMarker.size() + kPeerIdLength;
    if (peerId.size() != kPeerIdLength || after >= url.size() || url[after] != '/')
    {
        return std::nullopt;
    }
    return std::string(peerId);
}

}  // namespace

EngineRemote::EngineRemote(StreamingSession& session, RemoteStreaming& remote) : m_session(session), m_remote(remote)
{
}

bool EngineRemote::Is(const std::string& fastHash) { return remote::RemoteEntryId::Is(fastHash); }

std::optional<TranscodeStatus> EngineRemote::TranscodeStatusOf(const std::string& entryId) const
{
    const auto stream = m_remote.Core().Playback().Find(entryId);
    return stream ? stream->transcode : std::nullopt;
}

StreamInitiation EngineRemote::Initiate(
    const std::string& entryId, const TrackRequest& tracks, PlaylistType playlist, const std::string& deviceKey)
{
    const auto parts = remote::RemoteEntryId::Parse(entryId);
    const auto serverUrl = parts ? m_session.Open(StreamOwner::App()) : std::nullopt;
    if (!serverUrl)
    {
        StreamInitiation failed;
        failed.error = parts ? ErrorCode::NoNetwork : ErrorCode::Unknown;
        return failed;
    }

    auto payload =
        FromResult(m_remote.Core().Playback().Initiate(entryId, tracks, playlist, deviceKey));
    payload.serverUrl = RelayUrl(*serverUrl, parts->peerId);
    payload.path = "relay";
    if (!payload.success)
    {
        m_session.NotePlaybackEnded(StreamOwner::App());
        return payload;
    }
    ChoosePath(entryId, parts->peerId, deviceKey, payload);
    return payload;
}

// This server stays open either way: the TV may fall back to the relay.
void EngineRemote::ChoosePath(
    const std::string& entryId, const std::string& peerId, const std::string& deviceKey, StreamInitiation& payload)
{
    const auto stream = m_remote.Core().Playback().Find(entryId);
    if (!stream)
    {
        return;
    }

    const remote::DirectPath::Offer offer{stream->offeredDirectUrl, stream->streamId, stream->directProbe};
    const remote::DirectPath::Inputs inputs{.enabled = Settings::GetBoolSetting(kDirectSetting).value_or(true),
        .failedBefore = FailedBefore(peerId, deviceKey),
        .seenNearby = m_remote.Core().IsSeenNearby(peerId),
        .interfaces = ListNetworkInterfaces()};
    const auto choice = remote::DirectPath::Choose(offer, inputs, remote::DirectPath::HttpFetch());
    Log::Info(LogCategory::Remote, "{}: {} ({})", entryId, choice.direct ? "direct" : "relayed", choice.reason);

    m_remote.Core().Playback().SetDirectUrl(entryId, choice.direct ? offer.directUrl : std::string());
    if (choice.direct)
    {
        payload.serverUrl = offer.directUrl;
        payload.path = "direct";
    }
}

bool EngineRemote::FailedBefore(const std::string& peerId, const std::string& deviceKey) const
{
    std::lock_guard lock(m_mutex);
    return m_relayOnly.contains(PairKey(peerId, deviceKey));
}

std::optional<std::string> EngineRemote::FallBackToRelay(const std::string& entryId, const std::string& deviceKey)
{
    const auto parts = remote::RemoteEntryId::Parse(entryId);
    const auto serverUrl = parts ? m_session.Open(StreamOwner::App()) : std::nullopt;
    if (!serverUrl)
    {
        return std::nullopt;
    }
    {
        std::lock_guard lock(m_mutex);
        m_relayOnly.insert(PairKey(parts->peerId, deviceKey));
    }
    m_remote.Core().Playback().SetDirectUrl(entryId, {});
    Log::Info(LogCategory::Remote, "{}: falling back to the relay for {}", entryId,
        deviceKey.empty() ? "this player" : deviceKey);
    return RelayUrl(*serverUrl, parts->peerId);
}

std::string EngineRemote::PrepareLoad(const std::string& entryId, const std::string& contentUrl,
    std::vector<CastSubtitleTrackRef>& tracks, int& activeTrack, double startSeconds)
{
    const auto stream = m_remote.Core().Playback().Find(entryId);
    const auto servable = [&](int index) { return stream && std::ranges::contains(stream->subtitleTracks, index); };

    std::erase_if(tracks, [&](const CastSubtitleTrackRef& track) { return !servable(track.index); });
    if (activeTrack >= 0 && !servable(activeTrack))
    {
        Log::Warning(LogCategory::Subtitles, "{} can't serve subtitle track {}; loading without subtitles", entryId,
            activeTrack);
        activeTrack = -1;
    }
    if (!stream)
    {
        return {};
    }

    m_remote.Core().Playback().Started(entryId, startSeconds);
    if (!stream->hasCover)
    {
        return {};
    }
    return contentUrl.substr(0, contentUrl.find("/stream/")) + "/cover/" + stream->streamId;
}

bool EngineRemote::CanServeSubtitle(const std::string& entryId, int subtitleTrackIndex) const
{
    const auto stream = m_remote.Core().Playback().Find(entryId);
    return stream && std::ranges::contains(stream->subtitleTracks, subtitleTrackIndex);
}

void EngineRemote::ReportProgress(
    const std::string& entryId, double positionSeconds, int audioTrackId, int subtitleTrackId)
{
    m_remote.Core().Playback().ReportProgress(entryId, positionSeconds, audioTrackId, subtitleTrackId);
}

PlaybackEndKind EngineRemote::Classify(const std::string& entryId, const PlayerEnd& end)
{
    const auto stream = m_remote.Core().Playback().Find(entryId);
    const auto entry = m_remote.Core().FindLibraryEntry(entryId);
    const auto kind = PlaybackEndDetector::Decide(end, entry ? entry->durationSeconds : 0.0,
        stream ? stream->lastPosition : std::nullopt, stream && stream->stoppedByUser);
    if (kind == PlaybackEndKind::Finished || kind == PlaybackEndKind::Stopped)
    {
        m_session.NotePlaybackEnded(StreamOwner::App());
        m_remote.Core().Playback().Ended(entryId);
    }
    return kind;
}

void EngineRemote::NoteStoppedByUser(const std::string& entryId)
{
    m_remote.Core().Playback().NoteStoppedByUser(entryId);
    m_remote.Core().Playback().Ended(entryId);
    m_session.NotePlaybackEnded(StreamOwner::App());
}

std::string EngineRemote::EntryForUrl(const std::string& contentUrl) const
{
    const auto streamId = StreamId::FromStreamUrl(contentUrl);
    if (!streamId)
    {
        return {};
    }
    auto& playback = m_remote.Core().Playback();
    const auto peerId = PeerOfUrl(contentUrl);
    const auto entryId = peerId ? playback.FindByStream(*peerId, *streamId)
                                : playback.FindByDirectStream(ServerOfUrl(contentUrl), *streamId);
    return entryId.value_or("");
}

}  // namespace mango
