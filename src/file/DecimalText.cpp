#include "DecimalText.hpp"

#include <locale>
#include <sstream>
#include <string>

namespace DecimalText
{

std::optional<double> Parse(std::string_view text)
{
    if (text.empty() || text.front() == '+' || text.front() == '-' || text.front() == ' ')
    {
        return std::nullopt;
    }
    std::istringstream stream{std::string(text)};
    stream.imbue(std::locale::classic());
    double value = 0.0;
    stream >> std::noskipws >> value;
    if (stream.fail() || stream.peek() != std::char_traits<char>::eof())
    {
        return std::nullopt;
    }
    return value;
}

}  // namespace DecimalText
