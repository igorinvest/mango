#pragma once

#include "commands/CommandContext.hpp"
#include "commands/CommandTable.hpp"

namespace mango::cli
{

// nearby, pair-nearby, confirm, cancel: pairing with a Mango on the same
// network by a code both show, without the signaling service.
void RegisterNearbyCommands(CommandTable& table, CommandContext& context);

}  // namespace mango::cli
