#include "RemoteSource.hpp"

#include <fstream>
#include <iterator>

#include "../../common/ErrorCode.hpp"
#include "../../log/Log.hpp"
#include "../../pipeline/stream/target/DeviceKind.hpp"
#include "../../server/RequestGuard.hpp"
#include "../identity/Crypto.hpp"
#include "../signaling/MessageHandlers.hpp"
#include "../signaling/SignalingMessages.hpp"
#include "RemoteTarget.hpp"

namespace mango::remote
{

namespace
{

constexpr std::string_view kLibraryPath = "/library";
constexpr std::string_view kCoverPrefix = "/library-cover/";

// Covers are a few hundred KB; anything far bigger isn't one.
constexpr std::uintmax_t kMaxCoverBytes = 16 * 1024 * 1024;

// 128 bits: can't be guessed by another device at the same address.
constexpr std::size_t kDirectProbeBytes = 16;

std::optional<std::string> ReadFile(const std::filesystem::path& path)
{
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > kMaxCoverBytes)
    {
        return std::nullopt;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

std::string ShortId(const std::string& deviceId) { return deviceId.substr(0, 8); }

// A requested track for the log: "auto" when this side picks.
std::string Describe(std::optional<int> trackId) { return trackId ? std::to_string(*trackId) : "auto"; }

InitiateResult Unavailable(std::uint32_t requestId)
{
    InitiateResult result;
    result.requestId = requestId;
    result.error = ErrorCode::Unavailable;
    return result;
}

}  // namespace

RemoteSource::RemoteSource(SessionThread& thread, Callbacks callbacks)
    : m_thread(thread), m_callbacks(std::move(callbacks))
{
}

RemoteSource::~RemoteSource()
{
    m_worker.Stop();
    if (const auto host = Host())
    {
        host->SetTranscodeListener({});
    }
}

void RemoteSource::SetHost(std::shared_ptr<RemoteHost> host)
{
    if (host)
    {
        ListenToTranscodes(*host);
    }
    std::shared_ptr<RemoteHost> previous;
    {
        std::lock_guard lock(m_hostMutex);
        previous = std::exchange(m_host, std::move(host));
    }
    if (previous)
    {
        previous->SetTranscodeListener({});
    }
}

void RemoteSource::ListenToTranscodes(RemoteHost& host)
{
    // Cleared in the destructor, which waits for a call in flight.
    host.SetTranscodeListener([this, alive = std::weak_ptr(m_lifetime)](const std::string& peerId) {
        m_thread.Post([this, alive, peerId] {
            if (alive.lock())
            {
                SendTranscodeStatus(peerId);
            }
        });
    });
}

void RemoteSource::OnLinkUp(const std::string& peerId) { SendTranscodeStatus(peerId); }

std::shared_ptr<RemoteHost> RemoteSource::Host() const
{
    std::lock_guard lock(m_hostMutex);
    return m_host;
}

bool RemoteSource::HandleMessage(const std::string& peerId, const std::string& type, const std::string& text)
{
    using Self = RemoteSource;
    static constexpr NameTable<MessageHandler<Self>, 4> kHandlers{{
        {"initiate", &ReadThen<InitiateRequest, &Self::Initiate>},
        {"playbackStart", &ReadThen<PlaybackStart, &Self::OnPlaybackStart>},
        {"playbackEnded", &ReadThen<PlaybackEnded, &Self::OnPlaybackEnded>},
        {"playbackProgress", &ReadThen<PlaybackProgress, &Self::OnPlaybackProgress>},
    }};
    return Dispatch(kHandlers, *this, type, peerId, text);
}

void RemoteSource::OnPlaybackStart(const std::string&, const PlaybackStart& start)
{
    if (const auto host = Host())
    {
        host->PlaybackStarted(start.fastHash, start.startSeconds);
    }
}

void RemoteSource::OnPlaybackEnded(const std::string& peerId, const PlaybackEnded& ended)
{
    if (const auto host = Host())
    {
        host->PlaybackEnded(peerId, ended.fastHash);
        NoteEnded(peerId, ended.fastHash);
    }
}

void RemoteSource::OnPlaybackProgress(const std::string& peerId, const PlaybackProgress& progress)
{
    if (const auto host = Host())
    {
        host->ReportPlaybackProgress(peerId,
            progress.fastHash, progress.positionSeconds, progress.audioTrackId, progress.subtitleTrackId);
    }
}

ForwardingAdapter::Host RemoteSource::AdapterHost()
{
    return {.serverUrl = [this]() -> std::optional<std::string> {
                const auto host = Host();
                return host ? host->ServerUrl() : std::nullopt;
            },
        .localRoute = [this](const std::string& path) { return LocalRoute(path); }};
}

void RemoteSource::Initiate(const std::string& peerId, const InitiateRequest& request)
{
    Log::Info(LogCategory::Remote, "{} asks for {} audio={} subtitle={} (TV {})", ShortId(peerId), request.fastHash,
        Describe(request.audioTrackId), Describe(request.subtitleTrackId),
        request.tvDeviceKey.empty() ? "-" : request.tvDeviceKey);

    const StreamDevice device{
        .kind = DeviceKind::Remote, .id = peerId, .name = m_callbacks.nameOf ? m_callbacks.nameOf(peerId) : std::string()};
    m_worker.Run([this, peerId, request, device] {
        const auto host = Host();
        const auto previous = host ? host->CurrentStreamFastHash(peerId) : std::string();
        auto result = host ? Start(*host, request, device) : Unavailable(request.requestId);
        m_thread.Post([this, alive = std::weak_ptr(m_lifetime), peerId, fastHash = request.fastHash, previous,
                          result] {
            if (alive.lock())
            {
                OnStarted(peerId, fastHash, previous, result);
            }
        });
    });
}

InitiateResult RemoteSource::Start(RemoteHost& host, const InitiateRequest& request, const StreamDevice& device)
{
    InitiateResult result;
    result.requestId = request.requestId;
    const auto target = RemoteTarget::Read(request.target.str);
    if (!target)
    {
        Log::Warning(LogCategory::Remote, "initiate {} refused: target {}", request.fastHash, target.error());
        result.error = ErrorCode::InvalidTarget;
        return result;
    }

    const auto hosted = host.StartStream(
        request.fastHash, TrackRequest{request.audioTrackId, request.subtitleTrackId}, *target, device);
    const auto& initiation = hosted.initiation;
    result.success = initiation.success;
    result.error = initiation.error;
    result.streamId = initiation.streamId;
    result.streamAddress = initiation.streamAddress;
    result.subtitleAddress = initiation.subtitleAddress;
    result.startedNewTranscode = initiation.startedNewTranscode;
    result.subtitleTracks = hosted.subtitleTracks;
    result.hasCover = hosted.hasCover;
    result.audioTrackId = initiation.audioTrackId;
    result.subtitleTrackId = initiation.subtitleTrackId;
    if (result.success)
    {
        OfferDirect(host, initiation, result);
    }
    return result;
}

// A TV on this network may fetch the stream from here instead of through
// B's relay: B checks the probe before it hands the TV this address.
void RemoteSource::OfferDirect(RemoteHost& host, const StreamInitiation& initiation, InitiateResult& result)
{
    const auto probe = Crypto::ToHex(Crypto::RandomBytes(kDirectProbeBytes));
    if (initiation.serverUrl.empty() || !host.WriteDirectProbe(initiation.streamId, probe))
    {
        Log::Info(LogCategory::Remote, "no direct address offered for {}", initiation.streamId);
        return;
    }
    result.directUrl = initiation.serverUrl;
    result.directProbe = probe;
}

void RemoteSource::OnStarted(
    const std::string& peerId, const std::string& fastHash, const std::string& previous, const InitiateResult& result)
{
    m_callbacks.send(peerId, signaling::Write(result));
    if (result.success)
    {
        TrackConversion(peerId, fastHash);
        NoticeStarted(peerId, fastHash, previous);
    }
}

void RemoteSource::NoticeStarted(const std::string& peerId, const std::string& fastHash, const std::string& previous)
{
    const auto host = Host();
    if (!host || previous == fastHash)
    {
        return;
    }

    m_callbacks.onNotice("remoteStreamStarted", peerId, host->Title(fastHash));
}

// ---- Conversion status ------------------------------------------------------

// The first status goes right after initiateResult: a reused, finished
// conversion lets B's player start at once.
void RemoteSource::TrackConversion(const std::string& peerId, const std::string& fastHash)
{
    m_peerStreams[peerId] = PeerStream{.fastHash = fastHash};
    SendTranscodeStatus(peerId);
}

void RemoteSource::NoteEnded(const std::string& peerId, const std::string& fastHash)
{
    if (const auto found = m_peerStreams.find(peerId); found != m_peerStreams.end() && found->second.fastHash == fastHash)
    {
        found->second.ended = true;
    }
}

void RemoteSource::SendTranscodeStatus(const std::string& peerId)
{
    const auto found = m_peerStreams.find(peerId);
    if (found == m_peerStreams.end())
    {
        return;
    }
    const auto host = Host();
    if (!host || !SendTranscodeStatus(*host, peerId, found->second, host->CurrentTranscode(peerId)))
    {
        m_peerStreams.erase(found);
    }
}

// A link that's down drops the message; the next event, or the link coming
// back up, tells B again.
bool RemoteSource::SendTranscodeStatus(
    RemoteHost& host, const std::string& peerId, const PeerStream& stream, const TranscodeStatus& status)
{
    if (host.CurrentStreamFastHash(peerId) != stream.fastHash)
    {
        return false;
    }
    // Just started: no progress yet.
    if (status.fastHash != stream.fastHash)
    {
        return true;
    }

    m_callbacks.send(peerId, signaling::Write(TranscodeStatusMessage{
                                 .fastHash = status.fastHash, .percent = status.percent, .error = status.error}));
    const bool finished = status.percent >= 100.0 || !status.error.empty();
    return !(stream.ended && finished);
}

// ---- Library ----------------------------------------------------------------

std::optional<LocalResponse> RemoteSource::LocalRoute(const std::string& path)
{
    const auto host = Host();
    if (!host)
    {
        return std::nullopt;
    }
    if (path == kLibraryPath)
    {
        return LibraryResponse(*host);
    }
    if (path.starts_with(kCoverPrefix))
    {
        const auto fastHash = path.substr(kCoverPrefix.size());
        if (const auto cover = CoverResponse(*host, fastHash))
        {
            return cover;
        }
        return LocalResponse{.status = 404, .contentType = "text/plain", .body = "no cover"};
    }
    return std::nullopt;
}

LocalResponse RemoteSource::LibraryResponse(RemoteHost& host)
{
    RemoteLibrary library{.entries = host.SharedLibrary(), .covers = {}};
    for (const auto& entry : library.entries)
    {
        if (host.CoverFile(entry.fastHash))
        {
            library.covers.push_back(entry.fastHash);
        }
    }
    return {.status = 200, .contentType = "application/json", .body = signaling::Write(library)};
}

std::optional<LocalResponse> RemoteSource::CoverResponse(RemoteHost& host, const std::string& fastHash)
{
    if (!RequestGuard::IsSafePathSegment(fastHash))
    {
        return std::nullopt;
    }
    const auto file = host.CoverFile(fastHash);
    auto bytes = file ? ReadFile(*file) : std::nullopt;
    if (!bytes)
    {
        return std::nullopt;
    }
    const auto type = file->extension() == ".png" ? "image/png" : "image/jpeg";
    return LocalResponse{.status = 200, .contentType = type, .body = std::move(*bytes)};
}

}  // namespace mango::remote
