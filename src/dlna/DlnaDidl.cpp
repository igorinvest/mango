#include "DlnaDidl.hpp"

#include <pugixml.hpp>
#include <sstream>

#include "DlnaProtocol.hpp"

namespace mango
{

namespace
{

void AddRes(pugi::xml_node& item, const DlnaMedia& media)
{
    auto res = item.append_child("res");
    res.append_attribute("protocolInfo") = DlnaProtocol::ProtocolInfo().c_str();
    if (media.durationSeconds > 0.0)
    {
        res.append_attribute("duration") = DlnaProtocol::FormatClockTime(media.durationSeconds).c_str();
    }
    res.text().set(media.url.c_str());
}

void AddContainer(pugi::xml_node& didl, const DlnaDidlObject& object)
{
    auto container = didl.append_child("container");
    container.append_attribute("id") = object.id.c_str();
    container.append_attribute("parentID") = object.parentId.c_str();
    container.append_attribute("restricted") = "1";
    container.append_attribute("searchable") = "0";
    container.append_attribute("childCount") = object.childCount;
    container.append_child("dc:title").text().set(object.media.title.c_str());
    container.append_child("upnp:class").text().set("object.container.storageFolder");
}

void AddItem(pugi::xml_node& didl, const DlnaDidlObject& object)
{
    const auto& media = object.media;
    auto item = didl.append_child("item");
    item.append_attribute("id") = object.id.c_str();
    item.append_attribute("parentID") = object.parentId.c_str();
    item.append_attribute("restricted") = "1";
    item.append_child("dc:title").text().set(media.title.c_str());
    item.append_child("upnp:class").text().set("object.item.videoItem");
    if (!media.coverUrl.empty())
    {
        auto art = item.append_child("upnp:albumArtURI");
        art.append_attribute("dlna:profileID") = "JPEG_TN";
        art.text().set(media.coverUrl.c_str());
    }
    AddRes(item, media);
}

}  // namespace

std::string DlnaDidl::Item(const DlnaMedia& media)
{
    return Objects({{.id = "0", .parentId = "-1", .container = false, .childCount = 0, .media = media}});
}

std::string DlnaDidl::Objects(const std::vector<DlnaDidlObject>& objects)
{
    pugi::xml_document document;
    auto didl = document.append_child("DIDL-Lite");
    didl.append_attribute("xmlns") = "urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/";
    didl.append_attribute("xmlns:dc") = "http://purl.org/dc/elements/1.1/";
    didl.append_attribute("xmlns:upnp") = "urn:schemas-upnp-org:metadata-1-0/upnp/";
    didl.append_attribute("xmlns:dlna") = "urn:schemas-dlna-org:metadata-1-0/";
    for (const auto& object : objects)
    {
        if (object.container)
        {
            AddContainer(didl, object);
        }
        else
        {
            AddItem(didl, object);
        }
    }

    std::ostringstream text;
    document.save(text, "", pugi::format_raw | pugi::format_no_declaration);
    return text.str();
}

}  // namespace mango
