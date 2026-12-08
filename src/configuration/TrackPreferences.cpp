#include "TrackPreferences.hpp"

#include <ranges>

#include "common/Lookup.hpp"

std::vector<std::string> ParseLanguageList(std::string_view commaSeparated)
{
    std::vector<std::string> codes;
    for (const auto part : std::views::split(commaSeparated, ','))
    {
        if (!part.empty())
        {
            codes.emplace_back(part.begin(), part.end());
        }
    }
    return codes;
}

namespace SubtitleModes
{

std::string_view ToString(SubtitleMode mode)
{
    switch (mode)
    {
        case SubtitleMode::off: return "off";
        case SubtitleMode::foreignAudioOnly: return "foreignAudioOnly";
        case SubtitleMode::always: return "always";
        case SubtitleMode::forcedOnly: return "forcedOnly";
    }
    return "foreignAudioOnly";
}

std::optional<SubtitleMode> Parse(std::string_view name)
{
    // "foreign" and "forced" are short forms.
    static constexpr NameTable<SubtitleMode, 6> kModes{{
        {"off", SubtitleMode::off},
        {"foreignAudioOnly", SubtitleMode::foreignAudioOnly},
        {"foreign", SubtitleMode::foreignAudioOnly},
        {"always", SubtitleMode::always},
        {"forcedOnly", SubtitleMode::forcedOnly},
        {"forced", SubtitleMode::forcedOnly},
    }};
    return Lookup(kModes, name);
}

}  // namespace SubtitleModes
