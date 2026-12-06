#include "SsdpMessage.hpp"

#include <algorithm>
#include <cctype>
#include <format>

#include "SsdpSocket.hpp"
#include "platform/Platform.hpp"

namespace mango
{

namespace
{

std::string Lowercase(std::string_view text)
{
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower;
}

std::string_view Trim(std::string_view text)
{
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos)
    {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

// The next line of text from pos, without its "\r\n" or "\n".
std::string_view NextLine(std::string_view text, std::size_t& pos)
{
    const auto end = text.find('\n', pos);
    const auto line = text.substr(pos, end == std::string_view::npos ? std::string_view::npos : end - pos);
    pos = end == std::string_view::npos ? text.size() : end + 1;
    return Trim(line);
}

void AddHeader(SsdpMessage& message, std::string_view line)
{
    const auto colon = line.find(':');
    if (colon == std::string_view::npos || colon == 0)
    {
        return;
    }
    message.headers[Lowercase(Trim(line.substr(0, colon)))] = std::string(Trim(line.substr(colon + 1)));
}

}  // namespace

std::string SsdpMessage::Header(const std::string& name) const
{
    const auto it = headers.find(name);
    return it == headers.end() ? std::string() : it->second;
}

bool SsdpMessage::IsSearch() const
{
    return startLine.starts_with("M-SEARCH ") && Header("man").find("ssdp:discover") != std::string::npos;
}

bool SsdpMessage::IsSearchReply() const { return startLine.starts_with("HTTP/1.") && startLine.find(" 200") != std::string::npos; }

std::optional<SsdpMessage> SsdpMessage::Parse(std::string_view text)
{
    std::size_t pos = 0;
    SsdpMessage message;
    message.startLine = std::string(NextLine(text, pos));
    if (message.startLine.empty())
    {
        return std::nullopt;
    }

    while (pos < text.size())
    {
        const auto line = NextLine(text, pos);
        if (line.empty())
        {
            break;
        }
        AddHeader(message, line);
    }
    return message;
}

std::string SsdpMessage::Search(std::string_view searchTarget, int mxSeconds)
{
    return std::format("M-SEARCH * HTTP/1.1\r\n"
                       "HOST: {}:{}\r\n"
                       "MAN: \"ssdp:discover\"\r\n"
                       "MX: {}\r\n"
                       "ST: {}\r\n"
                       "USER-AGENT: Mango/1.0 UPnP/1.1\r\n"
                       "\r\n",
        SsdpSocket::kGroupAddress, SsdpSocket::kPort, mxSeconds, searchTarget);
}

std::string SsdpMessage::ServerHeader()
{
    std::string_view os = "Linux/6";
    switch (ThisPlatform())
    {
        case Platform::Windows: os = "Windows/10"; break;
        case Platform::Mac:
        case Platform::Iphone:
        case Platform::AppleTv: os = "macOS/15"; break;
        case Platform::Linux: break;
    }
    return std::format("{} UPnP/1.0 Mango/1.0", os);
}

std::string SsdpMessage::Alive(const Advertisement& ad, const std::string& location, int maxAgeSeconds)
{
    return std::format("NOTIFY * HTTP/1.1\r\n"
                       "HOST: {}:{}\r\n"
                       "CACHE-CONTROL: max-age={}\r\n"
                       "LOCATION: {}\r\n"
                       "NT: {}\r\n"
                       "NTS: ssdp:alive\r\n"
                       "SERVER: {}\r\n"
                       "USN: {}\r\n"
                       "\r\n",
        SsdpSocket::kGroupAddress, SsdpSocket::kPort, maxAgeSeconds, location, ad.type, ServerHeader(), ad.usn);
}

std::string SsdpMessage::ByeBye(const Advertisement& ad)
{
    return std::format("NOTIFY * HTTP/1.1\r\n"
                       "HOST: {}:{}\r\n"
                       "NT: {}\r\n"
                       "NTS: ssdp:byebye\r\n"
                       "USN: {}\r\n"
                       "\r\n",
        SsdpSocket::kGroupAddress, SsdpSocket::kPort, ad.type, ad.usn);
}

std::string SsdpMessage::SearchReply(const Advertisement& ad, const std::string& location, int maxAgeSeconds)
{
    return std::format("HTTP/1.1 200 OK\r\n"
                       "CACHE-CONTROL: max-age={}\r\n"
                       "EXT:\r\n"
                       "LOCATION: {}\r\n"
                       "SERVER: {}\r\n"
                       "ST: {}\r\n"
                       "USN: {}\r\n"
                       "\r\n",
        maxAgeSeconds, location, ServerHeader(), ad.type, ad.usn);
}

}  // namespace mango
