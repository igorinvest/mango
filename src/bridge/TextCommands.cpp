#include "TextCommands.hpp"

#include "configuration/TrackPreferences.hpp"
#include "remote/RemoteStreaming.hpp"
#include "session/Session.hpp"

namespace mango::TextCommands
{

void SetAudioLanguages(Session& session, const std::string& codes)
{
    session.SetAudioLanguages(ParseLanguageList(codes));
}

void SetSubtitleLanguages(Session& session, const std::string& codes)
{
    session.SetSubtitleLanguages(ParseLanguageList(codes));
}

void SetSubtitleMode(Session& session, const std::string& mode)
{
    if (const auto parsed = SubtitleModes::Parse(mode))
    {
        session.SetSubtitleMode(*parsed);
    }
}

void SetRemoteMode(RemoteStreaming& remote, const std::string& mode)
{
    if (const auto parsed = ParseRemoteMode(mode))
    {
        remote.SetMode(*parsed);
    }
}

}  // namespace mango::TextCommands
