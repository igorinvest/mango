#pragma once

#include <optional>
#include <string>
#include <vector>

#include "LocalMessages.hpp"

namespace mango::remote
{

// One pairing on the local network, as pure logic: messages in, messages
// out, no sockets (see docs/scope/local-pairing-scope.md, section 3).
//
//   picker → request (commitment to its nonce and key)
//   other  → keys    (its key and nonce)
//   picker → reveal  (its key and nonce; the other side checks the
//                     commitment)
//   both show the code; each user presses Pair (confirm) or Cancel.
//
// Neither side saves anything until both confirmed: Stage::Paired. Which
// side is the host (its library is shared) follows from the direction.
class LanPairing
{
   public:
    enum class Stage
    {
        WaitingForKeys,
        WaitingForReveal,
        // Show Code(): waiting for this side's user.
        Comparing,
        // This side's user pressed Pair; the other hasn't yet.
        WaitingForOther,
        Paired,
        Failed,
    };

    // This device, as the other side learns it.
    struct Self
    {
        std::string deviceId;
        std::string publicKey;
        std::string name;
        std::string kind;
    };

    struct Peer
    {
        std::string deviceId;
        std::string publicKey;
        std::string name;
        std::string kind;
    };

    // This side picked peerId: direction "play" or "share". Outgoing()
    // holds the request.
    [[nodiscard]] static LanPairing Pick(Self self, const std::string& peerId, const std::string& direction);

    // The other side's request; std::nullopt when it isn't a valid one.
    // Outgoing() holds the keys.
    [[nodiscard]] static std::optional<LanPairing> Answer(Self self, const LanPairMessage& request);

    // A message of this session from the peer.
    void Handle(const LanPairMessage& message);

    // The user's Pair (true) or Cancel (false), in Comparing.
    void Confirm(bool accept);

    // This side's user went away (closed the sheet, timed out).
    void Cancel(const std::string& reason);

    // Messages to send since the last call.
    [[nodiscard]] std::vector<LanPairMessage> TakeOutgoing();

    [[nodiscard]] Stage GetStage() const { return m_stage; }
    [[nodiscard]] const std::string& SessionId() const { return m_sessionId; }
    [[nodiscard]] const std::string& PeerId() const { return m_peer.deviceId; }
    [[nodiscard]] const Peer& PeerInfo() const { return m_peer; }
    // The six digits, once both keys and nonces are known.
    [[nodiscard]] const std::string& Code() const { return m_code; }
    // Why it failed: "cancelled", "peerCancelled", "badCommitment",
    // "badKey", "unexpected".
    [[nodiscard]] const std::string& Error() const { return m_error; }
    // This device's library is the one shared: it saves the peer as a
    // client; otherwise as a source.
    [[nodiscard]] bool IsHost() const;
    [[nodiscard]] bool IsPicker() const { return m_picker; }
    [[nodiscard]] const std::string& Direction() const { return m_direction; }

   private:
    LanPairing(Self self, bool picker, std::string sessionId, std::string direction);

    void OnKeys(const LanPairMessage& message);
    void OnReveal(const LanPairMessage& message);
    void OnConfirm();
    [[nodiscard]] bool TakePeerKey(const LanPairMessage& message);
    void ComputeCode();
    void Fail(const std::string& error);
    [[nodiscard]] LanPairMessage Message(const std::string& step) const;

    Self m_self;
    bool m_picker = false;
    std::string m_sessionId;
    std::string m_direction;
    std::string m_nonce;
    std::string m_peerNonce;
    std::string m_peerCommitment;
    Peer m_peer;
    std::string m_code;
    bool m_selfConfirmed = false;
    bool m_peerConfirmed = false;
    Stage m_stage = Stage::WaitingForKeys;
    std::string m_error;
    std::vector<LanPairMessage> m_outgoing;
};

}  // namespace mango::remote
