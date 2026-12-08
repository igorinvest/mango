#pragma once

// Why a stream or a push didn't start, as the apps and paired Mangos get
// it. An open set: a stream's own error (ConversionErrors::ToString)
// passes through as is.
namespace ErrorCode
{

// A push the other Mango refused: its user is playing, pushing is off
// there, the device is gone, or nothing can play it.
inline constexpr char Busy[] = "busy";
inline constexpr char NotAllowed[] = "notAllowed";
inline constexpr char TargetGone[] = "targetGone";
inline constexpr char Unavailable[] = "unavailable";

// The other Mango didn't answer.
inline constexpr char PeerOffline[] = "peerOffline";
inline constexpr char PeerTimeout[] = "peerTimeout";
inline constexpr char PeerLinkLost[] = "peerLinkLost";

// Starting a stream.
inline constexpr char NoNetwork[] = "noNetwork";
inline constexpr char InvalidTarget[] = "invalidTarget";
inline constexpr char Unknown[] = "unknown";

}  // namespace ErrorCode
