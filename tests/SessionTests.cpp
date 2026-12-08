// mango::Session against FakeSessionBackend: the flows moved from the apps,
// plus its pure parts — sections, autoplay bookkeeping, track carry-over, coalescing.

#include <atomic>
#include <chrono>
#include <glaze/glaze.hpp>
#include <thread>

#include "FakeSessionBackend.hpp"
#include "session/ChangeNotifier.hpp"
#include "session/library/FolderAutoplay.hpp"
#include "pipeline/library/LibrarySections.hpp"
#include "session/notices/NoticeList.hpp"
#include "session/notices/Notices.hpp"
#include "session/playback/DirectFallbackWatch.hpp"
#include "session/Session.hpp"
#include "TestCheck.hpp"

using namespace mango;
using namespace std::chrono_literals;

namespace
{

constexpr auto kFolderSection = "folder:f1/";
constexpr auto kDevice = "10.0.0.5:8009";

bool WaitUntil(const std::function<bool()>& condition, std::chrono::milliseconds timeout = 3s)
{
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end)
    {
        if (condition())
        {
            return true;
        }
        std::this_thread::sleep_for(5ms);
    }
    return condition();
}

template <typename T>
T Part(const Session& session)
{
    return session.Get<T>();
}

LibraryEntry Entry(const std::string& fastHash, const std::string& title, std::int64_t addedAt,
    const std::string& folderPath = "", bool manual = false)
{
    LibraryEntry entry;
    entry.fastHash = fastHash;
    entry.title = title;
    entry.addedAtUnixSeconds = addedAt;
    entry.addedManually = manual;
    entry.durationSeconds = 6000;
    entry.defaultAudioTrackId = 1;
    entry.subtitleTracks = {{3, "en", "", false, {}}, {4, "ru", "", false, {}}};
    if (!manual)
    {
        entry.folderLocations = {{"f1", folderPath.empty() ? title : folderPath + "/" + title, folderPath}};
    }
    return entry;
}

SessionTimings FastTimings()
{
    return SessionTimings{
        .notifyInterval = 5ms,
        .castPollInterval = 30ms,
        .housekeepingInterval = 30ms,
        .libraryRefreshInterval = 5ms,
        .autoplayCountdown = 150ms,
        .directStallTimeout = 300ms,
    };
}

// A session over a folder "Show" with Episode 1..4 (h1..h4), one TV, all
// started and the TV selected.
struct Fixture
{
    FakeSessionBackend* fake = nullptr;
    std::unique_ptr<Session> session;

    explicit Fixture(bool mediaToolsMissing = false)
    {
        auto backend = std::make_unique<FakeSessionBackend>();
        fake = backend.get();
        fake->mediaToolsMissing = mediaToolsMissing;
        fake->folders = {{"f1", "Show", "/media/Show", 1}};
        for (int i = 1; i <= 4; ++i)
        {
            fake->entries.push_back(Entry("h" + std::to_string(i), "Episode " + std::to_string(i), 100));
        }
        fake->entries[0].resumeStartSeconds = 120;

        session = std::make_unique<Session>(std::move(backend), FastTimings());
        session->Start();
        WaitUntil([this] { return Devices().selectedReceiverId == kDevice && !Library().entries.empty(); });
    }

    DevicesState Devices() const { return Part<DevicesState>(*session); }
    LibraryState Library() const { return Part<LibraryState>(*session); }
    NowPlayingState NowPlaying() const { return Part<NowPlayingState>(*session); }
    TranscodeStatus Transcode() const { return Part<TranscodeStatus>(*session); }
    AutoplayState Autoplay() const { return Part<AutoplayState>(*session); }
    // The newest notice; an empty one before the first.
    SessionNotice Notice() const
    {
        const auto notices = Part<NoticeState>(*session).notices;
        return notices.empty() ? SessionNotice{} : notices.back();
    }
    std::vector<SessionNotice> Notices() const { return Part<NoticeState>(*session).notices; }
    SettingsState Settings() const { return Part<SettingsState>(*session); }

    void SetTv(CastPlaybackState state, const std::string& fastHash, double position, std::optional<IdleReason> idleReason = std::nullopt)
    {
        auto lock = fake->Lock();
        fake->tvStatus = CastPlaybackStatus{.state = state,
            .currentTimeSeconds = position,
            .durationSeconds = 6000,
            .isFromThisServer = true,
            .fastHash = fastHash,
            .idleReason = idleReason};
    }

    bool HasCall(const std::string& call) const
    {
        return std::ranges::contains(fake->Calls(), call);
    }

    // Plays fastHash from the folder section and waits until the TV is
    // seen playing it.
    void PlayAndWatch(const std::string& fastHash)
    {
        session->Play(fastHash, kFolderSection);
        WaitUntil([&] { return fake->CountCalls("load " + fastHash) > 0; });
        SetTv(CastPlaybackState::Playing, fastHash, 100);
        WaitUntil([&] { return NowPlaying().state == "playing" && NowPlaying().fastHash == fastHash; });
        // One more poll, so the end detector has seen it playing.
        std::this_thread::sleep_for(80ms);
    }
};

// ---- Pure parts ------------------------------------------------------------

void SectionNameOrder()
{
    Check(LibrarySections::CompareNames("Episode 2", "Episode 10") < 0, "digit runs compare by value");
    Check(LibrarySections::CompareNames("episode 1", "Episode 1") == 0, "case doesn't matter");
    Check(LibrarySections::CompareNames("Ep 007", "Ep 7") == 0, "leading zeros don't matter");
    Check(LibrarySections::CompareNames("Abc", "Abcd") < 0, "a prefix comes first");
}

void SectionLayout()
{
    const std::vector<LibraryEntry> entries = {
        Entry("m1", "Manual", 50, "", true),
        Entry("a", "Episode 10", 10),
        Entry("b", "Episode 2", 30),
        Entry("c", "Extra", 20, "Season 1"),
    };
    const std::vector<LibraryFolderEntry> folders = {{"f1", "Show", "/media/Show", 1}};

    const auto byName = LibrarySections::Build(entries, folders, LibrarySections::SortOrder::Name);
    Check(byName.size() == 3, "manual, folder and subfolder sections");
    Check(byName.size() == 3 && byName[0].sectionId == "manual" && byName[1].sectionId == "folder:f1/" &&
              byName[2].sectionId == "folder:f1/Season 1",
        "sections in tree order");
    Check(byName.size() == 3 && byName[1].fastHashes == std::vector<std::string>{"b", "a"}, "videos by name");
    Check(byName.size() == 3 && byName[2].parentSectionId == "folder:f1/" &&
              byName[2].breadcrumb == std::vector<std::string>{"Show", "Season 1"},
        "subfolder breadcrumb and parent");

    const auto byDate = LibrarySections::Build(entries, folders, LibrarySections::SortOrder::DateAdded);
    Check(byDate.size() == 3 && byDate[1].fastHashes == std::vector<std::string>{"b", "a"}, "newest first");
    Check(LibrarySections::NextFastHash(byName, "folder:f1/", "b") == "a", "next in the section");
    Check(!LibrarySections::NextFastHash(byName, "folder:f1/", "a"), "nothing after the last");
}

void AutoplayBookkeeping()
{
    FolderAutoplay autoplay;
    autoplay.Request("h1", "folder:f1/", false);
    autoplay.StreamStarted("h1");
    const int token = autoplay.Token();
    Check(!autoplay.AwaitsEnd("h1", token), "no end before it was seen playing");
    autoplay.NotePlaying("h1", token);
    Check(autoplay.AwaitsEnd("h1", token), "an end after playing counts");
    Check(!autoplay.AwaitsEnd("h1", token - 1), "a status from before the start doesn't");
    autoplay.MarkEndHandled();
    Check(!autoplay.AwaitsEnd("h1", token), "only the first end counts");

    autoplay.Request("h2", "folder:f1/", true);
    Check(autoplay.NoteUnreadable() && autoplay.NoteUnreadable() && !autoplay.NoteUnreadable(),
        "the chain stops after three unreadable files");
    autoplay.Request("h3", "manual", false);
    Check(autoplay.SectionId().empty(), "Added Manually has no playlist");
}

void NotifierCoalesces()
{
    SessionThread thread;
    ChangeNotifier notifier(thread, 80ms);
    std::mutex mutex;
    std::vector<SessionParts> calls;
    notifier.SetHandler(
        [&](SessionParts parts)
        {
            std::lock_guard lock(mutex);
            calls.push_back(parts);
        });

    const auto count = [&]
    {
        std::lock_guard lock(mutex);
        return calls.size();
    };

    notifier.Mark(SessionPart::Library);
    WaitUntil([&] { return count() == 1; });
    notifier.Mark(SessionPart::Devices);
    notifier.Mark(SessionPart::Settings);
    notifier.Mark(SessionPart::Devices);
    std::this_thread::sleep_for(30ms);
    Check(count() == 1, "no second call within the interval");
    WaitUntil([&] { return count() == 2; });

    std::lock_guard lock(mutex);
    Check(calls.size() == 2 && calls[1] == (SessionParts(SessionPart::Devices) | SessionPart::Settings),
        "one call with every part marked since");
    thread.Stop();
}

// ---- Flows -----------------------------------------------------------------

void PlayStartsAndCasts()
{
    Fixture f;
    f.session->Play("h1", kFolderSection);
    Check(WaitUntil([&] { return f.HasCall("load h1 start=120 sub=-1"); }), "cast from the resume point");
    Check(f.HasCall("initiate h1 audio=auto sub=auto"), "no pick: the engine picks both");
    Check(f.NowPlaying().fastHash == "h1" && f.NowPlaying().target == "chromecast", "now playing h1 on the TV");

    Check(f.Library().trackChoices.empty(), "nothing pending: the engine's history has the tracks");
    Check(f.Autoplay().nextFastHash == "h2", "up next is the following episode");
}

void FreshConversionWaitsReusedDoesNot()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->startedNewTranscode = true;
        f.fake->streamStartDelayMs = 10000;
    }
    f.session->Play("h1", kFolderSection);
    Check(WaitUntil([&] { return f.NowPlaying().startWaitEndUnixMs > 0; }), "a fresh conversion gets a head start");
    Check(f.NowPlaying().state == "starting", "shown as starting");
    std::this_thread::sleep_for(50ms);
    Check(f.fake->CountCalls("load") == 0, "not cast while waiting");

    f.session->Play("h2", kFolderSection);
    std::this_thread::sleep_for(30ms);
    Check(f.fake->CountCalls("initiate h2") == 0, "a Play while one is starting is ignored");

    {
        auto lock = f.fake->Lock();
        f.fake->streamStartReady = true;
    }
    std::this_thread::sleep_for(50ms);
    Check(f.fake->CountCalls("load") == 0, "ready, but no event yet: still waiting");
    f.fake->NotifyTranscodeChanged();
    Check(WaitUntil([&] { return f.HasCall("load h1 start=120 sub=-1"); }), "cast once the first segments are ready");

    {
        auto lock = f.fake->Lock();
        f.fake->startedNewTranscode = false;
        f.fake->streamStartReady = false;
    }
    f.session->Play("h2", kFolderSection);
    Check(WaitUntil([&] { return f.fake->CountCalls("load h2") == 1; }, 500ms), "a reused conversion is cast at once");
}

void SubtitleSwitchesInPlace()
{
    Fixture f;
    f.PlayAndWatch("h1");
    f.session->SelectSubtitleTrack(3);
    Check(WaitUntil([&] { return f.HasCall("subtitle h1 3"); }), "switched on the TV");
    Check(WaitUntil([&] { return f.NowPlaying().subtitleTrackId == 3; }), "now playing shows the track");
    Check(f.fake->CountCalls("load h1") == 1, "not reloaded");

    {
        auto lock = f.fake->Lock();
        f.fake->subtitleSwitchResult = CastCommandResult::TrackNotAvailable;
    }
    f.SetTv(CastPlaybackState::Playing, "h1", 300);
    std::this_thread::sleep_for(80ms);
    f.session->SelectSubtitleTrack(4);
    Check(WaitUntil([&] { return f.HasCall("load h1 start=300 sub=4"); }), "otherwise reloaded where the TV is");
}

void StartFailureShowsNotice()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->initiateErrors["h1"] = "noVideoEncoder";
    }
    f.session->Play("h1", kFolderSection);
    Check(WaitUntil([&] { return f.Notice().code == "streamStartFailed"; }), "a notice for the failure");
    const auto notice = f.Notice();
    Check(notice.params.at("error") == "noVideoEncoder" && notice.params.at("title") == "Episode 1" &&
              notice.fastHash == "h1" && notice.noticeId > 0,
        "with the reason and file");
    Check(notice.severity == "error" && !notice.time.empty(), "an error, with its time");
    Check(f.fake->CountCalls("load") == 0, "nothing cast");
    Check(f.fake->CountCalls("initiate h2") == 0, "a Play's failure doesn't skip ahead");
}

void SeekToTheEndReportsFirst()
{
    Fixture f;
    f.PlayAndWatch("h1");
    f.session->Seek(5990);
    Check(WaitUntil([&] { return f.HasCall("report h1 5990"); }), "the seek position is reported");

    const auto calls = f.fake->Calls();
    const auto seek = std::ranges::find(calls, "seek 5990");
    const auto report = std::ranges::find(calls, "report h1 5990");
    Check(seek != calls.end() && report != calls.end() && seek < report, "right after the seek");
}

void FinishedStartsNextAfterCountdown()
{
    Fixture f;
    f.PlayAndWatch("h1");
    f.SetTv(CastPlaybackState::Idle, "", 6000, IdleReason::Finished);
    Check(WaitUntil([&] { return f.Autoplay().countdownActive; }), "the countdown starts");
    Check(f.Autoplay().nextFastHash == "h2", "to the next episode");
    Check(f.Notice().code == "playbackFinished", "the end is a notice");
    Check(f.Notice().systemNotification && f.Notice().params.at("title") == "Episode 1", "for the system too");
    Check(WaitUntil([&] { return f.fake->CountCalls("initiate h2") == 1; }), "the next one starts when it ends");
    Check(f.HasCall("initiate h2 audio=auto sub=auto"), "no picks sent: folder memory carries the season");
}

void CancelAndNow()
{
    Fixture f;
    f.PlayAndWatch("h1");
    f.SetTv(CastPlaybackState::Idle, "", 6000, IdleReason::Finished);
    WaitUntil([&] { return f.Autoplay().countdownActive; });
    f.session->CancelAutoplay();
    Check(WaitUntil([&] { return !f.Autoplay().countdownActive; }), "Cancel stops the countdown");
    std::this_thread::sleep_for(250ms);
    Check(f.fake->CountCalls("initiate h2") == 0, "and the chain");

    f.session->PlayNextNow();
    Check(WaitUntil([&] { return f.fake->CountCalls("initiate h2") == 1; }), "Next starts the following one at once");
}

void UnreadableFilesAreSkipped()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->entries.push_back(Entry("h5", "Episode 5", 100));
        for (const auto* hash : {"h2", "h3", "h4", "h5"})
        {
            f.fake->initiateErrors[hash] = "fileUnreadable";
        }
    }
    f.fake->NotifyLibraryChanged();
    WaitUntil([&] { return f.Library().entries.size() == 5; });
    f.PlayAndWatch("h1");
    f.SetTv(CastPlaybackState::Idle, "", 6000, IdleReason::Finished);

    Check(WaitUntil([&] { return f.fake->CountCalls("initiate h4") == 1; }), "unreadable files are skipped");
    std::this_thread::sleep_for(100ms);
    Check(f.fake->CountCalls("initiate h2") == 1 && f.fake->CountCalls("initiate h3") == 1, "one try each");
    Check(f.fake->CountCalls("initiate h5") == 0, "the chain stops after three");
}

void OneCastCommandAtATime()
{
    Fixture f;
    f.PlayAndWatch("h1");
    f.fake->HoldCommands(true);
    f.session->PlayPause();
    WaitUntil([&] { return f.NowPlaying().commandInFlight; });
    f.session->PlayPause();
    f.session->Seek(10);
    f.session->Seek(20);
    std::this_thread::sleep_for(50ms);
    f.fake->HoldCommands(false);

    Check(WaitUntil([&] { return f.HasCall("seek 20"); }), "the latest seek goes out after the command");
    std::this_thread::sleep_for(50ms);
    Check(f.fake->CountCalls("pause") == 1, "a second command in flight is ignored");
    Check(f.fake->CountCalls("seek") == 1, "earlier seeks are dropped");
    Check(WaitUntil([&] { return !f.NowPlaying().commandInFlight; }), "and nothing is in flight afterwards");
}

void StopIsNeverAnEnd()
{
    Fixture f;
    f.PlayAndWatch("h1");
    f.session->Stop();
    Check(WaitUntil([&] { return f.HasCall("stop"); }), "Stop is sent");
    const auto calls = f.fake->Calls();
    const auto told = std::ranges::find(calls, "stoppedByUser h1");
    Check(told != calls.end() && told < std::ranges::find(calls, "stop"), "the engine is told before the command");
}

void SettingsChangedElsewhereShow()
{
    Fixture f;
    std::atomic<int> settingsChanges = 0;
    f.session->SetChangedHandler(
        [&](SessionParts parts)
        {
            if (parts.Has(SessionPart::Settings))
            {
                ++settingsChanges;
            }
        });

    f.fake->ChangeSettingElsewhere("4k");
    Check(WaitUntil([&] { return Part<SettingsState>(*f.session).encodingPreset == "4k"; }),
        "a setting changed elsewhere shows up");
    Check(WaitUntil([&] { return settingsChanges > 0; }), "and the handler is told");

    f.session->SetSortOrder("name");
    Check(WaitUntil([&] { return Part<SettingsState>(*f.session).librarySortOrder == "name"; }),
        "the sort order is a setting");
    Check(f.fake->ReadSessionSetting("librarySortOrder") == "name", "kept by the engine");
}

void RestoresWhatTheTvPlays()
{
    Fixture f;
    f.SetTv(CastPlaybackState::Playing, "h2", 300);
    Check(WaitUntil([&] { return f.NowPlaying().fastHash == "h2"; }), "the TV's file is taken back after a relaunch");
    Check(WaitUntil([&] { return f.HasCall("report h2 300"); }), "its progress is reported again");
    Check(f.Autoplay().sectionId == kFolderSection && f.Autoplay().nextFastHash == "h3", "its folder is the playlist");
}

void DeviceSelectionIsRemembered()
{
    Fixture f;
    Check(f.fake->ReadSessionSetting("lastUsedDevice") == kDevice, "the picked device is remembered");
    f.session->SelectDevice("");
    Check(WaitUntil([&] { return f.Devices().selectedReceiverId.empty(); }), "nothing selected");
    f.session->SelectDevice("1.2.3.4:1");
    std::this_thread::sleep_for(30ms);
    Check(f.Devices().selectedReceiverId.empty(), "an unknown device isn't selected");
    f.session->SetLocalPlayerAvailable("airplay", "AirPlay");
    f.session->RefreshDevices();
    Check(WaitUntil([&] { return f.Devices().devices.size() == 2 && f.Devices().selectedReceiverId == kDevice; }),
        "rediscovery picks the last used device, AirPlay is listed");
}

// "Skip intros and end credits": once on, the TV jumps over the intro when
// it plays into it, once the conversion has got past it; once per
// playback.
void SkipsTheIntroOnTheTv()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->entries[1].intro = SkipRange{150.0, 240.0};
        f.fake->transcode = TranscodeStatus{.fastHash = "h2", .percent = 1.0, .error = ""};
    }
    f.fake->NotifyTranscodeChanged();
    f.fake->NotifyLibraryChanged();
    Check(WaitUntil([&] { return f.Library().entries.size() == 4 && f.Library().entries[1].intro.has_value(); }),
        "the entry has its intro");
    f.PlayAndWatch("h2");
    f.SetTv(CastPlaybackState::Playing, "h2", 160);
    std::this_thread::sleep_for(100ms);
    Check(!f.HasCall("seek 240"), "setting off: nothing skipped");

    f.session->SetSkipIntrosAndCredits(true);
    Check(WaitUntil([&] { return f.Settings().skipIntrosAndCredits; }), "the setting is on");
    std::this_thread::sleep_for(100ms);
    Check(!f.HasCall("seek 240"), "converted only to 60 s: not yet");

    {
        auto lock = f.fake->Lock();
        f.fake->transcode.percent = 5.0;
    }
    f.fake->NotifyTranscodeChanged();
    Check(WaitUntil([&] { return f.HasCall("seek 240"); }), "converted to 300 s: to the intro's end");
    std::this_thread::sleep_for(100ms);
    Check(f.fake->CountCalls("seek 240") == 1, "only once");
}

// The intro is found while it already plays: the range reaches the session
// through the library change, and the next poll still inside it skips.
void SkipsAnIntroFoundWhilePlaying()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->transcode = TranscodeStatus{.fastHash = "h2", .percent = 100.0, .error = ""};
    }
    f.fake->NotifyTranscodeChanged();
    f.session->SetSkipIntrosAndCredits(true);
    Check(WaitUntil([&] { return f.Settings().skipIntrosAndCredits; }), "the setting is on");
    f.PlayAndWatch("h2");
    f.SetTv(CastPlaybackState::Playing, "h2", 160);
    std::this_thread::sleep_for(100ms);
    Check(!f.HasCall("seek 240"), "no intro known yet: nothing skipped");

    {
        auto lock = f.fake->Lock();
        f.fake->entries[1].intro = SkipRange{150.0, 240.0};
    }
    f.fake->NotifyLibraryChanged();
    Check(WaitUntil([&] { return f.HasCall("seek 240"); }), "found mid-intro: to the intro's end");
}

// Windows and Linux: "This PC" plays over HLS with its own device key, and
// reports like AirPlay.
void LocalPlayerPlaysHls()
{
    Fixture f;
    f.session->SetLocalPlayerAvailable("local", "This PC");
    Check(WaitUntil([&] { return f.Devices().devices.size() == 2; }), "This PC is listed");
    Check(f.Devices().devices.back().receiverId == "local" && f.Devices().devices.back().name == "This PC",
        "as kind local");
    f.session->SelectDevice("local");
    Check(WaitUntil([&] { return f.Devices().selectedReceiverId == "local"; }), "selected");

    f.session->Play("h1", kFolderSection);
#if defined(_WIN32)
    const std::string key = "local:windows";
#else
    const std::string key = "local:linux";
#endif
    Check(WaitUntil([&] { return f.HasCall("initiate h1 audio=auto sub=auto hls device=" + key); }),
        "HLS with the local player's key");
    Check(WaitUntil([&] { return !f.NowPlaying().localStreamUrl.empty(); }), "the player gets the stream");
    Check(f.NowPlaying().target == "local" && f.NowPlaying().state == "local" && !f.NowPlaying().localFullScreen,
        "now playing on the local player, not full screen");

    f.session->ReportLocalPlayback(200, false);
    Check(WaitUntil([&] { return f.HasCall("report h1 200"); }), "progress reported");

    f.session->SetLocalPlayerAvailable("", "");
    Check(WaitUntil([&] { return f.Devices().devices.size() == 1 && f.Devices().selectedReceiverId == kDevice; }),
        "taken away: back to the TV");
}

// The settings' device switches: a kind switched off leaves the list (and
// the selection moves on), isn't searched for, and comes back when on.
void DeviceKindsCanBeSwitchedOff()
{
    Fixture f;
    f.session->SetLocalPlayerAvailable("local", "This PC");
    Check(WaitUntil([&] { return f.Devices().devices.size() == 2; }), "the TV and This PC are listed");

    f.session->SetDeviceKindEnabled("chromecast", false);
    Check(WaitUntil([&] { return f.Devices().devices.size() == 1 && f.Devices().selectedReceiverId == "local"; }),
        "Chromecast off: the TV leaves, This PC is picked");
    Check(!f.Settings().searchChromecast, "saved in the settings");
    f.session->RefreshDevices();
    std::this_thread::sleep_for(30ms);
    Check(f.Devices().devices.size() == 1, "a rescan doesn't bring it back");

    f.session->SetDeviceKindEnabled("localPlayer", false);
    Check(WaitUntil([&] { return f.Devices().devices.empty() && f.Devices().selectedReceiverId.empty(); }),
        "This PC off too: nothing to pick");

    f.session->SetDeviceKindEnabled("chromecast", true);
    Check(WaitUntil([&] { return f.Devices().devices.size() == 1 && f.Devices().selectedReceiverId == kDevice; }),
        "Chromecast on: found again and picked");
}

// The selected TV's TXT id picks its entry in device-profiles.json.
void StreamStartCarriesDeviceKey()
{
    Fixture f;
    f.session->Play("h1", kFolderSection);
    Check(WaitUntil([&] { return f.HasCall("initiate h1 audio=auto sub=auto"); }), "a TV without a key starts without one");

    {
        auto lock = f.fake->Lock();
        f.fake->devices[0].profileKey = "chromecast:abc";
    }
    f.session->RefreshDevices();
    std::this_thread::sleep_for(50ms);
    f.session->Play("h2", kFolderSection);
    Check(WaitUntil([&] { return f.HasCall("initiate h2 audio=auto sub=auto device=chromecast:abc"); }),
        "the TV's key is passed to the stream start");
}

// The stream is filed under the selected TV: its TXT id, or its IP
// without one (see StreamFolders).
void StreamStartCarriesStreamDevice()
{
    Fixture f;
    f.session->Play("h1", kFolderSection);
    Check(WaitUntil([&] { return f.HasCall("initiate h1 audio=auto sub=auto"); }), "the stream starts");
    {
        auto lock = f.fake->Lock();
        Check(f.fake->lastStreamDevice ==
                  StreamDevice{.kind = "chromecast", .id = "10.0.0.5", .name = "Living Room"},
            "a TV without a TXT id is filed by IP");
        f.fake->devices[0].profileKey = "chromecast:abc123";
    }
    f.session->RefreshDevices();
    std::this_thread::sleep_for(50ms);
    f.session->Play("h2", kFolderSection);
    Check(WaitUntil([&] { return f.HasCall("initiate h2 audio=auto sub=auto device=chromecast:abc123"); }), "the second stream starts");
    auto lock = f.fake->Lock();
    Check(f.fake->lastStreamDevice == StreamDevice{.kind = "chromecast", .id = "abc123", .name = "Living Room"},
        "a TV with a TXT id is filed by it");
}

// The session takes how to play from the device, not from its kind: a
// kind it has never heard of plays like a Chromecast when it says so.
void AnyDeviceKindPlays()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->devices = {{.receiverId = "tv-1", .kind = "otherkind", .name = "Other TV", .profileKey = "otherkind:1"}};
    }
    f.session->RefreshDevices();
    Check(WaitUntil([&] { return f.Devices().selectedReceiverId == "tv-1"; }), "the other kind is listed and picked");

    f.session->Play("h1", kFolderSection);
    Check(WaitUntil([&] { return f.HasCall("load h1 start=120 sub=-1"); }), "loaded on it");
    Check(f.HasCall("initiate h1 audio=auto sub=auto device=otherkind:1"), "with its own device key");
    Check(WaitUntil([&] { return f.NowPlaying().target == "otherkind"; }), "now playing names its kind");
}

// ---- Chosen tracks --------

// A card pick is pending until Play, which sends only that kind.
void CardPickSendsOnlyThatKind()
{
    Fixture f;
    f.session->SelectTracks("h2", 1, 4);
    Check(WaitUntil([&] { return f.Library().trackChoices.size() == 1; }), "the card shows the pending pick");
    const auto shown = f.Library().trackChoices.front();
    Check(shown.fastHash == "h2" && shown.audioTrackId == 1 && shown.subtitleTrackId == 4,
        "the picked subtitle over the default audio");
    Check(f.fake->CountCalls("initiate") == 0, "a pick on a card that isn't playing starts nothing");

    f.session->Play("h2", kFolderSection);
    Check(WaitUntil([&] { return f.HasCall("initiate h2 audio=auto sub=4"); }), "only the picked kind is chosen");
    Check(WaitUntil([&] { return f.HasCall("load h2 start=0 sub=4"); }), "the TV gets the stream's subtitle");
    Check(WaitUntil([&] { return f.Library().trackChoices.empty(); }), "the pick is cleared once it plays");
}

// Play's own chosen tracks win over the card's.
void PlayChosenTracksWin()
{
    Fixture f;
    f.session->SelectTracks("h1", 1, 4);
    WaitUntil([&] { return !f.Library().trackChoices.empty(); });
    f.session->Play("h1", kFolderSection, std::nullopt, TrackRequest{2, -1});
    Check(WaitUntil([&] { return f.HasCall("initiate h1 audio=2 sub=-1"); }), "chosen on the command line");
}

// Switching on the playing stream sends the new track and the playing one.
void SwitchOnPlayingSendsBoth()
{
    Fixture f;
    f.PlayAndWatch("h1");
    f.session->SelectSubtitleTrack(3);
    Check(WaitUntil([&] { return f.HasCall("initiate h1 audio=1 sub=3"); }), "the playing audio goes as chosen");

    f.session->SelectTracks("h1", 2, 3);
    Check(WaitUntil([&] { return f.HasCall("initiate h1 audio=2 sub=3"); }), "a card switch on the playing file too");
}

// Preferences go to the backend, and the cards are refreshed.
void PreferenceCommands()
{
    Fixture f;
    const auto before = f.fake->CountCalls("initiate");
    f.session->SetAudioLanguages({"jpn", "eng"});
    f.session->SetSubtitleMode(SubtitleMode::always);
    f.session->SetSubtitleLanguages({"eng"});
    f.session->ForgetFolderTracks();
    Check(WaitUntil([&] { return f.HasCall("forgetFolderTracks"); }), "forget goes to the engine");
    Check(f.HasCall("subtitleMode always"), "the mode goes to the engine");
    const auto settings = Part<SettingsState>(*f.session);
    Check(settings.subtitleMode == "always" && settings.subtitleLanguages == std::vector<std::string>{"eng"} &&
              settings.audioLanguages == std::vector<std::string>{"jpn", "eng"},
        "the settings show the preferences");
    Check(f.fake->CountCalls("initiate") == before, "nothing plays");
}

// ---- Notices ---------------------------------------------------------------

void EveryCodeHasACatalogEntry()
{
    for (const auto code : {NoticeCode::StreamStartFailed, NoticeCode::DeviceUnreachable,
             NoticeCode::PlaybackFinished, NoticeCode::PlaybackStopped, NoticeCode::FileNotAdded,
             NoticeCode::SettingsFileReset, NoticeCode::Paired, NoticeCode::PairingFailed,
             NoticeCode::PeerConnectionFailed, NoticeCode::SettingsNotApplied,
             NoticeCode::RemoteStreamStarted, NoticeCode::StreamStoppedByPeer, NoticeCode::FfmpegMissing})
    {
        Check(Notices::Find(code) != nullptr, std::format("{} is in the catalog", code));
    }
    Check(Notices::Find("discoveryFailed") == nullptr, "discovery failure is state, not a notice");
    Check(Notices::Find(NoticeCode::SettingsFileReset)->severity == NoticeSeverity::Warning, "a reset is a warning");
}

void NoticeListKeepsTheLastTen()
{
    NoticeList list(30s);
    const auto now = NoticeList::Clock::now();
    for (int i = 0; i < 12; ++i)
    {
        list.Add(NoticeCode::FileNotAdded, {{"path", std::to_string(i)}}, "", now);
    }
    const auto& notices = list.State().notices;
    Check(notices.size() == 10, "ten kept");
    Check(notices.front().params.at("path") == "2" && notices.back().params.at("path") == "11", "newest last");
    Check(notices.back().noticeId == 12, "ids keep counting");
    Check(list.Add("noSuchCode", {}, "", now) == nullptr, "an unknown code isn't added");
}

void NoticeRepeatsCollapse()
{
    NoticeList list(30s);
    const auto now = NoticeList::Clock::now();
    const NoticeParams params{{"title", "Movie"}};
    Check(list.Add(NoticeCode::PlaybackFinished, params, "h1", now) != nullptr, "the first is added");
    Check(list.Add(NoticeCode::PlaybackFinished, params, "h1", now + 10s) == nullptr, "a repeat isn't");
    Check(list.Add(NoticeCode::PlaybackFinished, params, "h2", now + 10s) != nullptr, "another file is");
    Check(list.Add(NoticeCode::PlaybackFinished, params, "h1", now + 31s) != nullptr, "after the window it is");

    const NoticeParams file{{"file", "device-profiles.json"}, {"backup", "device-profiles.json.invalid"}};
    Check(list.Add(NoticeCode::SettingsFileReset, file, "", now) != nullptr, "a reset is added");
    Check(list.Add(NoticeCode::SettingsFileReset, file, "", now + 1h) == nullptr, "once per launch");
}

void MissingFfmpegIsANotice()
{
    Fixture f(true);
    Check(WaitUntil([&] { return f.Notices().size() == 1; }), "shown after start");
    const auto notices = f.Notices();
    Check(!notices.empty() && notices[0].code == "ffmpegMissing" && notices[0].severity == "error",
        "an ffmpegMissing error");

    Fixture withTools;
    Check(withTools.Notices().empty(), "not shown when ffmpeg is there");
}

void TwoNoticesInOneWindowBothArrive()
{
    Fixture f;
    f.fake->ResetFile("device-profiles.json");
    f.fake->ResetFile("stream-profiles.json");
    Check(WaitUntil([&] { return f.Notices().size() == 2; }), "both are kept");

    const auto notices = f.Notices();
    Check(notices[0].code == "settingsFileReset" && notices[0].severity == "warning", "a warning");
    Check(notices[0].params.at("backup") == "device-profiles.json.invalid", "naming the backup");
    Check(notices[0].noticeId + 1 == notices[1].noticeId, "in order");

    f.fake->ResetFile("device-profiles.json");
    std::this_thread::sleep_for(50ms);
    Check(f.Notices().size() == 2, "a file reset again isn't shown again");
}

void RemoteNoticesJoinTheList()
{
    Fixture f;
    f.fake->PostRemoteNotice("streamStoppedByPeer", {{"peer", "Office Mac"}, {"file", "Movie.mkv"}});
    f.fake->PostRemoteNotice("noSuchRemoteCode", {});
    Check(WaitUntil([&] { return f.Notices().size() == 1; }), "the remote notice is listed");

    const auto notices = f.Notices();
    Check(notices[0].code == "streamStoppedByPeer" && notices[0].severity == "warning", "a warning");
    Check(notices[0].systemNotification, "sent as a system notification");
    Check(notices[0].params.at("peer") == "Office Mac", "naming the peer");
    std::this_thread::sleep_for(50ms);
    Check(f.Notices().size() == 1, "an unknown code isn't listed");
}

void AppSettingsCommands()
{
    Fixture f;
    Check(!f.Settings().showSystemNotifications && !f.Settings().logDebug, "the defaults");
    f.session->SetLogDebug(true);
    f.session->SetShowSystemNotifications(true);
    Check(WaitUntil([&] { return f.Settings().logDebug && f.Settings().showSystemNotifications; }),
        "both show in the settings part");
}

// ---- Direct playback's fallback ---------------------------------------------

CastPlaybackStatus Status(CastPlaybackState state, const std::string& fastHash, double position,
    std::optional<IdleReason> idleReason = std::nullopt)
{
    return CastPlaybackStatus{.state = state, .currentTimeSeconds = position, .fastHash = fastHash, .idleReason = idleReason};
}

void DirectWatchVerdicts()
{
    using Watch = DirectFallbackWatch;
    const auto t0 = Watch::Clock::now();
    Watch watch(15s);

    Check(watch.OnStatus(Status(CastPlaybackState::Idle, "", 0, IdleReason::Error), t0) == Watch::Verdict::Watching, "not armed: nothing");

    watch.Arm("r1", 40, t0);
    Check(watch.OnStatus(Status(CastPlaybackState::Buffering, "r1", 40), t0 + 1s) == Watch::Verdict::Watching, "first position");
    Check(watch.OnStatus(Status(CastPlaybackState::Playing, "r1", 44), t0 + 5s) == Watch::Verdict::Playing, "it moved: plays");
    Check(!watch.IsArmed(), "done watching");

    watch.Arm("r1", 40, t0);
    Check(watch.OnStatus(Status(CastPlaybackState::Idle, "", 0, IdleReason::Error), t0 + 1s) == Watch::Verdict::FallBack, "load error");
    Check(watch.ResumeSeconds() == 40, "resumes at the load's start");

    watch.Arm("r1", 40, t0);
    (void)watch.OnStatus(Status(CastPlaybackState::Buffering, "r1", 41), t0 + 1s);
    Check(watch.OnStatus(Status(CastPlaybackState::Buffering, "r1", 41), t0 + 10s) == Watch::Verdict::Watching, "still buffering");
    Check(watch.OnStatus(Status(CastPlaybackState::Buffering, "r1", 41), t0 + 16s) == Watch::Verdict::FallBack, "stalled");
    Check(watch.ResumeSeconds() == 41, "resumes where it got to");

    watch.Arm("r1", 0, t0);
    Check(watch.OnStatus(Status(CastPlaybackState::Playing, "other", 10), t0 + 1s) == Watch::Verdict::Watching, "another file");
    Check(watch.OnStatus(Status(CastPlaybackState::Paused, "r1", 0), t0 + 2s) == Watch::Verdict::Watching, "paused isn't progress");
}

void DirectLoadFallsBackToRelay()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->directServerUrl = "http://10.0.0.9:8080";
    }
    f.SetTv(CastPlaybackState::Idle, "", 0);
    f.session->Play("h1", kFolderSection);
    Check(WaitUntil([&] { return f.HasCall("url http://10.0.0.9:8080/stream/s-h1/index.mpd"); }),
        "the TV gets the peer's own address");

    f.SetTv(CastPlaybackState::Idle, "", 0, IdleReason::Error);
    Check(WaitUntil([&] { return f.fake->CountCalls("relay h1") > 0; }), "a load error asks for the relay");
    Check(WaitUntil([&] { return f.HasCall("url http://10.0.0.2:8080/remote/peer/stream/s-h1/index.mpd"); }),
        "reloaded through the relay");
    Check(f.fake->CountCalls("load h1 start=120") == 2, "at the same position");

    std::this_thread::sleep_for(500ms);
    Check(f.fake->CountCalls("relay h1") == 1, "once per playback");
}

void DirectLoadThatPlaysStays()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->directServerUrl = "http://10.0.0.9:8080";
    }
    f.session->Play("h1", kFolderSection);
    WaitUntil([&] { return f.fake->CountCalls("load h1") > 0; });
    f.SetTv(CastPlaybackState::Playing, "h1", 120);
    std::this_thread::sleep_for(100ms);
    f.SetTv(CastPlaybackState::Playing, "h1", 125);
    std::this_thread::sleep_for(500ms);
    Check(f.fake->CountCalls("relay h1") == 0, "playing direct: no fallback");
}

// ---- Pushing ---------------------------------------------------------------------

const std::string kPeerDevice = "peer:" + std::string(64, 'b') + ":10.0.0.9:8009";

mango::ReceiverDevice PeerDevice()
{
    return {.receiverId = kPeerDevice, .kind = "peer", .name = "Mum's TV · Mum's PC", .start = mango::ReceiverStart::AskPeer};
}

// On A: a paired Mango's TV is a device; Play asks that Mango, and its end
// starts the next episode there.
void PushToPeerDevice()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->peerDevices = {PeerDevice()};
    }
    Check(WaitUntil([&] { return f.Devices().devices.size() == 2; }), "the peer's TV is listed");
    f.session->SelectDevice(kPeerDevice);
    Check(WaitUntil([&] { return f.Devices().selectedReceiverId == kPeerDevice; }), "selected");

    f.session->Play("h1", kFolderSection);
    Check(WaitUntil([&] { return f.HasCall("push h1 start=120 device=" + kPeerDevice); }), "asked to play h1 there");
    Check(f.fake->CountCalls("initiate") == 0, "nothing converts here: the peer starts it");
    Check(WaitUntil([&] { return f.NowPlaying().target == "peer" && f.NowPlaying().fastHash == "h1"; }),
        "now playing on the peer's TV");

    f.SetTv(CastPlaybackState::Playing, "h1", 200);
    std::this_thread::sleep_for(100ms);
    f.SetTv(CastPlaybackState::Idle, "h1", 5990, IdleReason::Finished);
    Check(WaitUntil([&] { return f.HasCall("push h2 start=0 device=" + kPeerDevice); }, 3s),
        "autoplay pushes the next one");
}

void PushToBusyPeer()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->peerDevices = {PeerDevice()};
        f.fake->pushError = "busy";
    }
    WaitUntil([&] { return f.Devices().devices.size() == 2; });
    f.session->SelectDevice(kPeerDevice);
    WaitUntil([&] { return f.Devices().selectedReceiverId == kPeerDevice; });
    f.session->Play("h1", kFolderSection);
    Check(WaitUntil([&] { return f.Notice().code == "pushBusy"; }), "busy: A says the device plays something else");
    Check(f.Notice().params["device"] == "Mum's TV · Mum's PC", "naming it");
}

// The cards follow progress events: housekeeping doesn't ask, so the
// snapshot changes only when an event says so, and then at once.
void TranscodeFollowsEvents()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->transcode = {.fastHash = "h1", .percent = 40.0, .error = {}};
    }
    std::this_thread::sleep_for(100ms);
    Check(f.Transcode().fastHash.empty(), "several housekeeping ticks: unchanged");

    f.fake->NotifyTranscodeChanged();
    Check(WaitUntil([&] { return f.Transcode().fastHash == "h1" && f.Transcode().percent == 40.0; }),
        "an event: changed");
}

// The cards show what converts for the selected device: the app's own
// stream for its TVs, the stream a paired Mango runs here for its devices.
void TranscodeFollowsSelectedDevice()
{
    Fixture f;
    {
        auto lock = f.fake->Lock();
        f.fake->peerDevices = {PeerDevice()};
        f.fake->transcode = {.fastHash = "h1", .percent = 40.0, .error = {}};
        f.fake->peerTranscode = {.fastHash = "h2", .percent = 70.0, .error = {}};
    }
    f.fake->NotifyTranscodeChanged();
    Check(WaitUntil([&] { return f.Transcode().fastHash == "h1"; }), "the app's TV: the app's conversion");

    WaitUntil([&] { return f.Devices().devices.size() == 2; });
    f.session->SelectDevice(kPeerDevice);
    Check(WaitUntil([&] { return f.Transcode().fastHash == "h2" && f.Transcode().percent == 70.0; }),
        "the peer's TV: the peer's conversion here");

    f.session->SelectDevice(kDevice);
    Check(WaitUntil([&] { return f.Transcode().fastHash == "h1"; }), "back to the app's");
}

// On B: a push plays like this side's own Play, and this side's user
// taking over ends it.
void PlayForPeerRuns()
{
    Fixture f;
    std::atomic<int> answers{0};
    std::string error = "unset";
    std::mutex mutex;
    f.session->PlayForPeer("peerA", kDevice, "h2", 30, {}, [&](const std::string& e) {
        std::lock_guard lock(mutex);
        error = e;
        ++answers;
    });
    Check(WaitUntil([&] { return f.HasCall("load h2 start=30 sub=-1"); }), "played on the TV from 30");
    Check(WaitUntil([&] { return answers == 1; }), "answered once");
    {
        std::lock_guard lock(mutex);
        Check(error.empty(), "without an error");
    }
    f.SetTv(CastPlaybackState::Playing, "h2", 40);
    Check(WaitUntil([&] {
        const auto playback = f.session->PeerPlayback("peerA");
        return playback && playback->state == remote::PushState::Playing && playback->entryId == "h2";
    }), "the peer sees it playing");
    Check(!f.session->PeerPlayback("peerB"), "only the peer that pushed");

    f.session->ControlForPeer("peerA", "pause", 0);
    Check(WaitUntil([&] { return f.HasCall("pause"); }), "its control reaches the TV");

    f.session->Play("h3", kFolderSection);
    Check(WaitUntil([&] { return !f.session->PeerPlayback("peerA"); }), "B's user took over: the push ends");
}

void PlayForPeerWhileBusy()
{
    Fixture f;
    f.PlayAndWatch("h1");
    std::string error;
    std::atomic<bool> answered{false};
    f.session->PlayForPeer("peerA", kDevice, "h2", 0, {}, [&](const std::string& e) {
        error = e;
        answered = true;
    });
    Check(WaitUntil([&] { return answered.load(); }), "answered");
    Check(error == "busy", "B's user is watching: busy");
    Check(f.fake->CountCalls("load h2") == 0, "and nothing changes on the TV");
}

}  // namespace

std::vector<TestCase> SessionTestCases()
{
    return {
        {"session: section name order", SectionNameOrder},
        {"session: remote notices join the list", RemoteNoticesJoinTheList},
        {"session: section layout", SectionLayout},
        {"session: skips the intro on the TV", SkipsTheIntroOnTheTv},
        {"session: skips an intro found while playing", SkipsAnIntroFoundWhilePlaying},
        {"session: autoplay bookkeeping", AutoplayBookkeeping},
        {"session: notifier coalesces", NotifierCoalesces},
        {"session: play starts and casts", PlayStartsAndCasts},
        {"session: head start for a fresh conversion", FreshConversionWaitsReusedDoesNot},
        {"session: subtitle switch in place", SubtitleSwitchesInPlace},
        {"session: start failure", StartFailureShowsNotice},
        {"session: seek to the end", SeekToTheEndReportsFirst},
        {"session: autoplay after the end", FinishedStartsNextAfterCountdown},
        {"session: cancel and now", CancelAndNow},
        {"session: unreadable files", UnreadableFilesAreSkipped},
        {"session: one cast command at a time", OneCastCommandAtATime},
        {"session: stop is never an end", StopIsNeverAnEnd},
        {"session: settings from anywhere", SettingsChangedElsewhereShow},
        {"session: restore from the TV", RestoresWhatTheTvPlays},
        {"session: device selection", DeviceSelectionIsRemembered},
        {"session: the local player plays HLS", LocalPlayerPlaysHls},
        {"session: device kinds can be switched off", DeviceKindsCanBeSwitchedOff},
        {"session: stream start carries the device key", StreamStartCarriesDeviceKey},
        {"session: stream start carries the stream device", StreamStartCarriesStreamDevice},
        {"session: any device kind plays", AnyDeviceKindPlays},
        {"session: a card pick sends only that kind", CardPickSendsOnlyThatKind},
        {"session: Play's chosen tracks win", PlayChosenTracksWin},
        {"session: a switch on the playing stream sends both", SwitchOnPlayingSendsBoth},
        {"session: preference commands", PreferenceCommands},
        {"session: every notice code has a catalog entry", EveryCodeHasACatalogEntry},
        {"session: the notice list keeps the last ten", NoticeListKeepsTheLastTen},
        {"session: notice repeats collapse", NoticeRepeatsCollapse},
        {"session: notices in one notify window", TwoNoticesInOneWindowBothArrive},
        {"session: missing ffmpeg", MissingFfmpegIsANotice},
        {"session: debug log and system notification settings", AppSettingsCommands},
        {"session: direct playback watch", DirectWatchVerdicts},
        {"session: push to a paired Mango's device", PushToPeerDevice},
        {"session: push to a busy device", PushToBusyPeer},
        {"session: transcode follows progress events", TranscodeFollowsEvents},
        {"session: transcode follows the selected device", TranscodeFollowsSelectedDevice},
        {"session: a push plays like Play", PlayForPeerRuns},
        {"session: a push while B's user watches", PlayForPeerWhileBusy},
        {"session: direct load falls back to the relay", DirectLoadFallsBackToRelay},
        {"session: direct load that plays stays direct", DirectLoadThatPlaysStays},
    };
}
