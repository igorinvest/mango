#include "DlnaContentDirectory.hpp"

#include <algorithm>
#include <charconv>

#include "../../common/Lookup.hpp"
#include "DlnaServerDescription.hpp"

namespace mango
{

namespace
{

DlnaControlReply Reply(const std::string& action, const DlnaSoap::Arguments& values)
{
    return {.status = 200,
        .body = DlnaSoap::Envelope(
            std::string(DlnaServerDescription::kContentDirectoryType), action + "Response", values)};
}

DlnaControlReply FaultReply(int code, const std::string& description)
{
    return {.status = 500, .body = DlnaSoap::Fault(code, description)};
}

// The query actions: each answers one argument, read from the tree.
using QueryAnswer = DlnaSoap::Arguments (*)(const DlnaLibraryTree& tree);
constexpr NameTable<QueryAnswer, 3> kQueries{{
    {"GetSearchCapabilities", [](const DlnaLibraryTree&) -> DlnaSoap::Arguments { return {{"SearchCaps", ""}}; }},
    {"GetSortCapabilities", [](const DlnaLibraryTree&) -> DlnaSoap::Arguments { return {{"SortCaps", ""}}; }},
    {"GetSystemUpdateID",
        [](const DlnaLibraryTree& tree) -> DlnaSoap::Arguments { return {{"Id", std::to_string(tree.UpdateId())}}; }},
}};

// A ui4 argument; empty counts as 0.
std::optional<std::size_t> ParseCount(const std::string& text)
{
    if (text.empty())
    {
        return 0;
    }
    std::size_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size() ? std::optional(value) : std::nullopt;
}

}  // namespace

std::string DlnaContentDirectory::ItemPath(const std::string& fastHash) { return "/dlna/item/" + fastHash + ".ts"; }

std::string DlnaContentDirectory::CoverPath(const std::string& fastHash) { return "/dlna/cover/" + fastHash; }

DlnaControlReply DlnaContentDirectory::Handle(
    const std::string& action, const DlnaSoapResult& request, const DlnaLibraryTree& tree, const std::string& baseUrl)
{
    if (action == "Browse")
    {
        return Browse(request, tree, baseUrl);
    }
    const auto query = Lookup(kQueries, action);
    return query ? Reply(action, (*query)(tree)) : FaultReply(401, "Invalid Action");
}

DlnaControlReply DlnaContentDirectory::Browse(
    const DlnaSoapResult& request, const DlnaLibraryTree& tree, const std::string& baseUrl)
{
    const auto* node = tree.Find(request.Value("ObjectID"));
    if (!node)
    {
        return FaultReply(701, "No such object");
    }

    const auto flag = request.Value("BrowseFlag");
    if (flag == "BrowseMetadata")
    {
        return BrowseResult({ToObject(*node, baseUrl)}, 1, tree);
    }

    const auto start = ParseCount(request.Value("StartingIndex"));
    const auto count = ParseCount(request.Value("RequestedCount"));
    if (flag != "BrowseDirectChildren" || !start || !count)
    {
        return FaultReply(402, "Invalid Args");
    }
    return BrowseResult(Page(*node, *start, *count, tree, baseUrl), node->children.size(), tree);
}

// children[start, start + count); count 0 asks for all.
std::vector<DlnaDidlObject> DlnaContentDirectory::Page(const DlnaLibraryNode& folder, std::size_t start,
    std::size_t count, const DlnaLibraryTree& tree, const std::string& baseUrl)
{
    std::vector<DlnaDidlObject> objects;
    const auto end = count == 0 ? folder.children.size() : std::min(folder.children.size(), start + count);
    for (auto i = start; i < end; ++i)
    {
        if (const auto* child = tree.Find(folder.children[i]))
        {
            objects.push_back(ToObject(*child, baseUrl));
        }
    }
    return objects;
}

DlnaControlReply DlnaContentDirectory::BrowseResult(
    const std::vector<DlnaDidlObject>& objects, std::size_t total, const DlnaLibraryTree& tree)
{
    return Reply("Browse", {{"Result", DlnaDidl::Objects(objects)}, {"NumberReturned", std::to_string(objects.size())},
                               {"TotalMatches", std::to_string(total)}, {"UpdateID", std::to_string(tree.UpdateId())}});
}

DlnaDidlObject DlnaContentDirectory::ToObject(const DlnaLibraryNode& node, const std::string& baseUrl)
{
    DlnaDidlObject object{.id = node.id,
        .parentId = node.parentId,
        .container = node.container,
        .childCount = static_cast<int>(node.children.size()),
        .media = {}};
    object.media.title = node.title;
    if (const auto* entry = node.entry)
    {
        object.media.url = baseUrl + ItemPath(entry->fastHash);
        object.media.coverUrl = entry->coverPath.empty() ? std::string() : baseUrl + CoverPath(entry->fastHash);
        object.media.durationSeconds = entry->durationSeconds;
    }
    return object;
}

}  // namespace mango
