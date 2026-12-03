#include "DlnaSoap.hpp"

#include <httplib.h>

#include <pugixml.hpp>
#include <sstream>
#include <string_view>

#include "DlnaUrl.hpp"
#include "log/Log.hpp"

namespace mango
{

namespace
{

constexpr const char* kEnvelopeNs = "http://schemas.xmlsoap.org/soap/envelope/";
constexpr const char* kEncodingStyle = "http://schemas.xmlsoap.org/soap/encoding/";

std::string_view LocalName(const pugi::xml_node& node)
{
    const std::string_view name = node.name();
    const auto colon = name.find(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

// The first element named name (any prefix) under node, depth first.
pugi::xml_node Find(const pugi::xml_node& node, std::string_view name)
{
    for (const auto& child : node.children())
    {
        if (child.type() != pugi::node_element)
        {
            continue;
        }
        if (LocalName(child) == name)
        {
            return child;
        }
        if (const auto found = Find(child, name))
        {
            return found;
        }
    }
    return {};
}

}  // namespace

std::string DlnaSoapResult::Value(const std::string& name) const
{
    const auto it = values.find(name);
    return it == values.end() ? std::string() : it->second;
}

std::string DlnaSoap::Envelope(const std::string& serviceType, const std::string& action, const Arguments& arguments)
{
    pugi::xml_document document;
    auto declaration = document.append_child(pugi::node_declaration);
    declaration.append_attribute("version") = "1.0";
    declaration.append_attribute("encoding") = "utf-8";

    auto envelope = document.append_child("s:Envelope");
    envelope.append_attribute("xmlns:s") = kEnvelopeNs;
    envelope.append_attribute("s:encodingStyle") = kEncodingStyle;
    auto call = envelope.append_child("s:Body").append_child(("u:" + action).c_str());
    call.append_attribute("xmlns:u") = serviceType.c_str();
    for (const auto& [name, value] : arguments)
    {
        call.append_child(name.c_str()).text().set(value.c_str());
    }

    std::ostringstream body;
    document.save(body, "", pugi::format_raw);
    return body.str();
}

DlnaSoapResult DlnaSoap::ParseResponse(const std::string& body, bool httpOk)
{
    DlnaSoapResult result;
    pugi::xml_document document;
    if (!document.load_string(body.c_str()))
    {
        return result;
    }

    const auto soapBody = Find(document, "Body");
    if (const auto fault = Find(soapBody, "Fault"))
    {
        result.status = DlnaSoapResult::Status::Fault;
        result.errorCode = Find(fault, "errorCode").text().as_int();
        return result;
    }
    if (!httpOk || !soapBody)
    {
        return result;
    }

    result.status = DlnaSoapResult::Status::Ok;
    if (const auto response = soapBody.first_child())
    {
        for (const auto& value : response.children())
        {
            if (value.type() == pugi::node_element)
            {
                result.values[std::string(LocalName(value))] = value.text().as_string();
            }
        }
    }
    return result;
}

DlnaSoapResult DlnaSoap::ParseRequest(const std::string& body) { return ParseResponse(body, true); }

std::string DlnaSoap::ActionName(const std::string& soapActionHeader)
{
    const auto hash = soapActionHeader.rfind('#');
    if (hash == std::string::npos)
    {
        return {};
    }
    auto name = soapActionHeader.substr(hash + 1);
    if (!name.empty() && name.back() == '"')
    {
        name.pop_back();
    }
    return name;
}

std::string DlnaSoap::Fault(int errorCode, const std::string& description)
{
    pugi::xml_document document;
    auto envelope = document.append_child("s:Envelope");
    envelope.append_attribute("xmlns:s") = kEnvelopeNs;
    envelope.append_attribute("s:encodingStyle") = kEncodingStyle;
    auto fault = envelope.append_child("s:Body").append_child("s:Fault");
    fault.append_child("faultcode").text().set("s:Client");
    fault.append_child("faultstring").text().set("UPnPError");
    auto error = fault.append_child("detail").append_child("UPnPError");
    error.append_attribute("xmlns") = "urn:schemas-upnp-org:control-1-0";
    error.append_child("errorCode").text().set(errorCode);
    error.append_child("errorDescription").text().set(description.c_str());

    std::ostringstream body;
    document.save(body, "", pugi::format_raw);
    return body.str();
}

DlnaSoapResult DlnaSoap::Call(const std::string& controlUrl, const std::string& serviceType,
    const std::string& action, const Arguments& arguments)
{
    const auto parts = DlnaUrl::Split(controlUrl);
    if (!parts)
    {
        return {};
    }

    httplib::Client client(parts->origin);
    client.set_connection_timeout(kTimeout);
    client.set_read_timeout(kTimeout);
    const httplib::Headers headers{{"SOAPACTION", "\"" + serviceType + "#" + action + "\""}};
    const auto response = client.Post(
        parts->path, headers, Envelope(serviceType, action, arguments), "text/xml; charset=\"utf-8\"");
    if (!response)
    {
        Log::Debug(LogCategory::Cast, "DLNA {}: no answer from {}", action, controlUrl);
        return {};
    }

    auto result = ParseResponse(response->body, response->status == 200);
    if (!result.Ok())
    {
        Log::Debug(LogCategory::Cast, "DLNA {}: HTTP {}, UPnP error {}", action, response->status, result.errorCode);
    }
    return result;
}

}  // namespace mango
