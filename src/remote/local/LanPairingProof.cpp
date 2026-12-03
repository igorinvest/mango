#include "LanPairingProof.hpp"

#include <format>

#include "../identity/Crypto.hpp"

namespace mango::remote::LanPairingProof
{

namespace
{

constexpr std::size_t kNonceBytes = 32;
constexpr std::string_view kCodeLabel = "mango-lan-pair-v1";
constexpr std::uint32_t kCodeModulus = 1'000'000;

std::optional<Crypto::Bytes> FromHex(std::string_view hex)
{
    if (hex.size() % 2 != 0)
    {
        return std::nullopt;
    }
    const auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    Crypto::Bytes bytes;
    for (std::size_t i = 0; i < hex.size(); i += 2)
    {
        const auto high = digit(hex[i]);
        const auto low = digit(hex[i + 1]);
        if (high < 0 || low < 0)
        {
            return std::nullopt;
        }
        bytes.push_back(static_cast<std::uint8_t>(high * 16 + low));
    }
    return bytes;
}

std::optional<Crypto::Bytes> Key(std::string_view publicKey)
{
    auto key = Crypto::Base64UrlDecode(publicKey);
    return key && key->size() == Crypto::kEd25519KeySize ? key : std::nullopt;
}

std::optional<Crypto::Bytes> Nonce(std::string_view nonce)
{
    auto bytes = FromHex(nonce);
    return bytes && bytes->size() == kNonceBytes ? bytes : std::nullopt;
}

void Append(Crypto::Bytes& to, const Crypto::Bytes& bytes) { to.insert(to.end(), bytes.begin(), bytes.end()); }

}  // namespace

std::string NewNonce() { return Crypto::ToHex(Crypto::RandomBytes(kNonceBytes)); }

std::optional<std::string> Commit(std::string_view nonce, std::string_view publicKey)
{
    const auto nonceBytes = Nonce(nonce);
    const auto key = Key(publicKey);
    if (!nonceBytes || !key)
    {
        return std::nullopt;
    }
    Crypto::Bytes data = *nonceBytes;
    Append(data, *key);
    return Crypto::ToHex(Crypto::Sha256(data));
}

bool CheckCommitment(std::string_view commitment, std::string_view nonce, std::string_view publicKey)
{
    const auto expected = Commit(nonce, publicKey);
    return expected && *expected == commitment;
}

std::optional<std::string> Code(std::string_view hostPublicKey, std::string_view clientPublicKey,
    std::string_view hostNonce, std::string_view clientNonce)
{
    const auto hostKey = Key(hostPublicKey);
    const auto clientKey = Key(clientPublicKey);
    const auto hostBytes = Nonce(hostNonce);
    const auto clientBytes = Nonce(clientNonce);
    if (!hostKey || !clientKey || !hostBytes || !clientBytes)
    {
        return std::nullopt;
    }

    Crypto::Bytes data(kCodeLabel.begin(), kCodeLabel.end());
    Append(data, *hostKey);
    Append(data, *clientKey);
    Append(data, *hostBytes);
    Append(data, *clientBytes);
    const auto hash = Crypto::Sha256(data);
    const auto number = (std::uint32_t{hash[0]} << 24) | (std::uint32_t{hash[1]} << 16) |
                        (std::uint32_t{hash[2]} << 8) | std::uint32_t{hash[3]};
    return std::format("{:06}", number % kCodeModulus);
}

}  // namespace mango::remote::LanPairingProof
