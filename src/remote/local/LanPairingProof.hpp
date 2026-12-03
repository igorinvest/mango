#pragma once

#include <optional>
#include <string>
#include <string_view>

// The pieces of pairing on the local network that need no network: a
// commitment and a code both screens show (see
// docs/scope/local-pairing-scope.md, section 3). The picking side commits
// to its nonce and key before it sees the other side's, so a device in the
// middle can't choose keys that make both codes match. The existing link
// pairing (PairingProof) is unchanged.
namespace mango::remote::LanPairingProof
{

// 256 random bits, lowercase hex.
[[nodiscard]] std::string NewNonce();

// Hex SHA-256(nonce bytes ‖ raw public key). std::nullopt when nonce isn't
// hex or publicKey isn't a base64url key.
[[nodiscard]] std::optional<std::string> Commit(std::string_view nonce, std::string_view publicKey);

[[nodiscard]] bool CheckCommitment(std::string_view commitment, std::string_view nonce, std::string_view publicKey);

// Six digits from SHA-256("mango-lan-pair-v1" ‖ key A ‖ key B ‖ nonce A ‖
// nonce B), A being the side whose library is shared. std::nullopt for a
// malformed key or nonce.
[[nodiscard]] std::optional<std::string> Code(std::string_view hostPublicKey, std::string_view clientPublicKey,
    std::string_view hostNonce, std::string_view clientNonce);

}  // namespace mango::remote::LanPairingProof
