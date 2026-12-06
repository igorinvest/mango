#include "OsVersion.hpp"

#include <TargetConditionals.h>
#include <sys/sysctl.h>

#include "KernelVersion.hpp"

namespace
{

std::string ProductVersion()
{
    char version[64] = {};
    size_t size = sizeof(version);
    if (sysctlbyname("kern.osproductversion", version, &size, nullptr, 0) != 0)
    {
        return {};
    }
    return version;
}

constexpr const char* ProductName()
{
#if TARGET_OS_TV
    return "tvOS";
#elif TARGET_OS_IOS
    return "iOS";
#else
    return "macOS";
#endif
}

}  // namespace

std::string OsVersion()
{
    if (const auto version = ProductVersion(); !version.empty())
    {
        return std::string(ProductName()) + " " + version;
    }
    return KernelVersion();
}
