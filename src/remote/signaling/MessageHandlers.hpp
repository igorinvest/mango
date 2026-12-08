#pragma once

#include <string>
#include <string_view>
#include <utility>

#include "../../common/Lookup.hpp"
#include "SignalingMessages.hpp"

namespace mango::remote
{

// Handles one message type from a peer: its id and the message's JSON.
template <typename Self>
using MessageHandler = void (*)(Self& self, const std::string& peerId, const std::string& text);

// A handler that reads the JSON as Message and passes it to Method; a
// message that doesn't parse is dropped.
template <typename Message, auto Method, typename Self>
void ReadThen(Self& self, const std::string& peerId, const std::string& text)
{
    if (auto message = signaling::Read<Message>(text))
    {
        (self.*Method)(peerId, std::move(*message));
    }
}

// A handler that passes the JSON on as it is.
template <auto Method, typename Self>
void PassText(Self& self, const std::string& peerId, const std::string& text)
{
    (self.*Method)(peerId, text);
}

// Runs type's handler. False when there's none: the type isn't self's.
template <typename Self, std::size_t N>
bool Dispatch(const NameTable<MessageHandler<Self>, N>& handlers, Self& self, std::string_view type,
    const std::string& peerId, const std::string& text)
{
    const auto handler = Lookup(handlers, type);
    if (handler)
    {
        (*handler)(self, peerId, text);
    }
    return handler.has_value();
}

}  // namespace mango::remote
