#include "DlnaControl.hpp"

#include <chrono>
#include <thread>

#include "dlna/DlnaProtocol.hpp"
#include "dlna/DlnaSoap.hpp"
#include "log/Log.hpp"

namespace mango
{

namespace
{

using namespace std::chrono_literals;

constexpr int kPlayAttempts = 6;
constexpr auto kPlayRetryDelay = 500ms;

DlnaCommandResult ToResult(const DlnaSoapResult& result)
{
    switch (result.status)
    {
        case DlnaSoapResult::Status::Ok: return DlnaCommandResult::Success;
        case DlnaSoapResult::Status::Fault: return DlnaCommandResult::Refused;
        case DlnaSoapResult::Status::Unreachable: break;
    }
    return DlnaCommandResult::Unreachable;
}

DlnaSoapResult Action(const DlnaDevice& device, const std::string& action, DlnaSoap::Arguments arguments = {})
{
    arguments.insert(arguments.begin(), {"InstanceID", "0"});
    return DlnaSoap::Call(device.avTransportUrl, device.avTransportType, action, arguments);
}

}  // namespace

DlnaCommandResult DlnaControl::Load(const DlnaDevice& device, const DlnaMedia& media)
{
    const auto set = SetUri(device, media);
    if (set != DlnaCommandResult::Success)
    {
        Log::Warning(LogCategory::Cast, "DLNA {}: SetAVTransportURI failed", device.name);
        return set;
    }
    return PlayWhenReady(device);
}

DlnaCommandResult DlnaControl::SetUri(const DlnaDevice& device, const DlnaMedia& media)
{
    return ToResult(
        Action(device, "SetAVTransportURI", {{"CurrentURI", media.url}, {"CurrentURIMetaData", DlnaDidl::Item(media)}}));
}

DlnaCommandResult DlnaControl::PlayWhenReady(const DlnaDevice& device)
{
    auto result = DlnaCommandResult::Unreachable;
    for (int attempt = 0; attempt < kPlayAttempts; ++attempt)
    {
        result = Play(device);
        if (result != DlnaCommandResult::Refused)
        {
            break;
        }
        std::this_thread::sleep_for(kPlayRetryDelay);
    }
    return result;
}

DlnaCommandResult DlnaControl::Play(const DlnaDevice& device) { return ToResult(Action(device, "Play", {{"Speed", "1"}})); }

DlnaCommandResult DlnaControl::Pause(const DlnaDevice& device) { return ToResult(Action(device, "Pause")); }

DlnaCommandResult DlnaControl::Stop(const DlnaDevice& device) { return ToResult(Action(device, "Stop")); }

DlnaTransportStatus DlnaControl::QueryStatus(const DlnaDevice& device)
{
    const auto transport = Action(device, "GetTransportInfo");
    if (!transport.Ok())
    {
        return {};
    }

    DlnaTransportStatus status;
    status.state = transport.Value("CurrentTransportState");
    if (const auto position = Action(device, "GetPositionInfo"); position.Ok())
    {
        status.positionSeconds = DlnaProtocol::ParseClockTime(position.Value("RelTime")).value_or(0.0);
        status.durationSeconds = DlnaProtocol::ParseClockTime(position.Value("TrackDuration")).value_or(0.0);
        status.trackUri = position.Value("TrackURI");
    }
    return status;
}

}  // namespace mango
