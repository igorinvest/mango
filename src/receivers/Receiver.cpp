#include "Receiver.hpp"
#include "common/ErrorCode.hpp"

namespace mango
{

CastCommandResult Receiver::Load(const ReceiverDevice& device, const ReceiverLoadRequest& request)
{
    (void)device;
    (void)request;
    return CastCommandResult::Unreachable;
}

std::string Receiver::AskToPlay(
    const ReceiverDevice& device, const std::string& fastHash, double startSeconds, const TrackRequest& tracks)
{
    (void)device;
    (void)fastHash;
    (void)startSeconds;
    (void)tracks;
    return ErrorCode::Unavailable;
}

}  // namespace mango
