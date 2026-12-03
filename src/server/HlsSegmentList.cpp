#include "HlsSegmentList.hpp"

#include "../file/DecimalText.hpp"
#include "RequestGuard.hpp"

namespace
{

std::string_view Trim(std::string_view text)
{
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos)
    {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

// "#EXTINF:4.004000," -> 4.004
std::optional<double> ExtinfDuration(std::string_view line)
{
    constexpr std::string_view prefix = "#EXTINF:";
    if (!line.starts_with(prefix))
    {
        return std::nullopt;
    }
    line.remove_prefix(prefix.size());
    return DecimalText::Parse(line.substr(0, line.find(',')));
}

}  // namespace

std::optional<std::size_t> HlsSegmentList::SegmentAt(double seconds) const
{
    for (std::size_t i = 0; i < segments.size(); ++i)
    {
        if (seconds < segments[i].startSeconds + segments[i].durationSeconds)
        {
            return i;
        }
    }
    return std::nullopt;
}

HlsSegmentList HlsSegmentList::Parse(std::string_view playlist)
{
    HlsSegmentList list;
    std::optional<double> pendingDuration;
    double start = 0.0;

    std::size_t pos = 0;
    while (pos < playlist.size())
    {
        const auto end = playlist.find('\n', pos);
        const auto line = Trim(playlist.substr(pos, end == std::string_view::npos ? std::string_view::npos : end - pos));
        pos = end == std::string_view::npos ? playlist.size() : end + 1;

        if (line == "#EXT-X-ENDLIST")
        {
            list.ended = true;
        }
        else if (const auto duration = ExtinfDuration(line))
        {
            pendingDuration = duration;
        }
        else if (!line.empty() && !line.starts_with('#') && pendingDuration)
        {
            if (RequestGuard::IsSafePathSegment(line))
            {
                list.segments.push_back({std::string(line), start, *pendingDuration});
            }
            start += *pendingDuration;
            pendingDuration.reset();
        }
    }
    return list;
}
