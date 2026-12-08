#pragma once

#include <string>

namespace mango
{

class Session;
class RemoteStreaming;

// The session and remote commands whose values the native apps' bridges
// (Swift, C#) pass as text, turned into the typed calls. A name that
// isn't known changes nothing.
namespace TextCommands
{

// codes: comma-separated language codes, best first ("eng,jpn"); empty
// for none. See Session::SetAudioLanguages and SetSubtitleLanguages.
void SetAudioLanguages(Session& session, const std::string& codes);
void SetSubtitleLanguages(Session& session, const std::string& codes);

// mode: a SubtitleModes name ("off", "foreignAudioOnly", "always",
// "forcedOnly").
void SetSubtitleMode(Session& session, const std::string& mode);

// mode: a RemoteModeName.
void SetRemoteMode(RemoteStreaming& remote, const std::string& mode);

}  // namespace TextCommands

}  // namespace mango
