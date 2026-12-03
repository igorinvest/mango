#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "../SsdpMessage.hpp"
#include "../SsdpSocket.hpp"

namespace mango
{

// Announces the media server over SSDP: ssdp:alive at start, again every
// half max-age and when its LOCATION changes, replies to M-SEARCH, and
// ssdp:byebye when stopped. Its own thread.
class SsdpAdvertiser
{
   public:
    using Advertisement = SsdpMessage::Advertisement;

    // The description URL ("http://<ip>:<port>/dlna/description.xml"), or
    // "" while the server isn't listening.
    using LocationSource = std::function<std::string()>;

    static constexpr int kMaxAgeSeconds = 1800;

    SsdpAdvertiser(std::string udn, LocationSource location);
    ~SsdpAdvertiser();

    SsdpAdvertiser(const SsdpAdvertiser&) = delete;
    SsdpAdvertiser& operator=(const SsdpAdvertiser&) = delete;

    void Start();
    // Sends byebye and waits for the thread.
    void Stop();

    // The five a root MediaServer announces: upnp:rootdevice, its UDN, its
    // device type and its two services.
    [[nodiscard]] static std::vector<Advertisement> Advertisements(const std::string& udn);

    // The ones an M-SEARCH for searchTarget asks for: all for ssdp:all.
    [[nodiscard]] static std::vector<Advertisement> Matching(
        const std::string& searchTarget, const std::vector<Advertisement>& ads);

   private:
    void Run();
    // Follows the LAN address and the LOCATION; announces when either
    // changed or the last announcement is half max-age old.
    void Refresh();
    void Reopen(const std::string& lanIp);
    void AnnounceAlive();
    void SayByeBye();
    void Answer(const SsdpDatagram& datagram);

    std::vector<Advertisement> m_ads;
    LocationSource m_locationSource;
    std::atomic<bool> m_stop = false;
    std::thread m_thread;

    // Thread-owned.
    SsdpSocket m_socket;
    bool m_socketOpen = false;
    std::string m_lanIp;
    std::string m_location;
    std::string m_announcedLocation;
    bool m_warnedSendFailure = false;
    std::chrono::steady_clock::time_point m_lastAnnounce{};
    std::chrono::steady_clock::time_point m_lastRefresh{};
};

}  // namespace mango
