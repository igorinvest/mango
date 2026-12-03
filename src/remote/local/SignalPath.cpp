#include "SignalPath.hpp"

#include "../signaling/SignalingClient.hpp"
#include "../signaling/SignalingMessages.hpp"

namespace mango::remote
{

SignalPath::Service SignalPath::ServiceOf(SignalingClient& signaling)
{
    return {.isReady = [&signaling] { return signaling.GetState() == SignalingClient::State::Ready; },
        .nextRequestId = [&signaling] { return signaling.NextRequestId(); },
        .send = [&signaling](const std::string& text) { return signaling.Send(text); }};
}

SignalPath::Route SignalPath::RouteTo(const std::string& peerId) const
{
    if (m_local.isNearby && m_local.send && m_local.isNearby(peerId))
    {
        return Route::Local;
    }
    if (m_service.isReady && m_service.isReady())
    {
        return Route::Service;
    }
    return Route::None;
}

std::optional<std::string> SignalPath::Send(const std::string& peerId, const std::string& payload)
{
    switch (RouteTo(peerId))
    {
        case Route::Local:
            if (m_local.send(peerId, payload))
            {
                return std::string();
            }
            break;
        case Route::Service:
        {
            const auto requestId = m_service.nextRequestId();
            const signaling::SignalOut signal{.to = peerId, .payload = {payload}, .requestId = requestId};
            if (m_service.send(signaling::Write(signal)))
            {
                return requestId;
            }
            break;
        }
        case Route::None: break;
    }
    return std::nullopt;
}

}  // namespace mango::remote
