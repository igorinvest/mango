#include "NetworkUtils.hpp"

#include <algorithm>
#include <cstring>

#include "../configuration/Settings.hpp"
#include "../platform/SocketApi.hpp"

namespace {

bool IsPortAvailable(int port) {
  const Socket sock(SOCK_STREAM);

  if (!sock.IsOpen()) {
    return false;
  }

  int reuse = 1;
  setsockopt(Native(sock), SOL_SOCKET, SO_REUSEADDR,
             reinterpret_cast<const char *>(&reuse), sizeof(reuse));

  sockaddr_in addr{};

  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY;
  addr.sin_port = htons(static_cast<uint16_t>(port));

  return bind(Native(sock), reinterpret_cast<sockaddr *>(&addr),
              sizeof(addr)) == 0;
}

bool IsLinkLocal(const std::string &ipv4) { return ipv4.starts_with("169.254."); }

bool QualifiesForLan(const NetworkInterface &networkInterface) {
  return networkInterface.kind != NetworkInterfaceKind::Tunnel &&
         networkInterface.kind != NetworkInterfaceKind::Loopback &&
         !IsLinkLocal(networkInterface.ipv4);
}

// Lower is better: a wired TV connection beats Wi-Fi.
int Rank(NetworkInterfaceKind kind) {
  switch (kind) {
  case NetworkInterfaceKind::Ethernet:
    return 0;
  case NetworkInterfaceKind::WiFi:
    return 1;
  default:
    return 2;
  }
}

}  // namespace

std::string NetworkUtils::GetLanIPAddress() {
  return ChooseLanAddress(ListNetworkInterfaces(), GetDefaultRouteAddress());
}

std::string NetworkUtils::ChooseLanAddress(
    const std::vector<NetworkInterface> &interfaces,
    const std::string &defaultRouteAddress) {
  std::vector<NetworkInterface> candidates;
  std::ranges::copy_if(interfaces, std::back_inserter(candidates),
                       QualifiesForLan);

  if (std::ranges::contains(candidates, defaultRouteAddress,
                            &NetworkInterface::ipv4)) {
    return defaultRouteAddress;
  }

  // Stable, so interfaces of one kind keep the OS's order.
  std::ranges::stable_sort(candidates, {}, [](const NetworkInterface &candidate) {
    return Rank(candidate.kind);
  });
  return candidates.empty() ? defaultRouteAddress : candidates.front().ipv4;
}

bool NetworkUtils::IsThisMachine(const std::string &ipv4) {
  return !ipv4.empty() &&
         std::ranges::contains(ListNetworkInterfaces(), ipv4,
                               &NetworkInterface::ipv4);
}

// The address this machine would reach the internet from: connecting a UDP
// socket sends nothing, it only picks the route.
std::string NetworkUtils::GetDefaultRouteAddress() {
  const Socket sock(SOCK_DGRAM);

  if (!sock.IsOpen()) {
    return {};
  }

  sockaddr_in target{};

  target.sin_family = AF_INET;
  target.sin_port = htons(80);

  if (inet_pton(AF_INET, "8.8.8.8", &target.sin_addr) <= 0 ||
      connect(Native(sock), reinterpret_cast<sockaddr *>(&target),
              sizeof(target)) < 0) {
    return {};
  }

  sockaddr_in local{};
  socklen_t length = sizeof(local);

  if (getsockname(Native(sock), reinterpret_cast<sockaddr *>(&local),
                  &length) < 0) {
    return {};
  }

  char buffer[INET_ADDRSTRLEN]{};

  if (inet_ntop(AF_INET, &local.sin_addr, buffer, sizeof(buffer)) == nullptr) {
    return {};
  }

  return buffer;
}

int NetworkUtils::FindAvailablePort(const std::string &settingKey, int defaultPort,
                                    int maxAttempts) {
  int port = Settings::GetIntSetting(settingKey).value_or(defaultPort);
  if (port < 1 || port > 65535) {
    port = defaultPort;
  }

  const int last = maxAttempts > 0 ? (std::min)(port + maxAttempts - 1, 65535) : 65535;
  for (; port <= last; ++port) {
    if (IsPortAvailable(port)) {
      return port;
    }
  }
  return 0;
}

std::string NetworkUtils::Get_mime_type(const std::string &filename) {
  if (filename.find(".m3u8") != std::string::npos)
    return "application/vnd.apple.mpegurl";
  if (filename.find(".m4s") != std::string::npos)
    return "video/mp4";
  if (filename.find(".ts") != std::string::npos)
    return "video/MP2T";
  if (filename.find(".mp4") != std::string::npos)
    return "video/mp4";
  if (filename.find(".vtt") != std::string::npos)
    return "text/vtt";
  if (filename.find(".mpd") != std::string::npos)
    return "application/dash+xml";

  return "application/octet-stream";
}
