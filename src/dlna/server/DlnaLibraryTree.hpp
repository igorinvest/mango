#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "session/SessionState.hpp"

namespace mango
{

// One object the TV can browse: a folder (a library section) or a video.
struct DlnaLibraryNode
{
    std::string id;
    std::string parentId;
    std::string title;
    bool container = false;
    // Containers: their children's ids, folders first, then videos.
    std::vector<std::string> children;
    // Videos: the library entry.
    const LibraryEntry* entry = nullptr;
};

// This library as DLNA objects: the root "0", then a folder per local
// section (as the apps group them, see LibrarySections) and the videos in
// it. Paired devices' libraries are left out. Built per request from the
// session's library state, read only.
class DlnaLibraryTree
{
   public:
    static constexpr std::string_view kRootId = "0";

    explicit DlnaLibraryTree(LibraryState state);

    DlnaLibraryTree(const DlnaLibraryTree&) = delete;
    DlnaLibraryTree& operator=(const DlnaLibraryTree&) = delete;

    // nullptr for an unknown id.
    [[nodiscard]] const DlnaLibraryNode* Find(const std::string& id) const;

    // Changes whenever the folders or videos do: TVs refresh their lists
    // when it differs from the one they saw.
    [[nodiscard]] std::uint32_t UpdateId() const { return m_updateId; }

    // "v:<fastHash>", "s:<sectionId>".
    [[nodiscard]] static std::string VideoId(const std::string& fastHash);
    [[nodiscard]] static std::string FolderId(const std::string& sectionId);

   private:
    void AddFolders();
    void AddVideos(const LibrarySection& section);
    [[nodiscard]] static bool IsLocal(const LibrarySection& section);
    [[nodiscard]] static std::string Title(const LibrarySection& section);
    [[nodiscard]] std::uint32_t ComputeUpdateId() const;

    LibraryState m_state;
    std::map<std::string, const LibraryEntry*> m_entries;
    std::map<std::string, DlnaLibraryNode> m_nodes;
    std::uint32_t m_updateId = 1;
};

}  // namespace mango
