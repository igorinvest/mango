#include "DlnaUrl.hpp"

#include <cctype>

namespace mango
{

namespace
{

constexpr std::string_view kScheme = "http://";

bool StartsWithScheme(std::string_view url)
{
    if (url.size() < kScheme.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < kScheme.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(url[i])) != kScheme[i])
        {
            return false;
        }
    }
    return true;
}

// "host:port" without the port.
std::string HostOf(std::string_view authority)
{
    const auto colon = authority.rfind(':');
    return std::string(colon == std::string_view::npos ? authority : authority.substr(0, colon));
}

// The base's path up to and including its last '/'.
std::string Directory(const std::string& path)
{
    const auto slash = path.rfind('/', path.find('?'));
    return slash == std::string::npos ? "/" : path.substr(0, slash + 1);
}

}  // namespace

std::optional<DlnaUrlParts> DlnaUrl::Split(std::string_view url)
{
    if (!StartsWithScheme(url))
    {
        return std::nullopt;
    }

    const auto rest = url.substr(kScheme.size());
    const auto slash = rest.find('/');
    const auto authority = rest.substr(0, slash);
    if (authority.empty())
    {
        return std::nullopt;
    }

    return DlnaUrlParts{
        .origin = std::string(kScheme) + std::string(authority),
        .host = HostOf(authority),
        .path = slash == std::string_view::npos ? "/" : std::string(rest.substr(slash)),
    };
}

std::string DlnaUrl::Resolve(std::string_view base, std::string_view url)
{
    if (StartsWithScheme(url))
    {
        return std::string(url);
    }

    const auto parts = Split(base);
    if (!parts)
    {
        return {};
    }
    if (url.starts_with('/'))
    {
        return parts->origin + std::string(url);
    }
    return parts->origin + Directory(parts->path) + std::string(url);
}

}  // namespace mango
