#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <string>

#include "DlnaServerIdentity.hpp"
#include "session/SessionState.hpp"
#include "SsdpAdvertiser.hpp"
#include "httplib.h"

namespace mango
{

// Mango as a DLNA media server that TVs browse (browse mode). Runs while "dlnaServerEnabled" is on:
// announces itself over SSDP and answers /dlna/ on the HTTP server. The
// engine starts and stops it and keeps the port open meanwhile.
class DlnaMediaServer
{
   public:
    // The server's "http://<ip>:<port>", or "" while it isn't listening.
    using BaseUrlSource = std::function<std::string()>;
    // The session's library (sections and entries), read per browse.
    using LibrarySource = std::function<LibraryState()>;

    // Starts (or reuses) a local video's Progressive stream for the TV at
    // clientIp: its stream ID, or nullopt when none could be started.
    using StreamStarter =
        std::function<std::optional<std::string>(const std::string& fastHash, const std::string& clientIp)>;

    DlnaMediaServer(BaseUrlSource baseUrl, LibrarySource library);

    // Before Start: the engine can only start streams once it exists.
    void SetStreamStarter(StreamStarter starter);
    ~DlnaMediaServer();

    DlnaMediaServer(const DlnaMediaServer&) = delete;
    DlnaMediaServer& operator=(const DlnaMediaServer&) = delete;

    void Start();
    void Stop();
    [[nodiscard]] bool IsRunning() const;

    // Every /dlna/ request, on an HTTP worker thread. 404 while stopped.
    void Handle(const httplib::Request& req, httplib::Response& res) const;

   private:
    // The descriptions; false for any other path.
    [[nodiscard]] bool ServeDescription(const std::string& path, httplib::Response& res) const;
    // POSTed SOAP to a service's control URL; false for any other path.
    [[nodiscard]] bool ServeControl(const httplib::Request& req, httplib::Response& res) const;
    // A video's poster, /dlna/cover/<fastHash>; false for any other path.
    [[nodiscard]] static bool ServeCover(const std::string& path, httplib::Response& res);
    // A video, /dlna/item/<fastHash>.ts: starts or reuses its stream and
    // serves it like /stream/<id>/stream.ts. false for any other path.
    [[nodiscard]] bool ServeItem(const httplib::Request& req, httplib::Response& res) const;
    // The fastHash of a local library video named in path after prefix,
    // without suffix; nullopt otherwise.
    [[nodiscard]] static std::optional<std::string> LocalVideo(
        const std::string& path, std::string_view prefix, std::string_view suffix);

    BaseUrlSource m_baseUrl;
    LibrarySource m_library;
    StreamStarter m_startStream;
    mutable std::mutex m_mutex;
    std::unique_ptr<SsdpAdvertiser> m_advertiser;
    DlnaServerIdentity m_identity;
};

}  // namespace mango
