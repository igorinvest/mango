#pragma once

#include <chrono>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace mango
{

// One SOAP action's outcome.
struct DlnaSoapResult
{
    enum class Status
    {
        Ok,
        // The device answered with a UPnP error (errorCode).
        Fault,
        // No answer, or not SOAP.
        Unreachable,
    };

    Status status = Status::Unreachable;

    // The response's out arguments by name ("TransportState", "RelTime").
    std::map<std::string, std::string> values;
    int errorCode = 0;

    [[nodiscard]] bool Ok() const { return status == Status::Ok; }
    [[nodiscard]] std::string Value(const std::string& name) const;
};

// UPnP control: an action posted as a SOAP envelope to a service's control
// URL (UPnP Device Architecture 1.1, section 3).
class DlnaSoap
{
   public:
    using Arguments = std::vector<std::pair<std::string, std::string>>;

    static constexpr auto kTimeout = std::chrono::seconds(5);

    // Blocking. Arguments in the order the service defines them.
    [[nodiscard]] static DlnaSoapResult Call(const std::string& controlUrl, const std::string& serviceType,
        const std::string& action, const Arguments& arguments);

    // The request body (values escaped).
    [[nodiscard]] static std::string Envelope(
        const std::string& serviceType, const std::string& action, const Arguments& arguments);

    // A response body: the action's out arguments, or the fault's errorCode.
    [[nodiscard]] static DlnaSoapResult ParseResponse(const std::string& body, bool httpOk);

    // The server side. A request's arguments (values), Ok when it's SOAP.
    [[nodiscard]] static DlnaSoapResult ParseRequest(const std::string& body);
    // "Browse" from a SOAPACTION header ("\"urn:...:ContentDirectory:1#Browse\"").
    [[nodiscard]] static std::string ActionName(const std::string& soapActionHeader);
    // A UPnP error answer (sent with HTTP 500): 401 invalid action, 402
    // invalid args, 701 no such object.
    [[nodiscard]] static std::string Fault(int errorCode, const std::string& description);
};

}  // namespace mango
