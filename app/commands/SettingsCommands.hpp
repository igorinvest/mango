#pragma once

#include "commands/CommandContext.hpp"
#include "commands/CommandTable.hpp"

namespace mango::cli
{

// settings, set.
void RegisterSettingsCommands(CommandTable& table, CommandContext& context);

// What `settings` prints, one setting a line: also the startup report.
void PrintSettings(const CommandContext& context, Output& out);

}  // namespace mango::cli
