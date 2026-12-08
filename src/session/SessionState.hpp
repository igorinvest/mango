#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#include "pipeline/library/LibraryEntry.hpp"
#include "pipeline/library/LibraryFolder.hpp"
#include "pipeline/library/LibrarySections.hpp"
#include "pipeline/stream/TranscodeStatus.hpp"
#include "server/ServerStatus.hpp"

namespace mango
{

// The parts of the session's state an app reads, each as its own JSON
// snapshot (see Session::Get). A change marks its part dirty, and
// the change handler is told which parts changed (see SessionParts).
enum class SessionPart : std::uint32_t
{
    Server = 0,
    Library,
    Transcode,
    Devices,
    NowPlaying,
    Autoplay,
    Settings,
    Notice,
    Count
};

// A bit set of SessionPart: bit N is SessionPart N. Crosses the C bridge
// as a plain uint32_t (see Bits/FromBits).
class SessionParts
{
   public:
    constexpr SessionParts() = default;
    constexpr SessionParts(SessionPart part) : m_bits(Bit(part)) {}  // NOLINT: implicit on purpose

    static constexpr SessionParts All() { return FromBits((1u << static_cast<std::uint32_t>(SessionPart::Count)) - 1u); }
    static constexpr SessionParts FromBits(std::uint32_t bits)
    {
        SessionParts parts;
        parts.m_bits = bits;
        return parts;
    }

    [[nodiscard]] constexpr bool Has(SessionPart part) const { return (m_bits & Bit(part)) != 0; }
    [[nodiscard]] constexpr bool Empty() const { return m_bits == 0; }
    [[nodiscard]] constexpr std::uint32_t Bits() const { return m_bits; }

    constexpr SessionParts& operator|=(SessionParts other)
    {
        m_bits |= other.m_bits;
        return *this;
    }
    friend constexpr SessionParts operator|(SessionParts a, SessionParts b) { return a |= b; }
    friend constexpr bool operator==(SessionParts, SessionParts) = default;

   private:
    static constexpr std::uint32_t Bit(SessionPart part) { return 1u << static_cast<std::uint32_t>(part); }

    std::uint32_t m_bits = 0;
};

// Called on the session thread, never on the app's UI thread. Must return
// quickly: hop to the UI thread, then read the changed parts there with
// Session::Get.
using SessionChangedHandler = std::function<void(SessionParts changed)>;

// "server": ServerStatus (see Engine.hpp).

// What the folder scanner is doing (see Engine::GetLibraryScanStatus).
using LibraryScanInfo = LibraryScanStatus;

// The audio/subtitle tracks a file's card shows (subtitleTrackId -1 for
// off). In LibraryState: only files with a pick not played yet (see
// PendingTrackPicks) — the picked kind as picked, the other as the entry's
// default — shown instead of the entry's defaults.
struct TrackChoice
{
    std::string fastHash;
    int audioTrackId = -1;
    int subtitleTrackId = -1;

    bool operator==(const TrackChoice&) const = default;
};

// "library"
struct LibraryState
{
    std::vector<LibraryEntry> entries;
    std::vector<LibraryFolderEntry> folders;
    std::vector<LibrarySection> sections;
    LibraryScanInfo scan;
    std::vector<TrackChoice> trackChoices;

    bool operator==(const LibraryState&) const = default;
};

// "transcode": TranscodeStatus (see Engine.hpp).

// A receiver the app can pick. kind is a device's ("chromecast", "peer"; see
// ReceiverDevice), or the app's own player: "airplay" (macOS) or "local"
// (Windows, Linux). receiverId is "<ip>:<port>" for a Chromecast,
// "peer:<peerId>:<targetId>" for a paired Mango's device, and the kind for
// the app's player.
struct SessionDevice
{
    std::string receiverId;
    std::string kind;
    std::string name;
    std::string ipAddress;
    int port = 0;

    bool operator==(const SessionDevice&) const = default;
};

// "devices": the discovered Chromecasts, then the app's own player when it
// offers one (see Session::SetLocalPlayerAvailable). selectedReceiverId is "" when nothing is
// selected.
struct DevicesState
{
    std::vector<SessionDevice> devices;
    bool discovering = false;
    bool discoveryFailed = false;
    std::string selectedReceiverId;

    bool operator==(const DevicesState&) const = default;
};

// "nowPlaying": what this session last started and what the selected TV
// reports.
//
// state: "none" (nothing started, no TV status), "starting" (the stream is
// being prepared), "loading" (sent to the TV, waiting for its answer),
// "buffering", "playing", "paused", "idle", "unreachable", or "local" (the
// app's own player: AirPlay on macOS, the player window on Windows and
// Linux). tvState is the TV's own state, "" without a
// status.
//
// startWait*UnixMs: while a fresh conversion gets its head start before the
// stream is handed over (0 otherwise), for a progress bar.
//
// localStreamUrl: the HLS stream the app's own player plays, from
// localStartSeconds. localPlaybackId changes with each new one, so the
// player loads it even when it's the same file again. localFullScreen: a
// paired Mango pushed it, so the player
// opens full screen on its own.
//
// shouldPreventSleep: something is being served or about to be; the app
// keeps the computer awake while it's set.
struct NowPlayingState
{
    std::string state = "none";
    std::string target;
    std::string deviceId;
    std::string fastHash;
    std::string title;
    int audioTrackId = -1;
    int subtitleTrackId = -1;
    std::string tvState;
    std::string tvMediaTitle;
    std::string tvAppDisplayName;
    double positionSeconds = 0.0;
    double durationSeconds = 0.0;
    bool isFromThisServer = false;
    bool commandInFlight = false;
    std::int64_t startWaitBeginUnixMs = 0;
    std::int64_t startWaitEndUnixMs = 0;
    std::string localStreamUrl;
    double localStartSeconds = 0.0;
    std::uint64_t localPlaybackId = 0;
    bool localFullScreen = false;
    // A command for the app's player - from a paired Mango controlling the
    // playback it pushed, or a skip over an intro or credits: localCommand
    // "play", "pause", "seek" (to localCommandSeconds) or "stop", applied
    // once per localCommandId.
    std::uint64_t localCommandId = 0;
    std::string localCommand;
    double localCommandSeconds = 0.0;
    bool shouldPreventSleep = false;

    bool operator==(const NowPlayingState&) const = default;
};

// "autoplay": the next video of the section playing now (nextFastHash ""
// when there's none, with noNextReason "noSection" or "lastInSection"), and
// the countdown to it once the current one finished.
struct AutoplayState
{
    std::string sectionId;
    std::string nextFastHash;
    std::string nextTitle;
    std::string noNextReason;
    bool countdownActive = false;
    std::int64_t countdownDeadlineUnixMs = 0;

    bool operator==(const AutoplayState&) const = default;
};

// "settings". librarySortOrder is "name" or "dateAdded".
struct SettingsState
{
    std::string videoTranscodeMode = "automatic";
    std::string encodingPreset = "1080p";
    bool autoplayNextInFolder = true;
    bool listenOnlyWhileStreaming = true;
    // "One video at a time", see Engine::GetOneStreamAtATime.
    bool oneStreamAtATime = false;
    // "Skip intros and end credits in folders automatically", see
    // Engine::GetSkipIntrosAndCredits.
    bool skipIntrosAndCredits = false;
    // "Share library with TVs (DLNA)", see Engine::GetDlnaServerEnabled.
    bool dlnaServerEnabled = false;
    // What this Mango's own device list looks for (Session::
    // SetDeviceKindEnabled): Chromecasts, DLNA TVs, and the app's own
    // player. A paired Mango's devices are always listed.
    bool searchChromecast = true;
    bool searchDlna = true;
    bool showLocalPlayer = true;
    std::string librarySortOrder = "dateAdded";

    // Debug-level log lines (applies at the next launch).
    bool logDebug = false;
    // The apps send some notices as system notifications while their window
    // isn't active (see SessionNotice::systemNotification).
    bool showSystemNotifications = false;

    // Track preferences (see TrackPreferences): canonical language codes,
    // best first, and one of "off", "foreignAudioOnly", "always",
    // "forcedOnly".
    std::vector<std::string> audioLanguages;
    std::string subtitleMode = "foreignAudioOnly";
    std::vector<std::string> subtitleLanguages;

    bool operator==(const SettingsState&) const = default;
};

// Named values an app puts into a notice's text (a file name, a TV's name,
// an error code). See NoticeCode in Notices.hpp for each code's params.
using NoticeParams = std::map<std::string, std::string>;

// One message for the user: an event, shown once. severity is "info", "warning" or
// "error", from the catalog (Notices.hpp). fastHash is the file it's about,
// "" for none. time is UTC, "2026-11-19T21:04:11Z". systemNotification: the
// app may send it as a system notification while its window isn't active.
// The apps turn code and params into text.
struct SessionNotice
{
    std::uint64_t noticeId = 0;
    std::string code;
    std::string severity;
    NoticeParams params;
    std::string fastHash;
    std::string time;
    bool systemNotification = false;

    bool operator==(const SessionNotice&) const = default;
};

// "notice": the last 10 notices, newest last. noticeId increases with each,
// so an app shows every notice above the last one it showed, and none is lost
// between two notifications.
struct NoticeState
{
    std::vector<SessionNotice> notices;

    bool operator==(const NoticeState&) const = default;
};

// Each SessionPart's struct, in SessionPart order (see Session::Get).
using SessionPartTypes = std::tuple<ServerStatus, LibraryState, TranscodeStatus, DevicesState, NowPlayingState,
    AutoplayState, SettingsState, NoticeState>;
static_assert(std::tuple_size_v<SessionPartTypes> == static_cast<std::size_t>(SessionPart::Count));

template <SessionPart part>
using SessionPartType = std::tuple_element_t<static_cast<std::size_t>(part), SessionPartTypes>;

namespace detail
{
template <typename T, std::size_t index = 0>
consteval SessionPart PartOf()
{
    if constexpr (std::is_same_v<T, std::tuple_element_t<index, SessionPartTypes>>)
    {
        return static_cast<SessionPart>(index);
    }
    else
    {
        return PartOf<T, index + 1>();
    }
}
}  // namespace detail

// The part whose struct T is.
template <typename T>
inline constexpr SessionPart kSessionPartOf = detail::PartOf<T>();

}  // namespace mango
