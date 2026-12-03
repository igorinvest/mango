#include "DlnaServerIdentity.hpp"

#include "configuration/Settings.hpp"
#include "pipeline/StreamId.hpp"
#include "platform/HostName.hpp"

namespace mango
{

namespace
{

constexpr auto kUuidKey = "dlnaServerUuid";

}  // namespace

std::string DlnaServerIdentity::UuidFromHex(const std::string& hex)
{
    auto digits = hex;
    digits[12] = '4';
    digits[16] = "89ab"[digits[16] % 4];
    return digits.substr(0, 8) + "-" + digits.substr(8, 4) + "-" + digits.substr(12, 4) + "-" + digits.substr(16, 4) +
           "-" + digits.substr(20, 12);
}

DlnaServerIdentity DlnaServerIdentity::Load()
{
    auto uuid = Settings::GetStringSetting(kUuidKey).value_or("");
    if (uuid.size() != 36)
    {
        // StreamId's 128 random bits make a fine UUID.
        uuid = UuidFromHex(StreamId::Generate());
        Settings::SetStringSetting(kUuidKey, uuid);
    }
    return {.uuid = std::move(uuid), .name = "Mango on " + HostName()};
}

}  // namespace mango
