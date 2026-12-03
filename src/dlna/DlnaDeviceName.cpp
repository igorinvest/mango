#include "DlnaDeviceName.hpp"

#include <string_view>

namespace mango
{

namespace
{

constexpr std::string_view kSpaces = " \t";
// Left before or after the address once it's gone: "TV - ", "TV: ".
constexpr std::string_view kEdges = " \t-:|@,";

std::string Trim(const std::string& text, std::string_view characters)
{
    const auto first = text.find_first_not_of(characters);
    if (first == std::string::npos)
    {
        return {};
    }
    const auto last = text.find_last_not_of(characters);
    return text.substr(first, last - first + 1);
}

// "TV ()" or "TV []" once the address inside is gone.
void RemoveEmptyBrackets(std::string& text)
{
    for (const std::string_view pair : {"()", "[]", "<>", "{}"})
    {
        for (auto at = text.find(pair); at != std::string::npos; at = text.find(pair))
        {
            text.erase(at, pair.size());
        }
    }
}

bool IsAddressCharacter(char c) { return (c >= '0' && c <= '9') || c == '.'; }

// The address as a whole: not "192.168.0.14" inside "192.168.0.140".
std::size_t FindAddress(const std::string& text, const std::string& address)
{
    for (auto at = text.find(address); at != std::string::npos; at = text.find(address, at + 1))
    {
        const auto end = at + address.size();
        const bool startsAlone = at == 0 || !IsAddressCharacter(text[at - 1]);
        const bool endsAlone = end == text.size() || !IsAddressCharacter(text[end]);
        if (startsAlone && endsAlone)
        {
            return at;
        }
    }
    return std::string::npos;
}

void CollapseSpaces(std::string& text)
{
    for (auto at = text.find("  "); at != std::string::npos; at = text.find("  "))
    {
        text.erase(at, 1);
    }
}

}  // namespace

std::string DlnaDeviceName(const std::string& friendlyName, const std::string& ipAddress)
{
    const auto at = ipAddress.empty() ? std::string::npos : FindAddress(friendlyName, ipAddress);
    if (at == std::string::npos)
    {
        return friendlyName;
    }

    auto name = friendlyName;
    name.erase(at, ipAddress.size());
    RemoveEmptyBrackets(name);
    CollapseSpaces(name);
    name = Trim(name, kEdges);
    return Trim(name, kSpaces).empty() ? friendlyName : name;
}

}  // namespace mango
