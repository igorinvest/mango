#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <glaze/glaze.hpp>

#include "../RemoteState.hpp"
#include "PushState.hpp"

// The messages of pushing playback to a paired Mango, on the data channel next to
// the control messages. Only along the pairing: A (the library) sends
// requests and controls to its clients, B (the client) sends its targets,
// results and status to its source. Read ignoring unknown keys; every key
// is spelled out below, fields are only ever added. An older Mango ignores
// the types it doesn't know.
namespace mango::remote
{

// B → A, right after the link is up and whenever they change: what A may
// play on. Empty while B doesn't allow A to push. Each target's keys are
// RemoteReceiverTarget's member names (id, kind, name, tv), which the
// state JSON uses too.
struct ReceiverTargetsMessage
{
    std::string type = "receiverTargets";
    std::vector<RemoteReceiverTarget> targets;
};

// A → B: play A's fastHash on target from startSeconds. Tracks: only what
// A's user chose; B picks the rest as for its own Play.
struct CastRequest
{
    std::string type = "castRequest";
    std::uint32_t requestId = 0;
    std::string target;
    std::string fastHash;
    double startSeconds = 0.0;
    std::optional<int> audioTrackId;
    std::optional<int> subtitleTrackId;
};

// B → A: error "notAllowed", "busy", "targetGone", "unavailable", or a
// stream start error from B's initiate.
struct CastRequestResult
{
    std::string type = "castRequestResult";
    std::uint32_t requestId = 0;
    bool success = false;
    std::string error;
};

// A → B: action "play", "pause", "seek" (to seconds) or "stop", on a
// playback this A pushed.
struct CastControl
{
    std::string type = "castControl";
    std::string target;
    std::string action;
    double seconds = 0.0;
};

// A → B: switch the pushed playback's subtitle (-1: off).
struct CastSetSubtitle
{
    std::string type = "castSetSubtitle";
    std::string target;
    int subtitleTrackId = -1;
};

// B → A: how the pushed playback is doing, on every change and at least
// every 5 seconds while it plays.
struct CastStatusMessage
{
    std::string type = "castStatus";
    std::string target;
    std::string fastHash;
    PushState state = PushState::Idle;
    double positionSeconds = 0.0;
    double durationSeconds = 0.0;
    int audioTrackId = -1;
    int subtitleTrackId = -1;

    bool operator==(const CastStatusMessage&) const = default;
};

}  // namespace mango::remote

template <>
struct glz::meta<mango::remote::PushState>
{
    using enum mango::remote::PushState;
    static constexpr auto keys = mango::remote::PushStates::kNames;
    static constexpr std::array value{Idle, Loading, Playing, Paused, Buffering, Ended, Error};
};

template <>
struct glz::meta<mango::remote::ReceiverTargetsMessage>
{
    using T = mango::remote::ReceiverTargetsMessage;
    static constexpr auto value = object("type", &T::type, "targets", &T::targets);
};

template <>
struct glz::meta<mango::remote::CastRequest>
{
    using T = mango::remote::CastRequest;
    static constexpr auto value = object("type", &T::type, "requestId", &T::requestId, "target", &T::target,
        "fastHash", &T::fastHash, "startSeconds", &T::startSeconds, "audioTrackId", &T::audioTrackId,
        "subtitleTrackId", &T::subtitleTrackId);
};

template <>
struct glz::meta<mango::remote::CastRequestResult>
{
    using T = mango::remote::CastRequestResult;
    static constexpr auto value =
        object("type", &T::type, "requestId", &T::requestId, "success", &T::success, "error", &T::error);
};

template <>
struct glz::meta<mango::remote::CastControl>
{
    using T = mango::remote::CastControl;
    static constexpr auto value =
        object("type", &T::type, "target", &T::target, "action", &T::action, "seconds", &T::seconds);
};

template <>
struct glz::meta<mango::remote::CastSetSubtitle>
{
    using T = mango::remote::CastSetSubtitle;
    static constexpr auto value =
        object("type", &T::type, "target", &T::target, "subtitleTrackId", &T::subtitleTrackId);
};

template <>
struct glz::meta<mango::remote::CastStatusMessage>
{
    using T = mango::remote::CastStatusMessage;
    static constexpr auto value = object("type", &T::type, "target", &T::target, "fastHash", &T::fastHash, "state",
        &T::state, "positionSeconds", &T::positionSeconds, "durationSeconds", &T::durationSeconds, "audioTrackId",
        &T::audioTrackId, "subtitleTrackId", &T::subtitleTrackId);
};
