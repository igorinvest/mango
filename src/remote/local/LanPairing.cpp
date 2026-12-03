#include "LanPairing.hpp"

#include "../identity/Crypto.hpp"
#include "../identity/DeviceIdentity.hpp"
#include "LanPairingProof.hpp"

namespace mango::remote
{

namespace
{

constexpr auto kPlay = "play";
constexpr auto kShare = "share";

std::string NewSessionId() { return Crypto::ToHex(Crypto::RandomBytes(12)); }

bool IsDirection(const std::string& direction) { return direction == kPlay || direction == kShare; }

}  // namespace

LanPairing::LanPairing(Self self, bool picker, std::string sessionId, std::string direction)
    : m_self(std::move(self)),
      m_picker(picker),
      m_sessionId(std::move(sessionId)),
      m_direction(std::move(direction)),
      m_nonce(LanPairingProof::NewNonce())
{
}

LanPairing LanPairing::Pick(Self self, const std::string& peerId, const std::string& direction)
{
    LanPairing pairing(std::move(self), true, NewSessionId(), IsDirection(direction) ? direction : kPlay);
    pairing.m_peer.deviceId = peerId;

    auto request = pairing.Message("request");
    request.direction = pairing.m_direction;
    request.name = pairing.m_self.name;
    request.kind = pairing.m_self.kind;
    request.commitment = LanPairingProof::Commit(pairing.m_nonce, pairing.m_self.publicKey).value_or("");
    pairing.m_outgoing.push_back(std::move(request));
    pairing.m_stage = Stage::WaitingForKeys;
    return pairing;
}

std::optional<LanPairing> LanPairing::Answer(Self self, const LanPairMessage& request)
{
    if (request.step != "request" || request.to != self.deviceId || request.from.empty() ||
        request.sessionId.empty() || request.commitment.empty() || !IsDirection(request.direction))
    {
        return std::nullopt;
    }

    LanPairing pairing(std::move(self), false, request.sessionId, request.direction);
    pairing.m_peer = Peer{.deviceId = request.from, .publicKey = {}, .name = request.name, .kind = request.kind};
    pairing.m_peerCommitment = request.commitment;

    auto keys = pairing.Message("keys");
    keys.name = pairing.m_self.name;
    keys.kind = pairing.m_self.kind;
    keys.publicKey = pairing.m_self.publicKey;
    keys.nonce = pairing.m_nonce;
    pairing.m_outgoing.push_back(std::move(keys));
    pairing.m_stage = Stage::WaitingForReveal;
    return pairing;
}

void LanPairing::Handle(const LanPairMessage& message)
{
    if (message.sessionId != m_sessionId || message.from != m_peer.deviceId || message.to != m_self.deviceId ||
        m_stage == Stage::Paired || m_stage == Stage::Failed)
    {
        return;
    }

    if (message.step == "cancel")
    {
        Fail("peerCancelled");
    }
    else if (message.step == "keys" && m_picker && m_stage == Stage::WaitingForKeys)
    {
        OnKeys(message);
    }
    else if (message.step == "reveal" && !m_picker && m_stage == Stage::WaitingForReveal)
    {
        OnReveal(message);
    }
    else if (message.step == "confirm" && (m_stage == Stage::Comparing || m_stage == Stage::WaitingForOther))
    {
        OnConfirm();
    }
    else
    {
        Fail("unexpected");
    }
}

// The picking side sees the other's key only after committing to its own.
void LanPairing::OnKeys(const LanPairMessage& message)
{
    if (!TakePeerKey(message))
    {
        return;
    }
    m_peer.name = message.name;
    m_peer.kind = message.kind;
    m_peerNonce = message.nonce;

    auto reveal = Message("reveal");
    reveal.publicKey = m_self.publicKey;
    reveal.nonce = m_nonce;
    m_outgoing.push_back(std::move(reveal));
    ComputeCode();
}

void LanPairing::OnReveal(const LanPairMessage& message)
{
    if (!TakePeerKey(message))
    {
        return;
    }
    if (!LanPairingProof::CheckCommitment(m_peerCommitment, message.nonce, message.publicKey))
    {
        Fail("badCommitment");
        return;
    }
    m_peerNonce = message.nonce;
    ComputeCode();
}

// The peer's deviceId is what the network announced: its key must be the
// one behind it.
bool LanPairing::TakePeerKey(const LanPairMessage& message)
{
    if (message.publicKey.empty() || DeviceIdentity::DeviceIdOf(message.publicKey) != m_peer.deviceId)
    {
        Fail("badKey");
        return false;
    }
    m_peer.publicKey = message.publicKey;
    return true;
}

void LanPairing::ComputeCode()
{
    const bool host = IsHost();
    const auto& hostKey = host ? m_self.publicKey : m_peer.publicKey;
    const auto& clientKey = host ? m_peer.publicKey : m_self.publicKey;
    const auto& hostNonce = host ? m_nonce : m_peerNonce;
    const auto& clientNonce = host ? m_peerNonce : m_nonce;
    const auto code = LanPairingProof::Code(hostKey, clientKey, hostNonce, clientNonce);
    if (!code)
    {
        Fail("badKey");
        return;
    }
    m_code = *code;
    m_stage = Stage::Comparing;
}

void LanPairing::Confirm(bool accept)
{
    if (m_stage != Stage::Comparing)
    {
        return;
    }
    if (!accept)
    {
        Cancel("cancelled");
        return;
    }
    m_selfConfirmed = true;
    m_outgoing.push_back(Message("confirm"));
    m_stage = m_peerConfirmed ? Stage::Paired : Stage::WaitingForOther;
}

void LanPairing::OnConfirm()
{
    m_peerConfirmed = true;
    if (m_selfConfirmed)
    {
        m_stage = Stage::Paired;
    }
}

void LanPairing::Cancel(const std::string& reason)
{
    if (m_stage == Stage::Paired || m_stage == Stage::Failed)
    {
        return;
    }
    m_outgoing.push_back(Message("cancel"));
    Fail(reason);
}

void LanPairing::Fail(const std::string& error)
{
    m_error = error;
    m_stage = Stage::Failed;
}

std::vector<LanPairMessage> LanPairing::TakeOutgoing() { return std::exchange(m_outgoing, {}); }

// "play": the picker plays the other's library, so the other is the host.
bool LanPairing::IsHost() const { return (m_direction == kPlay) != m_picker; }

LanPairMessage LanPairing::Message(const std::string& step) const
{
    LanPairMessage message;
    message.step = step;
    message.sessionId = m_sessionId;
    message.from = m_self.deviceId;
    message.to = m_peer.deviceId;
    return message;
}

}  // namespace mango::remote
