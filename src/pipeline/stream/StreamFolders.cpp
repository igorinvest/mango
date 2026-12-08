#include "StreamFolders.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>
#include <system_error>

#include "../../configuration/Settings.hpp"
#include "../../file/File.hpp"
#include "../../log/Log.hpp"
#include "target/DeviceKind.hpp"

namespace
{

constexpr std::size_t kMaxNameBytes = 60;
constexpr std::string_view kOther = "Other";
constexpr std::array<std::string_view, 2> kLogFiles = {"mango.log", "ffmpeg.log"};

bool IsForbidden(unsigned char c)
{
    constexpr std::string_view kForbidden = "/\\:*?\"<>|";
    return c < 0x20 || c == 0x7f || kForbidden.find(static_cast<char>(c)) != std::string_view::npos;
}

std::string ReplaceForbidden(std::string_view text)
{
    std::string result(text);
    std::ranges::replace_if(result, [](char c) { return IsForbidden(static_cast<unsigned char>(c)); }, '_');
    return result;
}

// Cut to at most maxBytes without splitting a UTF-8 character.
std::string CutUtf8(std::string text, std::size_t maxBytes)
{
    if (text.size() <= maxBytes)
    {
        return text;
    }
    std::size_t end = maxBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
    {
        --end;
    }
    text.resize(end);
    return text;
}

// Leading spaces, and trailing spaces and dots (Windows drops those).
std::string Trimmed(std::string text)
{
    const auto first = text.find_first_not_of(' ');
    if (first == std::string::npos)
    {
        return {};
    }
    const auto last = text.find_last_not_of(" .");
    return last == std::string::npos || last < first ? std::string() : text.substr(first, last - first + 1);
}

bool IsReservedOnWindows(std::string_view name)
{
    std::string base(name.substr(0, name.find('.')));
    std::ranges::transform(base, base.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL")
    {
        return true;
    }
    return base.size() == 4 && (base.starts_with("COM") || base.starts_with("LPT")) && base[3] >= '1' &&
           base[3] <= '9';
}

// The device's name, or "Other" without one.
std::string NameOf(const StreamDevice& device)
{
    const auto name = Trimmed(ReplaceForbidden(device.name));
    return name.empty() ? std::string(kOther) : name;
}

std::string RawName(const StreamDevice& device)
{
    if (device.kind == DeviceKind::Chromecast || device.kind == DeviceKind::Dlna)
    {
        return NameOf(device);
    }
    if (device.kind == DeviceKind::DlnaBrowse)
    {
        return "DLNA - " + device.id;
    }
    if (device.kind == DeviceKind::Local)
    {
        return "This computer";
    }
    if (device.kind == DeviceKind::Remote)
    {
        return "Remote - " + NameOf(device);
    }
    return std::string(kOther);
}

// A folder of the old layout: named after a fastHash (64 hex digits).
bool IsOldStreamFolder(const std::filesystem::path& folder)
{
    const auto name = folder.filename().string();
    return name.size() == 64 && std::ranges::all_of(name, [](unsigned char c) { return std::isxdigit(c) != 0; });
}

std::filesystem::file_time_type LastWriteTime(const std::filesystem::path& folder)
{
    std::error_code error;
    const auto time = std::filesystem::last_write_time(folder, error);
    return error ? std::filesystem::file_time_type::min() : time;
}

// A device folder's stopped streams: all go when one runs there (it's the
// device's last stream), otherwise the newest keeps its logs.
void PlanDeviceFolder(const std::filesystem::path& deviceFolder, const std::vector<std::filesystem::path>& running,
    StreamFolders::Cleanup& cleanup)
{
    bool hasRunning = false;
    std::vector<std::filesystem::path> stopped;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(deviceFolder, error))
    {
        if (!entry.is_directory(error))
        {
            continue;
        }
        if (std::ranges::contains(running, entry.path()))
        {
            hasRunning = true;
        }
        else
        {
            stopped.push_back(entry.path());
        }
    }
    if (stopped.empty())
    {
        return;
    }

    const auto newest = hasRunning ? stopped.end() : std::ranges::max_element(stopped, {}, LastWriteTime);
    for (auto it = stopped.begin(); it != stopped.end(); ++it)
    {
        (it == newest ? cleanup.keepOnlyLogs : cleanup.remove).push_back(*it);
    }
}

}  // namespace

namespace StreamFolders
{

std::filesystem::path Root()
{
    return File::getApplicationDataPath() / Settings::GetStringSetting("streamsFolder").value_or("streams");
}

std::string DeviceFolderName(const StreamDevice& device)
{
    auto name = Trimmed(CutUtf8(ReplaceForbidden(RawName(device)), kMaxNameBytes));
    if (name.empty())
    {
        return std::string(kOther);
    }
    return IsReservedOnWindows(name) ? "_" + name : name;
}

std::filesystem::path DeviceFolder(const StreamDevice& device) { return Root() / File::FromUtf8(DeviceFolderName(device)); }

std::filesystem::path For(const std::string& streamId, const StreamDevice& device)
{
    return DeviceFolder(device) / streamId;
}

void KeepOnlyLogs(const std::filesystem::path& streamFolder)
{
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(streamFolder, error))
    {
        const auto name = entry.path().filename().string();
        if (std::ranges::find(kLogFiles, name) == kLogFiles.end())
        {
            std::filesystem::remove_all(entry.path(), error);
        }
    }
}

Cleanup PlanCleanup(const std::filesystem::path& root, const std::vector<std::filesystem::path>& running)
{
    Cleanup cleanup;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(root, error))
    {
        if (!entry.is_directory(error) || std::ranges::contains(running, entry.path()))
        {
            continue;
        }
        if (IsOldStreamFolder(entry.path()))
        {
            cleanup.remove.push_back(entry.path());
            continue;
        }
        PlanDeviceFolder(entry.path(), running, cleanup);
    }
    return cleanup;
}

void CleanUp(const Cleanup& cleanup)
{
    for (const auto& folder : cleanup.remove)
    {
        Log::Debug(LogCategory::Stream, "removing old stream folder {}", File::ToUtf8(folder.lexically_relative(Root())));
        File::RemoveDirectoryPath(folder);
    }
    for (const auto& folder : cleanup.keepOnlyLogs)
    {
        KeepOnlyLogs(folder);
    }
}

}  // namespace StreamFolders
