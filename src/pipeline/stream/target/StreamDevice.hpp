#pragma once

#include <string>

#include "DeviceKind.hpp"

// The device a stream plays on, for its folder (see StreamFolders) and its
// log. Not part of StreamTarget: the target is what stream reuse compares,
// and the device mustn't decide that.
//
// kind: "chromecast", "dlna" (a TV played from Mango), "dlnaBrowse" (a TV
// browsing Mango), "local" (the app's own player), "remote" (a paired
// Mango's TV, this Mango hosting the stream) or "none" (unknown: the CLI's
// stream, a test). id: the Chromecast's TXT id or IP, the DLNA UDN, the
// browsing TV's IP, the peer's deviceId; empty for local and none.
struct StreamDevice
{
    std::string kind = DeviceKind::None;
    std::string id;
    std::string name;

    bool operator==(const StreamDevice&) const = default;
};
