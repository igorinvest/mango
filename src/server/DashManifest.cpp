#include "DashManifest.hpp"

#include <format>
#include <string_view>

namespace DashManifest
{

namespace
{

constexpr std::string_view kDynamicType = R"(type="dynamic")";
constexpr std::string_view kDurationAttribute = "mediaPresentationDuration=";

}  // namespace

std::string WithKnownDuration(std::string manifest, std::int64_t seconds)
{
    const auto type = manifest.find(kDynamicType);
    if (seconds <= 0 || type == std::string::npos || manifest.find(kDurationAttribute) != std::string::npos)
    {
        return manifest;
    }
    manifest.insert(type + kDynamicType.size(), std::format(R"( mediaPresentationDuration="PT{}S")", seconds));
    return manifest;
}

}  // namespace DashManifest
