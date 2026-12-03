#pragma once

#include <string>

namespace mango
{

// A DLNA TV's name for the device list. Some TVs put their own address in
// their friendlyName ("TCL TV (192.168.0.14)", "[TV] 192.168.0.14"); it's
// taken out with the brackets or separator around it. A name that's only
// the address stays as it is.
[[nodiscard]] std::string DlnaDeviceName(const std::string& friendlyName, const std::string& ipAddress);

}  // namespace mango
