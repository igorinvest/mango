#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace mango
{

// One datagram and who sent it.
struct SsdpDatagram
{
    std::string text;
    std::string fromIp;
    int fromPort = 0;
};

// A UDP socket for SSDP, IPv4 only. Discovery opens it on an ephemeral port,
// multicasts an M-SEARCH and reads the unicast replies. The media server
// (browse mode) binds kPort, shared with other UPnP software, and joins the
// group to hear searches.
class SsdpSocket
{
   public:
    static constexpr std::string_view kGroupAddress = "239.255.255.250";
    static constexpr int kPort = 1900;

    SsdpSocket() = default;
    ~SsdpSocket();

    SsdpSocket(const SsdpSocket&) = delete;
    SsdpSocket& operator=(const SsdpSocket&) = delete;

    // An ephemeral port on localIp, multicasting out of that interface.
    // localIp empty: any interface, the OS picks where multicast goes.
    bool OpenForSearch(const std::string& localIp);

    // kPort on every interface, shared, in the group on localIp's
    // interface (empty: the OS picks one).
    bool OpenForListen(const std::string& localIp);

    bool SendToGroup(std::string_view message);
    bool SendTo(const std::string& ip, int port, std::string_view message);

    // The next datagram within timeout; nullopt on timeout or error.
    [[nodiscard]] std::optional<SsdpDatagram> Receive(std::chrono::milliseconds timeout);

    void Close();

   private:
    bool OpenSocket();
    bool BindTo(const std::string& localIp, int port);
    void AllowSharedPort();
    bool JoinGroup(const std::string& localIp);
    void SetMulticastOptions(const std::string& localIp);
    [[nodiscard]] bool WaitReadable(std::chrono::milliseconds timeout) const;

    // SOCKET on Windows, an fd elsewhere; -1 when closed.
    std::intptr_t m_socket = -1;
    bool m_socketsStarted = false;
};

}  // namespace mango
