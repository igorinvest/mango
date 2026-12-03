#include "DlnaConnectionManager.hpp"

#include "../DlnaProtocol.hpp"
#include "DlnaServerDescription.hpp"

namespace mango
{

namespace
{

DlnaControlReply Reply(const std::string& action, const DlnaSoap::Arguments& values)
{
    return {.status = 200,
        .body = DlnaSoap::Envelope(
            std::string(DlnaServerDescription::kConnectionManagerType), action + "Response", values)};
}

}  // namespace

DlnaControlReply DlnaConnectionManager::Handle(const std::string& action, const DlnaSoapResult& request)
{
    if (action == "GetProtocolInfo")
    {
        return Reply(action, {{"Source", DlnaProtocol::ProtocolInfo()}, {"Sink", ""}});
    }
    if (action == "GetCurrentConnectionIDs")
    {
        return Reply(action, {{"ConnectionIDs", "0"}});
    }
    if (action == "GetCurrentConnectionInfo")
    {
        if (request.Value("ConnectionID") != "0")
        {
            return {.status = 500, .body = DlnaSoap::Fault(706, "Invalid connection reference")};
        }
        return Reply(action, {{"RcsID", "-1"}, {"AVTransportID", "-1"}, {"ProtocolInfo", ""},
                                 {"PeerConnectionManager", ""}, {"PeerConnectionID", "-1"}, {"Direction", "Output"},
                                 {"Status", "OK"}});
    }
    return {.status = 500, .body = DlnaSoap::Fault(401, "Invalid Action")};
}

}  // namespace mango
