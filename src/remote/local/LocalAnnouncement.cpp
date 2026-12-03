#include "LocalAnnouncement.hpp"

#include <charconv>

namespace mango::remote
{

namespace
{

constexpr std::size_t kDeviceIdLength = 64;
constexpr std::size_t kInstanceIdLength = 16;
// DNS-SD keeps each TXT string under 255 bytes, key included.
constexpr std::size_t kMaxNameBytes = 200;

int ParseInt(const std::string& text)
{
    int value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

std::string Get(const std::map<std::string, std::string>& txt, const std::string& key)
{
    const auto found = txt.find(key);
    return found != txt.end() ? found->second : std::string();
}

}  // namespace

std::map<std::string, std::string> LocalAnnouncement::Txt() const
{
    std::map<std::string, std::string> txt{
        {"id", deviceId}, {"v", std::to_string(version)}, {"role", role}, {"kind", kind}};
    if (!name.empty())
    {
        txt["name"] = name.substr(0, kMaxNameBytes);
    }
    if (pairingOpen)
    {
        txt["pair"] = "1";
    }
    return txt;
}

std::optional<LocalAnnouncement> LocalAnnouncement::FromTxt(
    const std::map<std::string, std::string>& txt, std::uint16_t port)
{
    LocalAnnouncement announced;
    announced.deviceId = Get(txt, "id");
    if (announced.deviceId.size() != kDeviceIdLength || port == 0)
    {
        return std::nullopt;
    }
    announced.version = ParseInt(Get(txt, "v"));
    announced.role = Get(txt, "role");
    announced.kind = Get(txt, "kind");
    announced.name = Get(txt, "name");
    announced.pairingOpen = Get(txt, "pair") == "1";
    announced.port = port;
    return announced;
}

std::string LocalAnnouncement::InstanceName() const { return "mango-" + deviceId.substr(0, kInstanceIdLength); }

}  // namespace mango::remote
