#include "Receiver.hpp"

namespace mango
{

std::string Receiver::Load(const ReceiverDevice& device, const ReceiverLoadRequest& request)
{
    (void)device;
    (void)request;
    return "Unreachable";
}

std::string Receiver::AskToPlay(
    const ReceiverDevice& device, const std::string& fastHash, double startSeconds, const TrackRequest& tracks)
{
    (void)device;
    (void)fastHash;
    (void)startSeconds;
    (void)tracks;
    return "unavailable";
}

}  // namespace mango
