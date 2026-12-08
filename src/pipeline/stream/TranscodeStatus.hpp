#pragma once

#include <string>

namespace mango
{

// Result of Engine::GetTranscodeStatus: which library file the current
// stream belongs to and how much of it is converted. fastHash is empty and
// percent -1 when nothing is streaming. A finished conversion stays at 100
// until another stream replaces it — that movie is ready to play instantly.
struct TranscodeStatus
{
    std::string fastHash;
    double percent = -1.0;

    // Set (with fastHash, and percent -1) when the current stream's
    // conversion failed - same values as StreamInitiation::error.
    std::string error;

    bool operator==(const TranscodeStatus&) const = default;
};

}  // namespace mango
