#include "SsdpSocket.hpp"

#include <array>

#include "log/Log.hpp"
#include "platform/SocketApi.hpp"

namespace mango
{

namespace
{

// INADDR_ANY when ip is empty or not an IPv4 address.
in_addr ToAddress(const std::string& ip)
{
    in_addr address{};
    address.s_addr = htonl(INADDR_ANY);
    if (!ip.empty())
    {
        inet_pton(AF_INET, ip.c_str(), &address);
    }
    return address;
}

std::string IpOf(const sockaddr_in& from)
{
    std::array<char, INET_ADDRSTRLEN> buffer{};
    return inet_ntop(AF_INET, &from.sin_addr, buffer.data(), buffer.size()) ? buffer.data() : std::string();
}

}  // namespace

SsdpSocket::~SsdpSocket() { Close(); }

bool SsdpSocket::OpenForSearch(const std::string& localIp)
{
    Close();
    if (!OpenSocket() || !BindTo(localIp, 0))
    {
        Close();
        return false;
    }
    SetMulticastOptions(localIp);
    return true;
}

bool SsdpSocket::OpenForListen(const std::string& localIp)
{
    Close();
    if (!OpenSocket())
    {
        return false;
    }
    AllowSharedPort();
    if (!BindTo({}, kPort) || !JoinGroup(localIp))
    {
        Close();
        return false;
    }
    SetMulticastOptions(localIp);
    return true;
}

// Port 1900 is usually taken already: Windows' SSDP Discovery service,
// other media servers. Every one of them shares it.
void SsdpSocket::AllowSharedPort()
{
    const int on = 1;
    setsockopt(Native(*m_socket), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof(on));
#ifdef SO_REUSEPORT
    setsockopt(Native(*m_socket), SOL_SOCKET, SO_REUSEPORT, reinterpret_cast<const char*>(&on), sizeof(on));
#endif
}

bool SsdpSocket::JoinGroup(const std::string& localIp)
{
    ip_mreq membership{};
    inet_pton(AF_INET, std::string(kGroupAddress).c_str(), &membership.imr_multiaddr);
    membership.imr_interface = ToAddress(localIp);
    if (setsockopt(Native(*m_socket), IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&membership),
            sizeof(membership)) != 0)
    {
        Log::Error(LogCategory::Discovery, "SSDP: failed to join the multicast group on {}",
            localIp.empty() ? "any interface" : localIp);
        return false;
    }
    return true;
}

bool SsdpSocket::OpenSocket()
{
    m_socket.emplace(SOCK_DGRAM, IPPROTO_UDP);
    if (!m_socket->IsOpen())
    {
        Log::Error(LogCategory::Discovery, "SSDP: failed to open a UDP socket");
        m_socket.reset();
        return false;
    }
    return true;
}

bool SsdpSocket::BindTo(const std::string& localIp, int port)
{
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(static_cast<std::uint16_t>(port));
    local.sin_addr = ToAddress(localIp);
    if (bind(Native(*m_socket), reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0)
    {
        Log::Error(LogCategory::Discovery, "SSDP: failed to bind to {}:{}", localIp.empty() ? "any interface" : localIp,
            port);
        return false;
    }
    return true;
}

// Multicast goes out of the LAN interface rather than whatever the OS picks
// (a VPN or a virtual adapter), and reaches TVs a router away (TTL 4, the
// UPnP default). Failures leave the OS defaults, which usually work.
void SsdpSocket::SetMulticastOptions(const std::string& localIp)
{
    const in_addr address = ToAddress(localIp);
    if (!localIp.empty())
    {
        setsockopt(Native(*m_socket), IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char*>(&address),
            sizeof(address));
    }
    const int ttl = 4;
    setsockopt(Native(*m_socket), IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char*>(&ttl), sizeof(ttl));
}

bool SsdpSocket::SendToGroup(std::string_view message)
{
    return SendTo(std::string(kGroupAddress), kPort, message);
}

bool SsdpSocket::SendTo(const std::string& ip, int port, std::string_view message)
{
    if (!m_socket)
    {
        return false;
    }
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<std::uint16_t>(port));
    if (inet_pton(AF_INET, ip.c_str(), &to.sin_addr) != 1)
    {
        return false;
    }
    const auto sent = sendto(Native(*m_socket), message.data(), static_cast<int>(message.size()), 0,
        reinterpret_cast<const sockaddr*>(&to), sizeof(to));
    return sent == static_cast<decltype(sent)>(message.size());
}

bool SsdpSocket::WaitReadable(std::chrono::milliseconds timeout) const
{
    fd_set readSet;
    FD_ZERO(&readSet);
    FD_SET(Native(*m_socket), &readSet);

    timeval wait{};
    wait.tv_sec = static_cast<long>(timeout.count() / 1000);
    wait.tv_usec = static_cast<long>((timeout.count() % 1000) * 1000);
    // The first argument is ignored on Windows.
    return select(static_cast<int>(Native(*m_socket)) + 1, &readSet, nullptr, nullptr, &wait) > 0;
}

std::optional<SsdpDatagram> SsdpSocket::Receive(std::chrono::milliseconds timeout)
{
    if (!m_socket || timeout.count() <= 0 || !WaitReadable(timeout))
    {
        return std::nullopt;
    }

    std::array<char, 2048> buffer{};
    sockaddr_in from{};
    socklen_t fromLength = sizeof(from);
    const auto received = recvfrom(Native(*m_socket), buffer.data(), static_cast<int>(buffer.size()), 0,
        reinterpret_cast<sockaddr*>(&from), &fromLength);
    if (received <= 0)
    {
        return std::nullopt;
    }
    return SsdpDatagram{.text = std::string(buffer.data(), static_cast<std::size_t>(received)),
        .fromIp = IpOf(from),
        .fromPort = ntohs(from.sin_port)};
}

void SsdpSocket::Close() { m_socket.reset(); }

}  // namespace mango
