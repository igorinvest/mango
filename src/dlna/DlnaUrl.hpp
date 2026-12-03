#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace mango
{

// An http URL split the way httplib::Client takes it: "http://host:port"
// and the path with its query.
struct DlnaUrlParts
{
    std::string origin;
    std::string host;
    std::string path;
};

// The URLs UPnP devices hand out: absolute ("http://10.0.0.5:1400/x"),
// host-relative ("/x") or relative to the description ("x").
class DlnaUrl
{
   public:
    // nullopt for anything but http://.
    [[nodiscard]] static std::optional<DlnaUrlParts> Split(std::string_view url);

    // url against base (the description's URLBase, else its LOCATION).
    // Empty when neither gives an http URL.
    [[nodiscard]] static std::string Resolve(std::string_view base, std::string_view url);
};

}  // namespace mango
