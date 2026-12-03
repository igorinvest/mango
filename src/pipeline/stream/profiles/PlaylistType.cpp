#include "PlaylistType.hpp"

namespace PlaylistTypes
{

std::string_view Key(PlaylistType playlist)
{
    switch (playlist)
    {
        case PlaylistType::HLS: return "hls";
        case PlaylistType::Progressive: return "progressive";
        case PlaylistType::DASH: break;
    }
    return "dash";
}

std::optional<PlaylistType> FromKey(std::string_view key)
{
    for (const auto playlist : {PlaylistType::DASH, PlaylistType::HLS, PlaylistType::Progressive})
    {
        if (Key(playlist) == key)
        {
            return playlist;
        }
    }
    return std::nullopt;
}

std::string_view Name(PlaylistType playlist)
{
    switch (playlist)
    {
        case PlaylistType::HLS: return "HLS";
        case PlaylistType::Progressive: return "Progressive";
        case PlaylistType::DASH: break;
    }
    return "DASH";
}

const char* Muxer(PlaylistType playlist) { return playlist == PlaylistType::DASH ? "dash" : "hls"; }

}  // namespace PlaylistTypes
