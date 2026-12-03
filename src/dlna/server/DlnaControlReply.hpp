#pragma once

#include <string>

namespace mango
{

// A UPnP control answer: 200 with the action's response, or 500 with a
// fault (see DlnaSoap::Fault).
struct DlnaControlReply
{
    int status = 200;
    std::string body;
};

}  // namespace mango
