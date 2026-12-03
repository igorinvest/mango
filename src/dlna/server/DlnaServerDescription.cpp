#include "DlnaServerDescription.hpp"

#include <pugixml.hpp>
#include <sstream>
#include <vector>

namespace mango
{

namespace
{

// One argument of a SCPD action.
struct Argument
{
    const char* name;
    bool out;
    const char* stateVariable;
};

struct Action
{
    const char* name;
    std::vector<Argument> arguments;
};

struct StateVariable
{
    const char* name;
    const char* dataType;
    std::vector<const char*> allowedValues = {};
    bool sendsEvents = false;
};

std::string Save(const pugi::xml_document& document)
{
    std::ostringstream text;
    document.save(text, "", pugi::format_raw);
    return text.str();
}

pugi::xml_node AddRoot(pugi::xml_document& document, const char* name, const char* ns)
{
    auto declaration = document.append_child(pugi::node_declaration);
    declaration.append_attribute("version") = "1.0";
    declaration.append_attribute("encoding") = "utf-8";
    auto root = document.append_child(name);
    root.append_attribute("xmlns") = ns;
    auto version = root.append_child("specVersion");
    version.append_child("major").text().set(1);
    version.append_child("minor").text().set(0);
    return root;
}

void AddText(pugi::xml_node node, const char* name, std::string_view value)
{
    node.append_child(name).text().set(std::string(value).c_str());
}

void AddAction(pugi::xml_node list, const Action& action)
{
    auto node = list.append_child("action");
    AddText(node, "name", action.name);
    auto arguments = node.append_child("argumentList");
    for (const auto& argument : action.arguments)
    {
        auto entry = arguments.append_child("argument");
        AddText(entry, "name", argument.name);
        AddText(entry, "direction", argument.out ? "out" : "in");
        AddText(entry, "relatedStateVariable", argument.stateVariable);
    }
}

void AddStateVariable(pugi::xml_node table, const StateVariable& variable)
{
    auto node = table.append_child("stateVariable");
    node.append_attribute("sendEvents") = variable.sendsEvents ? "yes" : "no";
    AddText(node, "name", variable.name);
    AddText(node, "dataType", variable.dataType);
    if (!variable.allowedValues.empty())
    {
        auto values = node.append_child("allowedValueList");
        for (const auto* value : variable.allowedValues)
        {
            AddText(values, "allowedValue", value);
        }
    }
}

std::string Scpd(const std::vector<Action>& actions, const std::vector<StateVariable>& variables)
{
    pugi::xml_document document;
    auto root = AddRoot(document, "scpd", "urn:schemas-upnp-org:service-1-0");
    auto actionList = root.append_child("actionList");
    for (const auto& action : actions)
    {
        AddAction(actionList, action);
    }
    auto table = root.append_child("serviceStateTable");
    for (const auto& variable : variables)
    {
        AddStateVariable(table, variable);
    }
    return Save(document);
}

void AddService(pugi::xml_node list, std::string_view type, const char* id, std::string_view scpd,
    std::string_view control, const char* events)
{
    auto service = list.append_child("service");
    AddText(service, "serviceType", type);
    AddText(service, "serviceId", id);
    AddText(service, "SCPDURL", scpd);
    AddText(service, "controlURL", control);
    // Required, though eventing isn't offered: subscriptions get a 404.
    AddText(service, "eventSubURL", events);
}

}  // namespace

std::string DlnaServerDescription::Device(const DlnaServerIdentity& identity)
{
    pugi::xml_document document;
    auto root = AddRoot(document, "root", "urn:schemas-upnp-org:device-1-0");
    root.append_attribute("xmlns:dlna") = "urn:schemas-dlna-org:device-1-0";

    auto device = root.append_child("device");
    AddText(device, "deviceType", kDeviceType);
    auto dlnaDoc = device.append_child("dlna:X_DLNADOC");
    dlnaDoc.text().set("DMS-1.50");
    AddText(device, "friendlyName", identity.name);
    AddText(device, "manufacturer", "Mango");
    AddText(device, "modelName", "Mango");
    AddText(device, "modelNumber", "1.0");
    AddText(device, "UDN", identity.Udn());

    auto services = device.append_child("serviceList");
    AddService(services, kContentDirectoryType, "urn:upnp-org:serviceId:ContentDirectory", kContentDirectoryPath,
        kContentDirectoryControl, "/dlna/event/ContentDirectory");
    AddService(services, kConnectionManagerType, "urn:upnp-org:serviceId:ConnectionManager", kConnectionManagerPath,
        kConnectionManagerControl, "/dlna/event/ConnectionManager");
    return Save(document);
}

std::string DlnaServerDescription::ContentDirectory()
{
    return Scpd(
        {
            {"GetSearchCapabilities", {{"SearchCaps", true, "SearchCapabilities"}}},
            {"GetSortCapabilities", {{"SortCaps", true, "SortCapabilities"}}},
            {"GetSystemUpdateID", {{"Id", true, "SystemUpdateID"}}},
            {"Browse",
                {{"ObjectID", false, "A_ARG_TYPE_ObjectID"}, {"BrowseFlag", false, "A_ARG_TYPE_BrowseFlag"},
                    {"Filter", false, "A_ARG_TYPE_Filter"}, {"StartingIndex", false, "A_ARG_TYPE_Index"},
                    {"RequestedCount", false, "A_ARG_TYPE_Count"}, {"SortCriteria", false, "A_ARG_TYPE_SortCriteria"},
                    {"Result", true, "A_ARG_TYPE_Result"}, {"NumberReturned", true, "A_ARG_TYPE_Count"},
                    {"TotalMatches", true, "A_ARG_TYPE_Count"}, {"UpdateID", true, "A_ARG_TYPE_UpdateID"}}},
        },
        {
            {"SearchCapabilities", "string"},
            {"SortCapabilities", "string"},
            {"SystemUpdateID", "ui4", {}, true},
            {"A_ARG_TYPE_ObjectID", "string"},
            {"A_ARG_TYPE_BrowseFlag", "string", {"BrowseMetadata", "BrowseDirectChildren"}},
            {"A_ARG_TYPE_Filter", "string"},
            {"A_ARG_TYPE_Index", "ui4"},
            {"A_ARG_TYPE_Count", "ui4"},
            {"A_ARG_TYPE_SortCriteria", "string"},
            {"A_ARG_TYPE_Result", "string"},
            {"A_ARG_TYPE_UpdateID", "ui4"},
        });
}

std::string DlnaServerDescription::ConnectionManager()
{
    return Scpd(
        {
            {"GetProtocolInfo", {{"Source", true, "SourceProtocolInfo"}, {"Sink", true, "SinkProtocolInfo"}}},
            {"GetCurrentConnectionIDs", {{"ConnectionIDs", true, "CurrentConnectionIDs"}}},
            {"GetCurrentConnectionInfo",
                {{"ConnectionID", false, "A_ARG_TYPE_ConnectionID"}, {"RcsID", true, "A_ARG_TYPE_RcsID"},
                    {"AVTransportID", true, "A_ARG_TYPE_AVTransportID"},
                    {"ProtocolInfo", true, "A_ARG_TYPE_ProtocolInfo"},
                    {"PeerConnectionManager", true, "A_ARG_TYPE_ConnectionManager"},
                    {"PeerConnectionID", true, "A_ARG_TYPE_ConnectionID"},
                    {"Direction", true, "A_ARG_TYPE_Direction"},
                    {"Status", true, "A_ARG_TYPE_ConnectionStatus"}}},
        },
        {
            {"SourceProtocolInfo", "string", {}, true},
            {"SinkProtocolInfo", "string", {}, true},
            {"CurrentConnectionIDs", "string", {}, true},
            {"A_ARG_TYPE_ConnectionStatus", "string", {"OK", "ContentFormatMismatch", "InsufficientBandwidth",
                                                         "UnreliableChannel", "Unknown"}},
            {"A_ARG_TYPE_ConnectionManager", "string"},
            {"A_ARG_TYPE_Direction", "string", {"Input", "Output"}},
            {"A_ARG_TYPE_ProtocolInfo", "string"},
            {"A_ARG_TYPE_ConnectionID", "i4"},
            {"A_ARG_TYPE_AVTransportID", "i4"},
            {"A_ARG_TYPE_RcsID", "i4"},
        });
}

}  // namespace mango
