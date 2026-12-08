#include "CastPlaybackEnd.hpp"

namespace mango::CastPlaybackEnd
{

namespace
{

PlayerEndReason FromIdleReason(IdleReason idleReason)
{
    switch (idleReason)
    {
        case IdleReason::Finished:
            return PlayerEndReason::Ended;
        case IdleReason::Cancelled:
            return PlayerEndReason::Cancelled;
        case IdleReason::Interrupted:
            return PlayerEndReason::Interrupted;
        case IdleReason::Error:
            break;
    }
    return PlayerEndReason::Error;
}

// Playing, paused or buffering: whose media it is decides.
PlayerEnd WithMedia(const CastPlaybackStatus& status)
{
    // A MEDIA_STATUS without its media object (sent around a seek) can't
    // tell whose content this is.
    if (!status.hasMediaInfo)
    {
        return {PlayerEndReason::Unknown, std::nullopt};
    }
    return {status.isFromThisServer ? PlayerEndReason::StillPlaying : PlayerEndReason::OtherContent,
        status.currentTimeSeconds};
}

// An IDLE media session reports idleReason; with no media session at all
// (the app is still up — "Active" — or gone — "Idle") it's empty.
PlayerEnd WithoutMedia(const CastPlaybackStatus& status)
{
    // IDLE without a reason: the session is still there but says nothing —
    // most often it's about to go away.
    if (!status.idleReason)
    {
        return {PlayerEndReason::SessionGone, std::nullopt};
    }
    const auto position =
        status.currentTimeSeconds > 0 ? std::optional(status.currentTimeSeconds) : std::nullopt;
    return {FromIdleReason(*status.idleReason), position};
}

}  // namespace

PlayerEnd FromStatus(const CastPlaybackStatus& status)
{
    using enum CastPlaybackState;
    if (CastPlaybackStates::HasMedia(status.state))
    {
        return WithMedia(status);
    }
    if (status.state == Idle || status.state == Active)
    {
        return WithoutMedia(status);
    }
    return {PlayerEndReason::Unknown, std::nullopt};
}

}  // namespace mango::CastPlaybackEnd
