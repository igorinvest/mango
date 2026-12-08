#include "DlnaLibraryTree.hpp"

#include "pipeline/library/LibrarySections.hpp"

namespace mango
{

DlnaLibraryTree::DlnaLibraryTree(LibraryState state) : m_state(std::move(state))
{
    for (const auto& entry : m_state.entries)
    {
        m_entries[entry.fastHash] = &entry;
    }
    m_nodes[std::string(kRootId)] =
        DlnaLibraryNode{.id = std::string(kRootId), .parentId = "-1", .title = "Mango", .container = true, .children = {}};
    AddFolders();
    m_updateId = ComputeUpdateId();
}

std::string DlnaLibraryTree::VideoId(const std::string& fastHash) { return "v:" + fastHash; }

std::string DlnaLibraryTree::FolderId(const std::string& sectionId) { return "s:" + sectionId; }

bool DlnaLibraryTree::IsLocal(const LibrarySection& section)
{
    return !section.sectionId.starts_with(LibrarySections::remotePrefix);
}

std::string DlnaLibraryTree::Title(const LibrarySection& section)
{
    if (section.sectionId == LibrarySections::manualId || section.breadcrumb.empty())
    {
        return "Added Manually";
    }
    return section.breadcrumb.back();
}

// Sections come parents first (see LibrarySections::Build), so a parent's
// node exists when its subfolders are added.
void DlnaLibraryTree::AddFolders()
{
    for (const auto& section : m_state.sections)
    {
        if (!IsLocal(section))
        {
            continue;
        }
        const auto parentId =
            section.parentSectionId.empty() ? std::string(kRootId) : FolderId(section.parentSectionId);
        const auto parent = m_nodes.find(parentId);
        if (parent == m_nodes.end())
        {
            continue;
        }

        const auto id = FolderId(section.sectionId);
        parent->second.children.push_back(id);
        m_nodes[id] = DlnaLibraryNode{.id = id, .parentId = parentId, .title = Title(section), .container = true, .children = {}};
    }

    for (const auto& section : m_state.sections)
    {
        if (IsLocal(section) && m_nodes.contains(FolderId(section.sectionId)))
        {
            AddVideos(section);
        }
    }
}

void DlnaLibraryTree::AddVideos(const LibrarySection& section)
{
    auto& folder = m_nodes[FolderId(section.sectionId)];
    for (const auto& fastHash : section.fastHashes)
    {
        const auto entry = m_entries.find(fastHash);
        if (entry == m_entries.end())
        {
            continue;
        }
        const auto id = VideoId(fastHash);
        folder.children.push_back(id);
        // A video in two sections keeps the first as its parent.
        m_nodes.try_emplace(
            id, DlnaLibraryNode{.id = id,
                .parentId = folder.id,
                .title = entry->second->title,
                .container = false,
                .children = {},
                .entry = entry->second});
    }
}

const DlnaLibraryNode* DlnaLibraryTree::Find(const std::string& id) const
{
    const auto it = m_nodes.find(id);
    return it == m_nodes.end() ? nullptr : &it->second;
}

// FNV-1a over every folder's children, ids and titles. Never 0.
std::uint32_t DlnaLibraryTree::ComputeUpdateId() const
{
    std::uint32_t hash = 2166136261u;
    const auto add = [&hash](const std::string& text)
    {
        for (const unsigned char c : text)
        {
            hash = (hash ^ c) * 16777619u;
        }
        hash = (hash ^ 0xffu) * 16777619u;
    };
    for (const auto& [id, node] : m_nodes)
    {
        add(id);
        add(node.title);
        for (const auto& child : node.children)
        {
            add(child);
        }
    }
    return (hash & 0x7fffffffu) | 1u;
}

}  // namespace mango
