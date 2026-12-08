#pragma once

#include <string>

#include "session/Session.hpp"

namespace mango
{

// One part of the session's state as JSON, for the native apps' bridges
// (Swift, C#) that hand strings across a language boundary. "{}" for a part
// that can't be written or isn't a part.
[[nodiscard]] std::string SessionPartJson(const Session& session, SessionPart part);

}  // namespace mango
