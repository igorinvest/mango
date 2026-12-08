#include "StreamSegments.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <sstream>

#include <pugixml.hpp>

#include "../../file/DecimalText.hpp"

namespace StreamSegmentReader
{

namespace
{

constexpr std::string_view kExtInf = "#EXTINF:";
constexpr std::string_view kMap = "#EXT-X-MAP:URI=\"";

std::string_view Trim(std::string_view line)
{
    while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
    {
        line.remove_suffix(1);
    }
    return line;
}

// #EXTINF:2.000000, → 2.
std::optional<double> ExtInfDuration(std::string_view line)
{
    line.remove_prefix(kExtInf.size());
    return DecimalText::Parse(line.substr(0, line.find(',')));
}

// #EXT-X-MAP:URI="init.mp4" → init.mp4.
std::string MapUri(std::string_view line)
{
    line.remove_prefix(kMap.size());
    return std::string(line.substr(0, line.find('"')));
}

std::uint64_t Attribute(const pugi::xml_node& node, const char* name, std::uint64_t fallback)
{
    return node.attribute(name).empty() ? fallback : node.attribute(name).as_ullong();
}

pugi::xml_node AudioRepresentation(const pugi::xml_node& period)
{
    for (const auto& set : period.children("AdaptationSet"))
    {
        const std::string_view type = set.attribute("contentType").as_string();
        const std::string_view mime = set.attribute("mimeType").as_string();
        if (type == "audio" || mime.starts_with("audio/"))
        {
            return set.child("Representation");
        }
    }
    return {};
}

// $RepresentationID$, $Number$ and $Number%03d$ in a SegmentTemplate name.
std::string FillTemplate(std::string text, const std::string& representationId, std::uint64_t number)
{
    for (std::size_t at = text.find('$'); at != std::string::npos; at = text.find('$', at))
    {
        const auto close = text.find('$', at + 1);
        if (close == std::string::npos)
        {
            break;
        }
        const auto name = std::string_view(text).substr(at + 1, close - at - 1);
        std::string value;
        if (name == "RepresentationID")
        {
            value = representationId;
        }
        else if (name.starts_with("Number"))
        {
            const auto width = name.starts_with("Number%0") ? DecimalText::Parse(name.substr(8, name.size() - 9)) : 0.0;
            value = std::format("{:0{}}", number, static_cast<int>(width.value_or(0.0)));
        }
        text.replace(at, close - at + 1, value);
        at += value.size();
    }
    return text;
}

}  // namespace

std::optional<StreamSegments> ReadHls(std::string_view playlist)
{
    StreamSegments result;
    std::optional<double> pending;
    double time = 0.0;
    std::istringstream lines{std::string(playlist)};
    for (std::string raw; std::getline(lines, raw);)
    {
        const auto line = Trim(raw);
        if (line.starts_with(kMap))
        {
            result.initFile = MapUri(line);
        }
        else if (line.starts_with(kExtInf))
        {
            pending = ExtInfDuration(line);
        }
        else if (!line.empty() && !line.starts_with('#') && pending)
        {
            result.segments.push_back({.file = std::string(line), .startSeconds = time, .durationSeconds = *pending});
            time += *pending;
            pending.reset();
        }
    }
    if (result.segments.empty())
    {
        return std::nullopt;
    }
    return result;
}

std::optional<StreamSegments> ReadDash(std::string_view manifest)
{
    pugi::xml_document document;
    if (!document.load_buffer(manifest.data(), manifest.size()))
    {
        return std::nullopt;
    }
    const auto representation = AudioRepresentation(document.child("MPD").child("Period"));
    const auto segmentTemplate = representation.child("SegmentTemplate");
    const auto timescale = static_cast<double>(Attribute(segmentTemplate, "timescale", 1));
    if (!segmentTemplate || timescale <= 0.0)
    {
        return std::nullopt;
    }

    const std::string id = representation.attribute("id").as_string();
    const std::string media = segmentTemplate.attribute("media").as_string();
    StreamSegments result{.initFile = FillTemplate(segmentTemplate.attribute("initialization").as_string(), id, 0),
        .segments = {}};
    auto number = Attribute(segmentTemplate, "startNumber", 1);
    std::uint64_t time = 0;
    for (const auto& entry : segmentTemplate.child("SegmentTimeline").children("S"))
    {
        time = Attribute(entry, "t", time);
        const auto duration = Attribute(entry, "d", 0);
        for (std::uint64_t repeat = 0; repeat <= Attribute(entry, "r", 0); ++repeat)
        {
            result.segments.push_back({.file = FillTemplate(media, id, number++),
                .startSeconds = static_cast<double>(time) / timescale,
                .durationSeconds = static_cast<double>(duration) / timescale});
            time += duration;
        }
    }
    if (result.segments.empty())
    {
        return std::nullopt;
    }
    return result;
}

StreamSegments Window(const StreamSegments& all, double fromSeconds, double toSeconds)
{
    StreamSegments window{.initFile = all.initFile, .segments = {}};
    for (const auto& segment : all.segments)
    {
        if (segment.EndSeconds() > fromSeconds && segment.startSeconds < toSeconds)
        {
            window.segments.push_back(segment);
        }
    }
    return window;
}

std::string WindowPlaylist(const StreamSegments& window)
{
    double longest = 1.0;
    for (const auto& segment : window.segments)
    {
        longest = std::max(longest, segment.durationSeconds);
    }

    auto text = std::format("#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:{}\n#EXT-X-PLAYLIST-TYPE:VOD\n",
        static_cast<int>(std::ceil(longest)));
    if (!window.initFile.empty())
    {
        text += std::format("#EXT-X-MAP:URI=\"{}\"\n", window.initFile);
    }
    for (const auto& segment : window.segments)
    {
        text += std::format("#EXTINF:{:.6f},\n{}\n", segment.durationSeconds, segment.file);
    }
    return text + "#EXT-X-ENDLIST\n";
}

}  // namespace StreamSegmentReader
