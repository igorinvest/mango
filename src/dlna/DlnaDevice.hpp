#pragma once

#include <string>
#include <vector>

namespace mango
{

// A DLNA MediaRenderer (a TV's built-in player), as its device
// description tells it. Control URLs are absolute.
struct DlnaDevice
{
    std::string name;

    // "uuid:...": stable across IP changes, the device key ("dlna:<udn>").
    std::string udn;
    std::string ipAddress;

    // The description's URL, from the SSDP reply.
    std::string location;

    std::string manufacturer;
    std::string modelName;

    // AVTransport is required: load, play, pause, stop, status.
    std::string avTransportUrl;
    // Its serviceType ("urn:schemas-upnp-org:service:AVTransport:1"), which
    // names every SOAP action sent to it.
    std::string avTransportType;
    // Optional: volume, and the formats it accepts (GetProtocolInfo).
    std::string renderingControlUrl;
    std::string connectionManagerUrl;
};

// Outcome of one discovery. succeeded is false when the search couldn't be
// sent (no usable network interface), as opposed to finding nothing.
struct DlnaDiscoveryResult
{
    std::vector<DlnaDevice> devices;
    bool succeeded = true;
};

}  // namespace mango
