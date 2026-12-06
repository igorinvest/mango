// StreamManager with several owners,
// on FakeMediaBackend: conversions end only when a test says so. Runs in
// the temp data folder MangoTests.cpp's main sets.

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include "FakeMediaBackend.hpp"
#include "TestCheck.hpp"
#include "log/Log.hpp"
#include "pipeline/stream/StreamFolders.hpp"
#include "pipeline/stream/StreamManager.hpp"

namespace fs = std::filesystem;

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
    };
}
