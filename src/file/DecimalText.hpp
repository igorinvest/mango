#pragma once

#include <optional>
#include <string_view>

// A plain decimal number ("4.004", "754.3", "12"), the whole text, with "."
// as the separator whatever the locale. Floating-point std::from_chars
// needs macOS 26.
namespace DecimalText
{
[[nodiscard]] std::optional<double> Parse(std::string_view text);
}
