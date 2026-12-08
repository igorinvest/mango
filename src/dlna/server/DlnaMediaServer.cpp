#include "DlnaMediaServer.hpp"

#include <fstream>
#include <iterator>

#include "../DlnaSoap.hpp"
#include "DlnaConnectionManager.hpp"
#include "DlnaContentDirectory.hpp"
#include "DlnaLibraryTree.hpp"
#include "DlnaServerDescription.hpp"
#include "dlna/server/ProgressiveStream.hpp"
#include "log/Log.hpp"
#include "pipeline/library/Library.hpp"
#include "pipeline/stream/StreamManager.hpp"
#include "server/RequestGuard.hpp"

namespace mango
{

namespace
{

constexpr const char* kXmlType = "text/xml; charset=\"utf-8\"";

}  // namespace

DlnaMediaServer::DlnaMediaServer(BaseUrlSource baseUrl, LibrarySource library)
    : m_baseUrl(std::move(baseUrl)), m_library(std::move(library))
{
}

DlnaMediaServer::~DlnaMediaServer() { Stop(); }

void DlnaMediaServer::Start()
{
    std::lock_guard lock(m_mutex);
    if (m_advertiser)
    {
        return;
    }
    m_identity = DlnaServerIdentity::Load();
    m_advertiser = std::make_unique<SsdpAdvertiser>(m_identity.Udn(),
        [this]
        {
            const auto base = m_baseUrl();
            return base.empty() ? std::string() : base + std::string(DlnaServerDescription::kDevicePath);
        });
    m_advertiser->Start();
    Log::Info(LogCategory::Server, "DLNA media server on as \"{}\" ({})", m_identity.name, m_identity.Udn());
}

void DlnaMediaServer::Stop()
{
    std::unique_ptr<SsdpAdvertiser> advertiser;
    {
        std::lock_guard lock(m_mutex);
        advertiser = std::move(m_advertiser);
    }
    if (advertiser)
    {
        advertiser->Stop();
        Log::Info(LogCategory::Server, "DLNA media server off");
    }
}

void DlnaMediaServer::SetStreamStarter(StreamStarter starter)
{
    std::lock_guard lock(m_mutex);
    m_startStream = std::move(starter);
}

bool DlnaMediaServer::IsRunning() const
{
    std::lock_guard lock(m_mutex);
    return m_advertiser != nullptr;
}

void DlnaMediaServer::Handle(const httplib::Request& req, httplib::Response& res) const
{
    if (!IsRunning())
    {
        res.status = 404;
        return;
    }
    const bool served = req.method == "POST" ? ServeControl(req, res)
                                             : ServeDescription(req.path, res) || ServeCover(req.path, res) ||
                                                   ServeItem(req, res);
    if (!served)
    {
        res.status = 404;
    }
}

bool DlnaMediaServer::ServeDescription(const std::string& path, httplib::Response& res) const
{
    if (path == DlnaServerDescription::kDevicePath)
    {
        std::lock_guard lock(m_mutex);
        res.set_content(DlnaServerDescription::Device(m_identity), kXmlType);
        return true;
    }
    if (path == DlnaServerDescription::kContentDirectoryPath)
    {
        res.set_content(DlnaServerDescription::ContentDirectory(), kXmlType);
        return true;
    }
    if (path == DlnaServerDescription::kConnectionManagerPath)
    {
        res.set_content(DlnaServerDescription::ConnectionManager(), kXmlType);
        return true;
    }
    return false;
}

bool DlnaMediaServer::ServeControl(const httplib::Request& req, httplib::Response& res) const
{
    const bool contentDirectory = req.path == DlnaServerDescription::kContentDirectoryControl;
    if (!contentDirectory && req.path != DlnaServerDescription::kConnectionManagerControl)
    {
        return false;
    }

    const auto action = DlnaSoap::ActionName(req.get_header_value("SOAPACTION"));
    const auto request = DlnaSoap::ParseRequest(req.body);
    DlnaControlReply reply{.status = 500, .body = DlnaSoap::Fault(401, "Invalid Action")};
    if (request.Ok() && contentDirectory)
    {
        const DlnaLibraryTree tree(m_library());
        reply = DlnaContentDirectory::Handle(action, request, tree, m_baseUrl());
    }
    else if (request.Ok())
    {
        reply = DlnaConnectionManager::Handle(action, request);
    }
    Log::Debug(LogCategory::Server, "DLNA {} from {}: {}", action, req.remote_addr, reply.status);

    res.status = reply.status;
    res.set_content(std::move(reply.body), kXmlType);
    return true;
}

std::optional<std::string> DlnaMediaServer::LocalVideo(
    const std::string& path, std::string_view prefix, std::string_view suffix)
{
    if (!path.starts_with(prefix) || !path.ends_with(suffix) || path.size() <= prefix.size() + suffix.size())
    {
        return std::nullopt;
    }
    auto fastHash = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
    if (!RequestGuard::IsSafePathSegment(fastHash) || fastHash.starts_with("remote:"))
    {
        return std::nullopt;
    }
    return fastHash;
}

bool DlnaMediaServer::ServeCover(const std::string& path, httplib::Response& res)
{
    const auto fastHash = LocalVideo(path, "/dlna/cover/", "");
    const auto record = fastHash ? Library::GetInstance().GetCachedFile(*fastHash) : std::nullopt;
    if (!record || !record->coverFileName)
    {
        return false;
    }

    const auto file = record->getMetadataFolder() / *record->coverFileName;
    std::ifstream stream(file, std::ios::binary);
    if (!stream)
    {
        return false;
    }
    std::string bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    res.set_content(std::move(bytes), file.extension() == ".png" ? "image/png" : "image/jpeg");
    return true;
}

bool DlnaMediaServer::ServeItem(const httplib::Request& req, httplib::Response& res) const
{
    const auto fastHash = LocalVideo(req.path, "/dlna/item/", ".ts");
    if (!fastHash || !Library::GetInstance().GetCachedFile(*fastHash))
    {
        return false;
    }

    StreamStarter start;
    {
        std::lock_guard lock(m_mutex);
        start = m_startStream;
    }
    // The newest request wins: a TV asking for another video replaces
    // whatever streams now, as Play in the apps does.
    const auto streamId = start ? start(*fastHash, req.remote_addr) : std::nullopt;
    const auto record = streamId ? StreamManager::GetInstance().FindStream(*streamId) : std::nullopt;
    if (!record)
    {
        Log::Warning(LogCategory::Stream, "DLNA: no stream for {} asked by {}", *fastHash, req.remote_addr);
        res.status = 503;
        return true;
    }
    ProgressiveStream::Serve(req, res, *record, *streamId);
    return true;
}

}  // namespace mango
