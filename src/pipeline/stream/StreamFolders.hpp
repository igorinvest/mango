#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "target/StreamDevice.hpp"

// Where streams live: streams/<device name>/<stream ID>/, so each device
// keeps its last stream.
// Two devices with the same name share a folder; the stream ID keeps their
// streams apart. The only place that builds these paths.
namespace StreamFolders
{

// <app data>/<streamsFolder setting, "streams">.
[[nodiscard]] std::filesystem::path Root();

// The device's folder name: its name ("Living Room TV", "Remote - Office
// Mac", "DLNA - 10.0.0.7"), made safe on every file system. "Other" when
// nothing usable is left.
[[nodiscard]] std::string DeviceFolderName(const StreamDevice& device);

// Root()/DeviceFolderName(device)/streamId.
[[nodiscard]] std::filesystem::path For(const std::string& streamId, const StreamDevice& device);

// Root()/DeviceFolderName(device).
[[nodiscard]] std::filesystem::path DeviceFolder(const StreamDevice& device);

// Deletes everything in a stopped stream's folder except its logs
// (mango.log, ffmpeg.log). Close the stream log first.
void KeepOnlyLogs(const std::filesystem::path& streamFolder);

// What a clean-up deletes.
struct Cleanup
{
    // Deleted whole: old-layout folders (root/<fastHash>), and stopped
    // streams in a device folder that has a newer one.
    std::vector<std::filesystem::path> remove;
    // A device's last stopped stream, when nothing runs there: only its
    // logs stay.
    std::vector<std::filesystem::path> keepOnlyLogs;
};

// Decides the clean-up of root (Root(), or a test's folder) from what's on
// disk: every stream folder not in running (the running streams' folders)
// is stopped. Each device keeps its last stream: a running one, otherwise
// the logs of its newest stopped one. Device folders and files stay.
[[nodiscard]] Cleanup PlanCleanup(const std::filesystem::path& root, const std::vector<std::filesystem::path>& running);

// Deletes what cleanup lists. Slow for long videos (thousands of segments):
// keep it off locks and off a start's path.
void CleanUp(const Cleanup& cleanup);

}  // namespace StreamFolders
