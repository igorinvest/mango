#include "DlnaDescription.hpp"

#include <pugixml.hpp>

#include "dlna/DlnaUrl.hpp"

namespace mango
{

namespace
{

constexpr std::string_view kRendererType = "urn:schemas-upnp-org:device:MediaRenderer:";
constexpr std::string_view kAVTransport = "urn:schemas-upnp-org:service:AVTransport:";
constexpr std::string_view kRenderingControl = "urn:schemas-upnp-org:service:RenderingControl:";
constexpr std::string_view kConnectionManager = "urn:schemas-upnp-org:service:ConnectionManager:";

// The element's name without a namespace prefix: most devices use the
// default namespace, a few write "d:device".
std::string_view LocalName(const pugi::xml_node& node)
{
    const std::string_view name = node.name();
    const auto colon = name.find(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

pugi::xml_node Child(const pugi::xml_node& node, std::string_view name)
{
    for (const auto& child : node.children())
    {
        if (LocalName(child) == name)
        {
            return child;
        }
    }
    return {};
}

std::string Text(const pugi::xml_node& node, std::string_view name)
{
    return Child(node, name).text().as_string();
}

// The device's service whose type starts with typePrefix (any version).
pugi::xml_node Service(const pugi::xml_node& device, std::string_view typePrefix)
{
    for (const auto& service : Child(device, "serviceList").children())
    {
        if (LocalName(service) == "service" && Text(service, "serviceType").starts_with(typePrefix))
        {
            return service;
        }
    }
    return {};
}

// Its control URL resolved against base; empty when it has none.
std::string ControlUrl(const pugi::xml_node& device, std::string_view typePrefix, const std::string& base)
{
    const auto service = Service(device, typePrefix);
    return service ? DlnaUrl::Resolve(base, Text(service, "controlURL")) : std::string();
}

bool IsRenderer(const pugi::xml_node& device)
{
    return Text(device, "deviceType").starts_with(kRendererType);
}

bool HasAVTransport(const pugi::xml_node& device) { return !ControlUrl(device, kAVTransport, "http://x/").empty(); }

// Depth first: a MediaRenderer first, else any device with AVTransport.
pugi::xml_node FindRenderer(const pugi::xml_node& device, bool requireType)
{
    if (HasAVTransport(device) && (!requireType || IsRenderer(device)))
    {
        return device;
    }
    for (const auto& child : Child(device, "deviceList").children())
    {
        if (LocalName(child) == "device")
        {
            if (const auto found = FindRenderer(child, requireType))
            {
                return found;
            }
        }
    }
    return {};
}

DlnaDevice ToDevice(const pugi::xml_node& device, const std::string& base, const std::string& location)
{
    return DlnaDevice{
        .name = Text(device, "friendlyName"),
        .udn = Text(device, "UDN"),
        .ipAddress = {},
        .location = location,
        .manufacturer = Text(device, "manufacturer"),
        .modelName = Text(device, "modelName"),
        .avTransportUrl = ControlUrl(device, kAVTransport, base),
        .avTransportType = Text(Service(device, kAVTransport), "serviceType"),
        .renderingControlUrl = ControlUrl(device, kRenderingControl, base),
        .connectionManagerUrl = ControlUrl(device, kConnectionManager, base),
    };
}

}  // namespace

std::optional<DlnaDevice> DlnaDescription::ParseRenderer(std::string_view xml, const std::string& location)
{
    pugi::xml_document document;
    if (!document.load_buffer(xml.data(), xml.size()))
    {
        return std::nullopt;
    }

    const auto root = Child(document, "root");
    const auto rootDevice = Child(root, "device");
    auto renderer = FindRenderer(rootDevice, true);
    if (!renderer)
    {
        renderer = FindRenderer(rootDevice, false);
    }
    if (!renderer)
    {
        return std::nullopt;
    }

    const auto urlBase = Text(root, "URLBase");
    auto device = ToDevice(renderer, urlBase.empty() ? location : urlBase, location);
    if (device.avTransportUrl.empty() || device.udn.empty())
    {
        return std::nullopt;
    }
    return device;
}

}  // namespace mango
