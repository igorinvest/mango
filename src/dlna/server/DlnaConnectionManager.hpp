#pragma once

#include <string>

#include "../DlnaSoap.hpp"
#include "DlnaControlReply.hpp"

namespace mango
{

// The ConnectionManager service, minimal: one source format (MPEG-TS) and
// the fixed connection 0.
class DlnaConnectionManager
{
   public:
    [[nodiscard]] static DlnaControlReply Handle(const std::string& action, const DlnaSoapResult& request);
};

}  // namespace mango
