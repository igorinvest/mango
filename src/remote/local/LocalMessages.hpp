#pragma once

#include <string>

#include <glaze/glaze.hpp>

// What two Mangos send each other over local signaling (see
// LocalSignalingServer): the same signed "signal" the service relays
// (offer, answer), and the steps of pairing on the network (LanPairing).
// The socket itself isn't trusted: a signal's from is checked against the
// signature as for the service's, and a pairing proves itself by its
// commitment and the code the user compares. Read ignoring unknown keys;
// every key is spelled out below, fields are only ever added.
namespace mango::remote
{

// The service's "signal" plus to: the receiving side drops one that isn't
// for it.
struct LocalSignal
{
    std::string type = "signal";
    std::string from;
    std::string to;
    glz::raw_json payload;
};

// One step of a pairing on the network. step: "request" (the picking
// side: its commitment, direction, name, kind), "keys" (the other side:
// its publicKey and nonce, name, kind), "reveal" (the picking side's
// publicKey and nonce), "confirm" (the user pressed Pair) or "cancel".
// direction: "play" (the picking side plays the other's library) or
// "share" (it shares its own). kind: "mac", "pc", "linux", "phone" or "tv".
struct LanPairMessage
{
    std::string type = "lanPair";
    std::string step;
    std::string sessionId;
    std::string from;
    std::string to;
    std::string direction;
    std::string name;
    std::string kind;
    std::string commitment;
    std::string publicKey;
    std::string nonce;
};

}  // namespace mango::remote

template <>
struct glz::meta<mango::remote::LocalSignal>
{
    using T = mango::remote::LocalSignal;
    static constexpr auto value = object("type", &T::type, "from", &T::from, "to", &T::to, "payload", &T::payload);
};

template <>
struct glz::meta<mango::remote::LanPairMessage>
{
    using T = mango::remote::LanPairMessage;
    static constexpr auto value = object("type", &T::type, "step", &T::step, "sessionId", &T::sessionId, "from",
        &T::from, "to", &T::to, "direction", &T::direction, "name", &T::name, "kind", &T::kind, "commitment",
        &T::commitment, "publicKey", &T::publicKey, "nonce", &T::nonce);
};
