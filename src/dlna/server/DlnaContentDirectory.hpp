#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "../DlnaDidl.hpp"
#include "../DlnaSoap.hpp"
#include "DlnaControlReply.hpp"
#include "DlnaLibraryTree.hpp"

namespace mango
{

// The ContentDirectory service: Browse over the library tree, and the
// minimal capability queries. No search, no sorting.
class DlnaContentDirectory
{
   public:
    // baseUrl "http://<ip>:<port>": what the items' URLs start with.
    [[nodiscard]] static DlnaControlReply Handle(const std::string& action, const DlnaSoapResult& request,
        const DlnaLibraryTree& tree, const std::string& baseUrl);

    // "/dlna/item/<fastHash>.ts" and "/dlna/cover/<fastHash>".
    [[nodiscard]] static std::string ItemPath(const std::string& fastHash);
    [[nodiscard]] static std::string CoverPath(const std::string& fastHash);

   private:
    [[nodiscard]] static DlnaControlReply Browse(
        const DlnaSoapResult& request, const DlnaLibraryTree& tree, const std::string& baseUrl);
    [[nodiscard]] static DlnaControlReply BrowseResult(
        const std::vector<DlnaDidlObject>& objects, std::size_t total, const DlnaLibraryTree& tree);
    [[nodiscard]] static std::vector<DlnaDidlObject> Page(const DlnaLibraryNode& folder, std::size_t start,
        std::size_t count, const DlnaLibraryTree& tree, const std::string& baseUrl);
    [[nodiscard]] static DlnaDidlObject ToObject(
        const DlnaLibraryNode& node, const std::string& baseUrl);
};

}  // namespace mango
