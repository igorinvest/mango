#pragma once

#include <map>
#include <mutex>
#include <optional>

#include "Receiver.hpp"
#include "dlna/control/DlnaControl.hpp"

namespace mango
{

// DLNA TVs: found over SSDP, controlled over UPnP AVTransport, playing the
// Progressive (MPEG-TS) stream. receiverId and profile key "dlna:<UDN>".
// No subtitles. Seek reloads the stream at the new position.
class DlnaReceiver final : public Receiver
{
   public:
    [[nodiscard]] std::string_view Kind() const override;
    [[nodiscard]] ReceiverDiscovery Discover() override;
    [[nodiscard]] CastPlaybackStatus QueryStatus(const ReceiverDevice& device) override;
    CastCommandResult Play(const ReceiverDevice& device) override;
    CastCommandResult Pause(const ReceiverDevice& device) override;
    CastCommandResult Stop(const ReceiverDevice& device) override;
    CastCommandResult Seek(const ReceiverDevice& device, double positionSeconds) override;
    CastCommandResult SetSubtitleTrack(const ReceiverDevice& device, const std::string& fastHash, int index) override;
    CastCommandResult Load(const ReceiverDevice& device, const ReceiverLoadRequest& request) override;

   private:
    // What was last loaded on a TV: its stream URL without ?start=, and
    // where that load started (TVs count positions from there).
    struct Loaded
    {
        DlnaMedia media;
        double startSeconds = 0.0;
    };

    [[nodiscard]] std::optional<DlnaDevice> Find(const ReceiverDevice& device);
    [[nodiscard]] std::optional<Loaded> LoadedOn(const ReceiverDevice& device);
    CastCommandResult LoadAt(const ReceiverDevice& device, DlnaMedia media, double startSeconds);
    [[nodiscard]] static CastPlaybackStatus ToStatus(const DlnaTransportStatus& transport, const std::optional<Loaded>& loaded);

    std::mutex m_mutex;
    // By receiverId. Kept across scans, so a TV that misses one answer
    // stays controllable.
    std::map<std::string, DlnaDevice> m_devices;
    std::map<std::string, Loaded> m_loaded;
};

}  // namespace mango
