#pragma once

#include <string>

namespace mango
{

// Who the DLNA media server says it is.
struct DlnaServerIdentity
{
    // "4f1c...-...": made once and kept in settings.json as
    // "dlnaServerUuid", so TVs see the same server after a restart.
    std::string uuid;

    // "Mango on <computer name>".
    std::string name;

    // "uuid:<uuid>", the UDN.
    [[nodiscard]] std::string Udn() const { return "uuid:" + uuid; }

    [[nodiscard]] static DlnaServerIdentity Load();

    // 32 hex digits as a version 4 UUID: 8-4-4-4-12.
    [[nodiscard]] static std::string UuidFromHex(const std::string& hex);
};

}  // namespace mango
