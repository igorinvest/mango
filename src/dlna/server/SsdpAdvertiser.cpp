#include "SsdpAdvertiser.hpp"

#include "DlnaServerDescription.hpp"
#include "log/Log.hpp"
#include "network/NetworkUtils.hpp"

namespace mango
{

namespace
{

using namespace std::chrono_literals;

// How long one wait for a search lasts, and so how fast Stop returns.
constexpr auto kReceiveWait = 1s;
// How often the LAN address and the LOCATION are checked.
constexpr auto kRefreshInterval = 5s;
constexpr auto kReannounce = std::chrono::seconds(SsdpAdvertiser::kMaxAgeSeconds / 2);
// Alive and byebye go out twice: multicast drops packets on Wi-Fi.
constexpr int kCopies = 2;

}  // namespace

SsdpAdvertiser::SsdpAdvertiser(std::string udn, LocationSource location)
    : m_ads(Advertisements(udn)), m_locationSource(std::move(location))
{
}

SsdpAdvertiser::~SsdpAdvertiser() { Stop(); }

std::vector<SsdpAdvertiser::Advertisement> SsdpAdvertiser::Advertisements(const std::string& udn)
{
    std::vector<Advertisement> ads{{"upnp:rootdevice", udn + "::upnp:rootdevice"}, {udn, udn}};
    for (const auto type : {DlnaServerDescription::kDeviceType, DlnaServerDescription::kContentDirectoryType,
             DlnaServerDescription::kConnectionManagerType})
    {
        ads.push_back({std::string(type), udn + "::" + std::string(type)});
    }
    return ads;
}

std::vector<SsdpAdvertiser::Advertisement> SsdpAdvertiser::Matching(
    const std::string& searchTarget, const std::vector<Advertisement>& ads)
{
    if (searchTarget == "ssdp:all")
    {
        return ads;
    }
    std::vector<Advertisement> matching;
    for (const auto& ad : ads)
    {
        if (ad.type == searchTarget)
        {
            matching.push_back(ad);
        }
    }
    return matching;
}

void SsdpAdvertiser::Start()
{
    if (m_thread.joinable())
    {
        return;
    }
    m_stop = false;
    m_thread = std::thread([this] { Run(); });
}

void SsdpAdvertiser::Stop()
{
    m_stop = true;
    if (m_thread.joinable())
    {
        m_thread.join();
    }
}

void SsdpAdvertiser::Run()
{
    Log::Info(LogCategory::Discovery, "DLNA server: announcing on the network");
    while (!m_stop)
    {
        Refresh();
        if (const auto datagram = m_socket.Receive(kReceiveWait))
        {
            Answer(*datagram);
        }
        else if (!m_socketOpen)
        {
            std::this_thread::sleep_for(kReceiveWait);
        }
    }
    SayByeBye();
    m_socket.Close();
    m_socketOpen = false;
    Log::Info(LogCategory::Discovery, "DLNA server: stopped announcing");
}

void SsdpAdvertiser::Refresh()
{
    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastRefresh < kRefreshInterval)
    {
        return;
    }
    m_lastRefresh = now;

    if (const auto lanIp = NetworkUtils::GetLanIPAddress(); lanIp != m_lanIp || !m_socketOpen)
    {
        Reopen(lanIp);
    }
    m_location = m_locationSource();
    if (m_location != m_announcedLocation || now - m_lastAnnounce >= kReannounce)
    {
        AnnounceAlive();
    }
}

void SsdpAdvertiser::Reopen(const std::string& lanIp)
{
    if (m_socketOpen && !m_announcedLocation.empty())
    {
        SayByeBye();
    }
    m_lanIp = lanIp;
    m_announcedLocation.clear();
    m_warnedSendFailure = false;
    m_socketOpen = !lanIp.empty() && m_socket.OpenForListen(lanIp);
    if (!m_socketOpen && !lanIp.empty())
    {
        Log::Warning(LogCategory::Discovery, "DLNA server: can't listen for searches on {}:{}", lanIp, SsdpSocket::kPort);
    }
}

void SsdpAdvertiser::AnnounceAlive()
{
    if (!m_socketOpen || m_location.empty())
    {
        return;
    }
    bool sent = false;
    for (int copy = 0; copy < kCopies; ++copy)
    {
        for (const auto& ad : m_ads)
        {
            sent = m_socket.SendToGroup(SsdpMessage::Alive(ad, m_location, kMaxAgeSeconds)) || sent;
        }
    }
    if (!sent)
    {
        // Retried at the next refresh: the location stays unannounced.
        if (!m_warnedSendFailure)
        {
            Log::Warning(LogCategory::Discovery, "DLNA server: can't send announcements on {}", m_lanIp);
            m_warnedSendFailure = true;
        }
        return;
    }
    if (m_location != m_announcedLocation)
    {
        Log::Info(LogCategory::Discovery, "DLNA server: announced at {}", m_location);
    }
    m_announcedLocation = m_location;
    m_lastAnnounce = std::chrono::steady_clock::now();
}

void SsdpAdvertiser::SayByeBye()
{
    if (!m_socketOpen)
    {
        return;
    }
    for (int copy = 0; copy < kCopies; ++copy)
    {
        for (const auto& ad : m_ads)
        {
            m_socket.SendToGroup(SsdpMessage::ByeBye(ad));
        }
    }
    m_announcedLocation.clear();
}

void SsdpAdvertiser::Answer(const SsdpDatagram& datagram)
{
    const auto message = SsdpMessage::Parse(datagram.text);
    if (!message || !message->IsSearch() || m_location.empty())
    {
        return;
    }
    for (const auto& ad : Matching(message->Header("st"), m_ads))
    {
        m_socket.SendTo(datagram.fromIp, datagram.fromPort, SsdpMessage::SearchReply(ad, m_location, kMaxAgeSeconds));
    }
}

}  // namespace mango
