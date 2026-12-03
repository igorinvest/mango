#include "PushReceiver.hpp"

#include <algorithm>
#include <cmath>

#include "../../log/Log.hpp"
#include "../signaling/SignalingMessages.hpp"
#include "../streaming/RemoteEntryId.hpp"

namespace mango::remote
{

namespace
{

std::string ShortId(const std::string& deviceId) { return deviceId.substr(0, 8); }

CastStatusMessage StatusOf(const PushPlayback& playback)
{
    const auto parts = RemoteEntryId::Parse(playback.entryId);
    return CastStatusMessage{.target = playback.target,
        .fastHash = parts ? parts->fastHash : std::string(),
        .state = playback.state,
        .positionSeconds = playback.positionSeconds,
        .durationSeconds = playback.durationSeconds,
        .audioTrackId = playback.audioTrackId,
        .subtitleTrackId = playback.subtitleTrackId};
}

// The position moves every poll while playing: only a jump counts as a
// change, the rest goes with the next 5-second status.
bool Differs(const CastStatusMessage& a, const CastStatusMessage& b)
{
    constexpr double kJumpSeconds = 3.0;
    return a.state != b.state || a.fastHash != b.fastHash || a.audioTrackId != b.audioTrackId ||
           a.subtitleTrackId != b.subtitleTrackId || a.target != b.target ||
           std::abs(a.positionSeconds - b.positionSeconds) > kJumpSeconds;
}

}  // namespace

PushReceiver::PushReceiver(SessionThread& thread, Callbacks callbacks)
    : m_thread(thread), m_callbacks(std::move(callbacks))
{
}

PushReceiver::~PushReceiver() { m_thread.Cancel(m_timer); }

void PushReceiver::SetPlayer(std::shared_ptr<PushPlayer> player)
{
    std::lock_guard lock(m_playerMutex);
    m_player = std::move(player);
}

std::shared_ptr<PushPlayer> PushReceiver::Player() const
{
    std::lock_guard lock(m_playerMutex);
    return m_player;
}

bool PushReceiver::HandleMessage(const std::string& peerId, const std::string& type, const std::string& text)
{
    if (type == "castRequest")
    {
        if (const auto request = signaling::Read<CastRequest>(text))
        {
            Request(peerId, *request);
        }
        return true;
    }
    if (type == "castControl")
    {
        if (const auto control = signaling::Read<CastControl>(text))
        {
            Control(peerId, *control);
        }
        return true;
    }
    if (type == "castSetSubtitle")
    {
        if (const auto message = signaling::Read<CastSetSubtitle>(text))
        {
            SetSubtitle(peerId, *message);
        }
        return true;
    }
    return false;
}

// ---- Links and targets ------------------------------------------------------

void PushReceiver::OnLinkUp(const std::string& peerId)
{
    m_told[peerId];
    SendTargets(peerId, true);
    Schedule();
}

void PushReceiver::OnLinkDown(const std::string& peerId)
{
    m_told.erase(peerId);
    m_pushed.erase(peerId);
}

void PushReceiver::OnPermissionChanged(const std::string& peerId)
{
    if (m_told.contains(peerId))
    {
        SendTargets(peerId, true);
    }
    if (!m_callbacks.isAllowed(peerId))
    {
        m_pushed.erase(peerId);
    }
}

// Nothing for a source this device doesn't allow: an older A sees nothing
// either way.
std::vector<RemoteReceiverTarget> PushReceiver::TargetsFor(const std::string& peerId)
{
    const auto player = Player();
    if (!player || !m_callbacks.isAllowed(peerId))
    {
        return {};
    }
    return player->Targets();
}

bool PushReceiver::HasTarget(const std::string& id)
{
    const auto player = Player();
    const auto targets = player ? player->Targets() : std::vector<RemoteReceiverTarget>{};
    return std::ranges::contains(targets, id, &RemoteReceiverTarget::id);
}

std::string PushReceiver::TargetName(const std::string& id)
{
    const auto player = Player();
    const auto targets = player ? player->Targets() : std::vector<RemoteReceiverTarget>{};
    const auto found = std::ranges::find(targets, id, &RemoteReceiverTarget::id);
    return found != targets.end() ? found->name : id;
}

void PushReceiver::SendTargets(const std::string& peerId, bool force)
{
    auto targets = TargetsFor(peerId);
    auto& told = m_told[peerId];
    if (!force && targets == told)
    {
        return;
    }
    told = targets;
    m_callbacks.send(peerId, signaling::Write(ReceiverTargetsMessage{.targets = std::move(targets)}));
}

// ---- Requests -----------------------------------------------------------------

void PushReceiver::Request(const std::string& peerId, const CastRequest& request)
{
    const auto player = Player();
    if (!m_callbacks.isAllowed(peerId))
    {
        Log::Info(LogCategory::Remote, "push from {} refused: not allowed", ShortId(peerId));
        Answer(peerId, request.requestId, "notAllowed");
        return;
    }
    if (!player)
    {
        Answer(peerId, request.requestId, "unavailable");
        return;
    }
    if (!HasTarget(request.target))
    {
        Answer(peerId, request.requestId, "targetGone");
        return;
    }

    const auto entryId = RemoteEntryId::Make(peerId, request.fastHash);
    Log::Info(LogCategory::Remote, "{} pushes {} to {} from {:.1f}", ShortId(peerId), request.fastHash,
        request.target, request.startSeconds);
    const auto requestId = request.requestId;
    const auto target = request.target;
    const auto targetName = TargetName(target);
    player->Play(peerId, target, entryId, request.startSeconds,
        TrackRequest{request.audioTrackId, request.subtitleTrackId},
        [this, alive = std::weak_ptr(m_lifetime), peerId, requestId, entryId, target, targetName](
            const std::string& error) {
            m_thread.Post([this, alive, peerId, requestId, entryId, target, targetName, error] {
                if (alive.expired())
                {
                    return;
                }
                Answer(peerId, requestId, error);
                if (error.empty())
                {
                    m_pushed[peerId] = Pushed{.target = target, .lastSent = std::nullopt, .sentAt = {}};
                    m_callbacks.onNotice("pushStarted", peerId, entryId, targetName);
                    Schedule();
                }
                else if (error == "busy")
                {
                    m_callbacks.onNotice("pushRefused", peerId, entryId, targetName);
                }
            });
        });
}

void PushReceiver::Answer(const std::string& peerId, std::uint32_t requestId, const std::string& error)
{
    m_callbacks.send(peerId,
        signaling::Write(CastRequestResult{.requestId = requestId, .success = error.empty(), .error = error}));
}

// Only on a playback this source pushed: B's user's own stays theirs.
void PushReceiver::Control(const std::string& peerId, const CastControl& control)
{
    const auto player = Player();
    if (!player || !m_pushed.contains(peerId) || !player->Playback(peerId))
    {
        Log::Info(LogCategory::Remote, "{}'s {} ignored: it didn't start what plays", ShortId(peerId), control.action);
        return;
    }
    player->Control(peerId, control.action, control.seconds);
}

void PushReceiver::SetSubtitle(const std::string& peerId, const CastSetSubtitle& message)
{
    const auto player = Player();
    if (player && m_pushed.contains(peerId) && player->Playback(peerId))
    {
        player->SetSubtitle(peerId, message.subtitleTrackId);
    }
}

// ---- Polling ------------------------------------------------------------------

void PushReceiver::Schedule()
{
    if (m_timer != 0 || m_told.empty())
    {
        return;
    }
    m_timer = m_thread.PostAfter(kPollInterval, [this, alive = std::weak_ptr(m_lifetime)] {
        if (alive.expired())
        {
            return;
        }
        m_timer = 0;
        for (const auto& [peerId, told] : std::map(m_told))
        {
            SendTargets(peerId, false);
        }
        SendStatuses();
        Schedule();
    });
}

void PushReceiver::SendStatuses()
{
    std::vector<std::string> peers;
    for (const auto& [peerId, pushed] : m_pushed)
    {
        peers.push_back(peerId);
    }
    for (const auto& peerId : peers)
    {
        SendStatus(peerId);
    }
}

// Once the playback is gone (B's user took over), "idle" goes once and
// the push ends.
void PushReceiver::SendStatus(const std::string& peerId)
{
    const auto player = Player();
    auto& pushed = m_pushed[peerId];
    const auto playback = player ? player->Playback(peerId) : std::nullopt;
    auto status = playback ? StatusOf(*playback) : CastStatusMessage{};
    status.target = pushed.target;

    const auto now = std::chrono::steady_clock::now();
    const bool due = !pushed.lastSent || Differs(*pushed.lastSent, status) ||
                     (status.state == "playing" && now - pushed.sentAt >= kStatusInterval);
    if (due)
    {
        m_callbacks.send(peerId, signaling::Write(status));
        pushed.lastSent = status;
        pushed.sentAt = now;
    }
    if (!playback)
    {
        Log::Info(LogCategory::Remote, "{}'s push ended here", ShortId(peerId));
        m_pushed.erase(peerId);
    }
}

}  // namespace mango::remote
