#pragma once

#include <functional>
#include <optional>
#include <string>

namespace mango::remote
{

class SignalingClient;

// Carries the signed offers and answers to a paired peer: over local
// signaling while the peer is seen on this network, otherwise through the
// signaling service, as before (see docs/scope/local-pairing-scope.md,
// section 2). What it carries is checked on arrival exactly as before, so
// the path itself needs no trust. PeerLink leaves out the STUN servers on
// the local path, so a connection there works with no internet.
//
// Lives on the remote thread.
class SignalPath
{
   public:
    // The signaling service, as this needs it.
    struct Service
    {
        std::function<bool()> isReady;
        std::function<std::string()> nextRequestId;
        // A whole "signal" message.
        std::function<bool(const std::string& text)> send;
    };

    // Local signaling; empty functions while there is none.
    struct Local
    {
        std::function<bool(const std::string& peerId)> isNearby;
        // payload: the signal's payload JSON.
        std::function<bool(const std::string& peerId, const std::string& payload)> send;
    };

    enum class Route
    {
        Local,
        Service,
        None,
    };

    explicit SignalPath(Service service) : m_service(std::move(service)) {}

    [[nodiscard]] static Service ServiceOf(SignalingClient& signaling);

    void SetLocal(Local local) { m_local = std::move(local); }

    [[nodiscard]] Route RouteTo(const std::string& peerId) const;
    [[nodiscard]] bool CanReach(const std::string& peerId) const { return RouteTo(peerId) != Route::None; }
    [[nodiscard]] bool IsLocal(const std::string& peerId) const { return RouteTo(peerId) == Route::Local; }

    // Sends a signal with payload (an SdpPayload's JSON) to peerId. The
    // service's request ID when it went that way (to match an "offline"
    // error), "" on the local path, std::nullopt when it couldn't go.
    [[nodiscard]] std::optional<std::string> Send(const std::string& peerId, const std::string& payload);

   private:
    Service m_service;
    Local m_local;
};

}  // namespace mango::remote
