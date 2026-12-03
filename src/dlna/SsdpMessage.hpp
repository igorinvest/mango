#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace mango
{

// One SSDP message (UPnP Device Architecture 1.1, section 1): an HTTP-style
// start line and headers over UDP, no body. Discovery reads search
// replies; the media server (browse mode) will also read M-SEARCH and send
// NOTIFY with the same parser and builders.
struct SsdpMessage
{
    // "HTTP/1.1 200 OK", "M-SEARCH * HTTP/1.1", "NOTIFY * HTTP/1.1".
    std::string startLine;

    // Keyed in lower case: header names are case-insensitive, and TVs
    // send "Location", "LOCATION" and "location" alike.
    std::map<std::string, std::string> headers;

    // The header's value, "" when it's missing. name in lower case.
    [[nodiscard]] std::string Header(const std::string& name) const;

    [[nodiscard]] bool IsSearchReply() const;
    [[nodiscard]] bool IsSearch() const;

    // nullopt when text has no start line.
    [[nodiscard]] static std::optional<SsdpMessage> Parse(std::string_view text);

    // A multicast search for searchTarget ("urn:...:MediaRenderer:1").
    // Devices answer within mxSeconds.
    [[nodiscard]] static std::string Search(std::string_view searchTarget, int mxSeconds);

    // What the media server announces: one notification type (NT, or ST in
    // a search reply) and its unique service name (USN).
    struct Advertisement
    {
        std::string type;
        std::string usn;
    };

    // NOTIFY ssdp:alive.
    [[nodiscard]] static std::string Alive(const Advertisement& ad, const std::string& location, int maxAgeSeconds);
    // NOTIFY ssdp:byebye.
    [[nodiscard]] static std::string ByeBye(const Advertisement& ad);
    // The unicast answer to an M-SEARCH.
    [[nodiscard]] static std::string SearchReply(
        const Advertisement& ad, const std::string& location, int maxAgeSeconds);

    // "<OS>/<version> UPnP/1.0 Mango/1.0", the SERVER header.
    [[nodiscard]] static std::string ServerHeader();
};

}  // namespace mango
