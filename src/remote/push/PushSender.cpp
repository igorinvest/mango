#include "PushSender.hpp"

#include "../../common/ErrorCode.hpp"
#include "../../log/Log.hpp"
#include "../signaling/SignalingMessages.hpp"

namespace mango::remote
{

namespace
{

CastRequestResult Failed(const std::string& error)
{
    CastRequestResult result;
    result.error = error;
    return result;
}

}  // namespace

PushSender::PushSender(SessionThread& thread, Callbacks callbacks) : m_thread(thread), m_callbacks(std::move(callbacks))
{
}

PushSender::~PushSender() { FailAll(); }

CastRequestResult PushSender::Request(const std::string& peerId, const std::string& target,
    const std::string& fastHash, double startSeconds, const TrackRequest& tracks)
{
    auto promise = std::make_shared<std::promise<CastRequestResult>>();
    auto future = promise->get_future();
    CastRequest request{.requestId = 0,
        .target = target,
        .fastHash = fastHash,
        .startSeconds = startSeconds,
        .audioTrackId = tracks.audioTrackId,
        .subtitleTrackId = tracks.subtitleTrackId};

    m_thread.Post([this, alive = std::weak_ptr(m_lifetime), peerId, request, promise]() mutable {
        if (!alive.lock())
        {
            promise->set_value(Failed(ErrorCode::PeerLinkLost));
            return;
        }
        request.requestId = m_nextId++;
        m_pending.emplace(request.requestId, Pending{peerId, promise});
        if (!m_callbacks.send(peerId, signaling::Write(request)))
        {
            Fail(request.requestId, ErrorCode::PeerOffline);
        }
    });

    if (future.wait_for(kRequestTimeout) != std::future_status::ready)
    {
        Log::Warning(LogCategory::Remote, "push to {}: no answer in {} s", peerId.substr(0, 8), kRequestTimeout.count());
        return Failed(ErrorCode::PeerTimeout);
    }
    return future.get();
}

void PushSender::Control(const std::string& peerId, const std::string& target, const std::string& action, double seconds)
{
    Send(peerId, signaling::Write(CastControl{.target = target, .action = action, .seconds = seconds}));
}

void PushSender::SetSubtitle(const std::string& peerId, const std::string& target, int subtitleTrackId)
{
    Send(peerId, signaling::Write(CastSetSubtitle{.target = target, .subtitleTrackId = subtitleTrackId}));
}

void PushSender::HandleResult(const std::string& peerId, const std::string& text)
{
    const auto result = signaling::Read<CastRequestResult>(text);
    const auto found = result ? m_pending.find(result->requestId) : m_pending.end();
    if (found == m_pending.end() || found->second.peerId != peerId)
    {
        return;
    }
    const auto pending = found->second;
    m_pending.erase(found);
    pending.result->set_value(*result);
}

void PushSender::OnLinkDown(const std::string& peerId)
{
    std::vector<std::uint32_t> requestIds;
    for (const auto& [requestId, pending] : m_pending)
    {
        if (pending.peerId == peerId)
        {
            requestIds.push_back(requestId);
        }
    }
    for (const auto requestId : requestIds)
    {
        Fail(requestId, ErrorCode::PeerLinkLost);
    }
}

void PushSender::FailAll()
{
    for (auto& [requestId, pending] : std::exchange(m_pending, {}))
    {
        pending.result->set_value(Failed(ErrorCode::PeerLinkLost));
    }
}

void PushSender::Fail(std::uint32_t requestId, const std::string& error)
{
    const auto found = m_pending.find(requestId);
    if (found == m_pending.end())
    {
        return;
    }
    const auto pending = found->second;
    m_pending.erase(found);
    pending.result->set_value(Failed(error));
}

void PushSender::Send(const std::string& peerId, std::string text)
{
    m_thread.Post([this, alive = std::weak_ptr(m_lifetime), peerId, text = std::move(text)] {
        if (alive.lock())
        {
            m_callbacks.send(peerId, text);
        }
    });
}

}  // namespace mango::remote
