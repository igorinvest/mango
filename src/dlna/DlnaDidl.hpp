#pragma once

#include <string>
#include <vector>

namespace mango
{

// What a TV shows and plays for one video.
struct DlnaMedia
{
    std::string title;
    std::string url;
    // Empty: no poster.
    std::string coverUrl;
    // 0: unknown, left out.
    double durationSeconds = 0.0;
};

// One object in a DIDL-Lite list: a folder (container) or a video (item).
struct DlnaDidlObject
{
    std::string id;
    std::string parentId;
    bool container = false;
    // Containers only.
    int childCount = 0;
    // A container uses only its title.
    DlnaMedia media;
};

// DIDL-Lite metadata (UPnP ContentDirectory's object format): sent with
// SetAVTransportURI, and the result of the media server's Browse. A chunked
// stream has no length, so the TV takes the duration from here.
class DlnaDidl
{
   public:
    // One item, id "0" with no parent: what SetAVTransportURI sends.
    [[nodiscard]] static std::string Item(const DlnaMedia& media);

    [[nodiscard]] static std::string Objects(const std::vector<DlnaDidlObject>& objects);
};

}  // namespace mango
