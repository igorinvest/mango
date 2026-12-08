#pragma once

// The kinds of device a stream plays on: ReceiverDevice::kind and
// StreamDevice::kind. Named here so a typo doesn't compile; the set stays
// open — the session plays any kind its receiver supports, by the device's
// own description, not by its kind.
namespace DeviceKind
{

inline constexpr char Chromecast[] = "chromecast";
inline constexpr char Dlna[] = "dlna";

// A paired Mango's device, played on by asking that Mango.
inline constexpr char Peer[] = "peer";

// The app's own player: AirPlay's on macOS, "local" elsewhere.
inline constexpr char Airplay[] = "airplay";
inline constexpr char Local[] = "local";

// StreamDevice only: a TV browsing this server's DLNA library, a paired
// Mango's TV (this Mango hosting the stream), or not known.
inline constexpr char DlnaBrowse[] = "dlnaBrowse";
inline constexpr char Remote[] = "remote";
inline constexpr char None[] = "none";

// Session::SetDeviceKindEnabled's switch for the app's own player.
inline constexpr char LocalPlayerSwitch[] = "localPlayer";

}  // namespace DeviceKind
