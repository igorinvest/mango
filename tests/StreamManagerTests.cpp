// StreamManager with several owners,
// on FakeMediaBackend: conversions end only when a test says so. Runs in
// the temp data folder MangoTests.cpp's main sets.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "FakeMediaBackend.hpp"
#include "TestCheck.hpp"
#include "log/Log.hpp"
#include "pipeline/stream/StreamFolders.hpp"
#include "pipeline/stream/ProgressThrottle.hpp"
#include "pipeline/stream/StreamManager.hpp"

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace
{

const StreamDevice kLivingRoom{.kind = "chromecast", .id = "aaaaaa11", .name = "Living Room"};
const StreamDevice kBedroom{.kind = "chromecast", .id = "bbbbbb22", .name = "Bedroom"};
const StreamDevice kPeer{.kind = "remote", .id = "peer1", .name = "Office Mac"};
const StreamDevice kBrowsingTv{.kind = "dlnaBrowse", .id = "10.0.0.7"};

const StreamOwner kPeerOwner = StreamOwner::Remote("peer1");
const StreamOwner kTvOwner = StreamOwner::Dlna("10.0.0.7");

// Installs the fake backend for one test, and stops every stream after it.
struct Fixture
{
    FakeMediaBackend* backend = nullptr;
    StreamManager& manager = StreamManager::GetInstance();

    Fixture()
    {
        auto fake = std::make_unique<FakeMediaBackend>();
        backend = fake.get();
        MediaBackends::SetForTesting(std::move(fake));
    }
    ~Fixture()
    {
        manager.StopAllStreams();
        MediaBackends::SetForTesting(nullptr);
    }

    std::string Start(const StreamOwner& owner, const std::string& fastHash, const StreamDevice& device)
    {
        const FileRecord file(fastHash, "/nowhere/" + fastHash + ".mkv", MediaInfo{});
        return manager.StartStream(owner, file, TrackList{}, StreamTargets::Resolve(PlaylistType::DASH), device)
            .value_or("");
    }
};

bool OnlyLogsIn(const fs::path& folder)
{
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(folder, error))
    {
        const auto name = entry.path().filename().string();
        if (name != "mango.log" && name != "ffmpeg.log")
        {
            return false;
        }
    }
    return !error;
}

std::string ReadAll(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void OwnersStreamSideBySide()
{
    Fixture f;
    const auto app = f.Start(StreamOwner::App(), "h1", kLivingRoom);
    const auto peer = f.Start(kPeerOwner, "h1", kPeer);
    Check(!app.empty() && !peer.empty() && app != peer, "the app and a peer each get a stream");

    const auto appStream = f.manager.FindStream(app);
    const auto peerStream = f.manager.FindStream(peer);
    Check(appStream && peerStream && appStream->folder != peerStream->folder, "each in its own folder");
    Check(appStream && appStream->owner == StreamOwner::App() && peerStream && peerStream->owner == kPeerOwner,
        "each knows its owner");
    Check(f.backend->requests.size() == 2, "the same video converts twice, once per owner");

    f.manager.StopStream(StreamOwner::App());
    Check(!f.manager.FindStream(app) && f.manager.FindStream(peer), "stopping the app's leaves the peer's");
    f.manager.CleanUpFolders();
    Check(appStream && OnlyLogsIn(appStream->folder), "the stopped stream keeps only its logs");
}

void StartRefusedWhileOwnerHasOne()
{
    Fixture f;
    const auto first = f.Start(StreamOwner::App(), "h1", kLivingRoom);
    Check(f.Start(StreamOwner::App(), "h2", kBedroom).empty(), "a second stream of the same owner is refused");
    Check(f.manager.FindStream(first).has_value(), "the first one keeps running");
}

// Two paired Mangos both called "Office Mac", playing the same video.
void SameNamedDevicesDontCollide()
{
    Fixture f;
    const auto first = f.Start(kPeerOwner, "h1", kPeer);
    const auto second = f.Start(StreamOwner::Remote("peer2"), "h1", {.kind = "remote", .id = "peer2", .name = "Office Mac"});

    const auto firstStream = f.manager.FindStream(first);
    const auto secondStream = f.manager.FindStream(second);
    Check(firstStream && secondStream, "both run");
    Check(firstStream && secondStream && firstStream->folder.parent_path() == secondStream->folder.parent_path() &&
              firstStream->folder != secondStream->folder,
        "one device folder, a folder per stream");
    Check(firstStream && fs::exists(firstStream->folder), "the second start leaves the first's folder alone");
}

void UnusedStreamsStop()
{
    Fixture f;
    const auto tv = f.Start(kTvOwner, "h1", kBrowsingTv);

    f.manager.StopStreamsUnusedSince(std::chrono::system_clock::now() - std::chrono::hours(1));
    Check(f.manager.FindStream(tv).has_value(), "a stream used since the cutoff stays");

    const auto folder = f.manager.FindStream(tv)->folder;
    f.manager.StopStreamsUnusedSince(std::chrono::system_clock::now() + std::chrono::hours(1));
    Check(!f.manager.FindStream(tv), "one unused since the cutoff stops");
    f.manager.CleanUpFolders();
    Check(OnlyLogsIn(folder), "keeping only its logs");
}

void ConversionExitIsPerStream()
{
    Fixture f;
    const auto app = f.Start(StreamOwner::App(), "h1", kLivingRoom);
    auto* appConversion = f.backend->lastConversion;
    const auto peer = f.Start(kPeerOwner, "h2", kPeer);

    appConversion->Finish({});
    const auto appStream = f.manager.FindStream(app);
    const auto peerStream = f.manager.FindStream(peer);
    Check(appStream && appStream->completed, "the finished conversion's stream is completed");
    Check(peerStream && !peerStream->completed && !peerStream->failed, "the other one still converts");
    Check(f.manager.GetTranscodeProgressPercent(StreamOwner::App()) == 100.0, "the app's progress is 100%");
    Check(f.manager.GetTranscodeProgressPercent(kPeerOwner) == 0.0, "the peer's is its own");
}

void LinesGoToTheirStreamsLog()
{
    Fixture f;
    const auto app = f.Start(StreamOwner::App(), "h1", kLivingRoom);
    const auto peer = f.Start(kPeerOwner, "h2", kPeer);
    {
        const Log::StreamScope scope(app);
        Log::Info(LogCategory::Stream, "a line for the app's stream");
    }
    Log::Info(LogCategory::Engine, "a line for nobody in particular");
    Log::Flush();

    const auto appLog = ReadAll(f.manager.FindStream(app)->folder / "mango.log");
    const auto peerLog = ReadAll(f.manager.FindStream(peer)->folder / "mango.log");
    Check(appLog.contains("a line for the app's stream") && !peerLog.contains("a line for the app's stream"),
        "a stream's line only in its log");
    Check(appLog.contains("a line for nobody") && peerLog.contains("a line for nobody"),
        "a line without a stream in both");
}

void StoppingDeletesNothing()
{
    Fixture f;
    const auto app = f.Start(StreamOwner::App(), "h1", kLivingRoom);
    const auto folder = f.manager.FindStream(app)->folder;
    std::ofstream(folder / "chunk-1.m4s") << "x";

    f.manager.StopStream(StreamOwner::App());
    Check(fs::exists(folder / "chunk-1.m4s"), "a stopped stream's files stay until the clean-up");
    f.manager.CleanUpFolders();
    Check(!fs::exists(folder / "chunk-1.m4s") && fs::exists(folder / "mango.log"), "the clean-up keeps only its logs");
}

void CleanUpClearsOnlyTheNewStreamsDevice()
{
    Fixture f;
    const auto first = f.Start(StreamOwner::App(), "h1", kLivingRoom);
    const auto firstFolder = f.manager.FindStream(first)->folder;
    const auto peer = f.Start(kPeerOwner, "h2", kPeer);
    f.manager.StopStream(StreamOwner::App());

    f.Start(StreamOwner::App(), "h3", kLivingRoom);
    Check(fs::exists(firstFolder), "starting deletes nothing");
    f.manager.CleanUpFolders();
    Check(!fs::exists(firstFolder), "the device's previous stream folder is gone");
    Check(f.manager.FindStream(peer) && fs::exists(f.manager.FindStream(peer)->folder),
        "another device's folder is untouched");
}

// Quitting stops only what's still converting: a finished stream is kept
// for the next launch.
void QuittingKeepsFinishedStreams()
{
    Fixture f;
    const auto finished = f.Start(StreamOwner::App(), "h1", kLivingRoom);
    const auto finishedFolder = f.manager.FindStream(finished)->folder;
    std::ofstream(finishedFolder / "chunk-1.m4s") << "x";
    f.backend->lastConversion->Finish({});
    const auto converting = f.Start(kPeerOwner, "h2", kPeer);
    const auto convertingFolder = f.manager.FindStream(converting)->folder;
    std::ofstream(convertingFolder / "chunk-1.m4s") << "x";

    f.manager.StopUnfinishedStreams();
    f.manager.CleanUpFolders();
    Check(f.manager.FindStream(finished) && fs::exists(finishedFolder / "chunk-1.m4s"),
        "a finished stream and its files stay");
    Check(!f.manager.FindStream(converting) && OnlyLogsIn(convertingFolder),
        "a stream still converting stops, keeping only its logs");
}

// "One video at a time": a start stops every other owner's stream.
void OtherStreamsStop()
{
    Fixture f;
    const auto app = f.Start(StreamOwner::App(), "h1", kLivingRoom);
    const auto tv = f.Start(kTvOwner, "h2", kBrowsingTv);
    const auto tvFolder = f.manager.FindStream(tv)->folder;

    f.manager.StopOtherStreams(kPeerOwner);
    Check(!f.manager.FindStream(app) && !f.manager.FindStream(tv), "every other owner's stream stops");
    f.manager.CleanUpFolders();
    Check(OnlyLogsIn(tvFolder), "their converted files are deleted");

    const auto peer = f.Start(kPeerOwner, "h3", kPeer);
    f.manager.StopOtherStreams(kPeerOwner);
    Check(f.manager.FindStream(peer).has_value(), "the starting owner's own stays");
}

// ---- Progress events ----------------------------------------------------------

ConversionProgressEvent Progress(double percent)
{
    return {.streamId = "s1", .owner = StreamOwner::App(), .fastHash = "h1", .percent = percent};
}

// At most one a second per stream; a held change goes out when its second
// is up, with the latest value.
void ThrottleHoldsChangesForASecond()
{
    ProgressThrottle throttle;
    const auto t0 = ProgressThrottle::Clock::time_point{} + 100s;
    Check(throttle.Offer(Progress(1.0), 50.0, t0), "a stream's first change goes out at once");
    Check(!throttle.Offer(Progress(2.0), 50.0, t0 + 200ms), "the next within the second is held");
    Check(!throttle.Offer(Progress(3.0), 50.0, t0 + 400ms), "and the one after it");
    Check(throttle.NextDue() == t0 + 1s, "due when the second is up");
    Check(throttle.TakeDue(t0 + 500ms).empty(), "not before");

    const auto due = throttle.TakeDue(t0 + 1s);
    Check(due.size() == 1 && due[0].percent == 3.0, "then the latest held change goes out");
    Check(!throttle.NextDue(), "nothing is held after it");
    Check(!throttle.Offer(Progress(4.0), 50.0, t0 + 1500ms), "the second starts again from there");
    Check(throttle.Offer(Progress(5.0), 50.0, t0 + 2s), "a change a second later goes out at once");

    ConversionProgressEvent other = Progress(1.0);
    other.streamId = "s2";
    Check(throttle.Offer(other, 50.0, t0 + 2100ms), "each stream has its own second");
}

// The moments a listener acts on are never held back.
void ThrottleSendsKeyMomentsAtOnce()
{
    ProgressThrottle throttle;
    const auto t0 = ProgressThrottle::Clock::time_point{} + 100s;
    (void)throttle.Offer(Progress(5.0), 10.0, t0);
    Check(!throttle.Offer(Progress(8.0), 10.0, t0 + 100ms), "below the ready percent: held");
    Check(throttle.Offer(Progress(12.0), 10.0, t0 + 200ms), "reaching the ready percent: at once");
    Check(!throttle.NextDue(), "and it replaces the held change");
    Check(!throttle.Offer(Progress(15.0), 10.0, t0 + 300ms), "past it: held again");

    auto completed = Progress(100.0);
    completed.completed = true;
    Check(throttle.Offer(completed, 10.0, t0 + 400ms), "completed: at once");

    auto failed = Progress(20.0);
    failed.failed = true;
    Check(throttle.Offer(failed, 10.0, t0 + 500ms), "failed: at once");

    auto removed = Progress(20.0);
    removed.removed = true;
    Check(throttle.Offer(removed, 10.0, t0 + 600ms), "removed: at once");
}

// Records one stream's events, from any thread.
struct EventLog
{
    std::mutex mutex;
    std::string streamId;
    std::vector<ConversionProgressEvent> events;

    void Add(const ConversionProgressEvent& event)
    {
        std::lock_guard lock(mutex);
        if (event.streamId == streamId)
        {
            events.push_back(event);
        }
    }
    std::vector<ConversionProgressEvent> Get()
    {
        std::lock_guard lock(mutex);
        return events;
    }
};

bool WaitFor(const std::function<bool()>& condition, std::chrono::milliseconds timeout)
{
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (!condition())
    {
        if (std::chrono::steady_clock::now() > end)
        {
            return false;
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

// A conversion's reports reach the listeners, throttled, and the getters
// return the latest without asking the conversion.
void ProgressReachesListeners()
{
    Fixture f;
    EventLog log;
    const int id = f.manager.AddProgressListener([&log](const ConversionProgressEvent& event) { log.Add(event); });

    MediaInfo info{};
    info.durationSec = 100;
    const FileRecord file("h1", "/nowhere/h1.mkv", info);
    {
        std::lock_guard lock(log.mutex);
        log.streamId = f.manager.StartStream(StreamOwner::App(), file, TrackList{},
                                    StreamTargets::Resolve(PlaylistType::DASH), kLivingRoom)
                           .value_or("");
    }
    auto* conversion = f.backend->lastConversion;

    conversion->Report(2.0);
    auto events = log.Get();
    Check(events.size() == 1 && events[0].percent == 2.0 && events[0].owner == StreamOwner::App() &&
              events[0].fastHash == "h1" && !events[0].completed,
        "the first report goes out at once, saying whose stream it is");

    conversion->progress = 50.0;
    Check(f.manager.GetTranscodeProgressPercent(StreamOwner::App()) == 2.0,
        "the getter returns the latest report, not the conversion's own value");

    conversion->Report(4.0);
    Check(log.Get().size() == 1, "the next within a second is held");
    Check(WaitFor([&] { return log.Get().size() == 2; }, 3s) && log.Get().back().percent == 4.0,
        "and goes out when its second is up");
    Check(f.manager.GetTranscodeProgressPercent(StreamOwner::App()) == 4.0, "the getter has it too");

    conversion->Report(6.0);
    conversion->Finish({});
    events = log.Get();
    Check(events.size() == 3 && events.back().completed && events.back().percent == 100.0,
        "completed goes out at once, replacing the held report");

    f.manager.StopStream(StreamOwner::App());
    Check(log.Get().size() == 4 && log.Get().back().removed, "stopping says the stream is gone");

    f.manager.RemoveProgressListener(id);
    (void)f.Start(StreamOwner::App(), "h2", kLivingRoom);
    f.backend->lastConversion->Report(1.0);
    Check(log.Get().size() == 4, "a removed listener hears nothing");
}

// A failed conversion says so at once.
void FailureIsAnnounced()
{
    Fixture f;
    EventLog log;
    const int id = f.manager.AddProgressListener([&log](const ConversionProgressEvent& event) { log.Add(event); });
    {
        std::lock_guard lock(log.mutex);
        log.streamId = f.Start(StreamOwner::App(), "h1", kLivingRoom);
    }
    f.backend->lastConversion->Report(1.0);
    f.backend->lastConversion->Finish(std::unexpected(ConversionError::UnsupportedCodec));
    const auto events = log.Get();
    Check(events.size() == 2 && events.back().failed, "failed goes out at once");
    f.manager.RemoveProgressListener(id);
}

}  // namespace

std::vector<TestCase> StreamManagerTestCases()
{
    return {
        {"streams: owners stream side by side", OwnersStreamSideBySide},
        {"streams: one per owner", StartRefusedWhileOwnerHasOne},
        {"streams: same-named devices don't collide", SameNamedDevicesDontCollide},
        {"streams: unused streams stop", UnusedStreamsStop},
        {"streams: one video at a time stops the others", OtherStreamsStop},
        {"streams: conversion exit is per stream", ConversionExitIsPerStream},
        {"streams: lines go to their stream's log", LinesGoToTheirStreamsLog},
        {"streams: stopping deletes nothing until the clean-up", StoppingDeletesNothing},
        {"streams: the clean-up clears only the new stream's device", CleanUpClearsOnlyTheNewStreamsDevice},
        {"streams: quitting keeps finished streams", QuittingKeepsFinishedStreams},
        {"progress: the throttle holds changes for a second", ThrottleHoldsChangesForASecond},
        {"progress: the throttle sends key moments at once", ThrottleSendsKeyMomentsAtOnce},
        {"progress: reports reach the listeners", ProgressReachesListeners},
        {"progress: a failure is announced", FailureIsAnnounced},
    };
}
