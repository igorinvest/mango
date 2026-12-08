#include "SessionJson.hpp"

#include <glaze/glaze.hpp>

namespace mango
{

namespace
{

template <SessionPart part>
std::string Write(const Session& session)
{
    return glz::write_json(session.Get<SessionPartType<part>>()).value_or("{}");
}

}  // namespace

std::string SessionPartJson(const Session& session, SessionPart part)
{
    switch (part)
    {
        case SessionPart::Server: return Write<SessionPart::Server>(session);
        case SessionPart::Library: return Write<SessionPart::Library>(session);
        case SessionPart::Transcode: return Write<SessionPart::Transcode>(session);
        case SessionPart::Devices: return Write<SessionPart::Devices>(session);
        case SessionPart::NowPlaying: return Write<SessionPart::NowPlaying>(session);
        case SessionPart::Autoplay: return Write<SessionPart::Autoplay>(session);
        case SessionPart::Settings: return Write<SessionPart::Settings>(session);
        case SessionPart::Notice: return Write<SessionPart::Notice>(session);
        case SessionPart::Count: break;
    }
    return "{}";
}

}  // namespace mango
