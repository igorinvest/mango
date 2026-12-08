#include "SkipAnalyzer.hpp"

#include <algorithm>
#include <format>

#include "../../configuration/SkipSetting.hpp"
#include "../../log/Log.hpp"
#include "../library/Library.hpp"
#include "FingerprintJob.hpp"
#include "FolderPieces.hpp"
#include "pipeline/stream/StreamOutputLayout.hpp"

namespace
{

// Progress events wake it (see SkipAnalyzer()); this is only in case one
// is ever missed.
constexpr auto kCheckInterval = std::chrono::seconds(60);

// Shorter videos aren't episodes with an intro and credits worth skipping.
constexpr double kMinEpisodeSeconds = 5.0 * 60.0;

using Updates = std::vector<std::pair<std::string, std::optional<SkipRange>>>;

// A folder section: the files directly in one subfolder of an added folder.
std::string SectionKey(const FolderLocation& location)
{
    const auto slash = location.relativePath.rfind('/');
    const auto subfolder = slash == std::string::npos ? std::string() : location.relativePath.substr(0, slash);
    return location.folderId + "/" + subfolder;
}

std::vector<std::string> SectionsOf(const FileRecord& record)
{
    std::vector<std::string> sections;
    for (const auto& location : record.folderLocations)
    {
        sections.push_back(SectionKey(location));
    }
    return sections;
}

std::vector<const FileRecord*> FilesIn(const std::string& section, const std::vector<FileRecord>& all)
{
    std::vector<const FileRecord*> files;
    for (const auto& record : all)
    {
        if (std::ranges::contains(SectionsOf(record), section))
        {
            files.push_back(&record);
        }
    }
    return files;
}

std::vector<FolderPieces::Episode> LoadEpisodes(const std::vector<const FileRecord*>& files, SkipKind kind)
{
    std::vector<FolderPieces::Episode> episodes;
    for (const auto* record : files)
    {
        if (auto fingerprint = FingerprintFiles::Read(SkipAnalyzer::FingerprintFile(*record, kind)))
        {
            episodes.push_back({.id = record->fastHash, .fingerprint = std::move(*fingerprint)});
        }
    }
    return episodes;
}

struct SectionResult
{
    std::size_t fingerprinted = 0;
    Updates updates;
};

SectionResult AnalyzeSection(const std::string& section, const std::vector<FileRecord>& all, SkipKind kind)
{
    const auto files = FilesIn(section, all);
    const auto episodes = LoadEpisodes(files, kind);
    const auto result = FolderPieces::Find(kind, episodes);

    SectionResult analyzed{.fingerprinted = episodes.size(), .updates = {}};
    for (const auto* record : files)
    {
        const auto found = result.ranges.find(record->fastHash);
        analyzed.updates.emplace_back(
            record->fastHash, found == result.ranges.end() ? std::nullopt : std::optional(found->second));
    }
    Log::Info(LogCategory::Skip, "{} in folder {}: found in {} of {} fingerprinted episodes ({} in the folder)",
        SkipKinds::Name(kind), section, result.ranges.size(), episodes.size(), files.size());
    return analyzed;
}

std::string ManifestName(const StreamTarget& target)
{
    return target.playlist == PlaylistType::DASH ? target.profile.defaultFileName + target.profile.defaultExtension
                                                 : StreamOutputLayout::kHlsMediaPlaylistName;
}

double DurationOf(const FileRecord& record) { return static_cast<double>(record.mediaInfo.durationSec); }

// The start window once it's written; the end window once the whole
// conversion is.
bool WindowWritten(const StreamProgress& stream, SkipKind kind)
{
    const auto window = SkipKinds::Window(kind, DurationOf(stream.info.record));
    return kind == SkipKind::Intro ? stream.convertedSeconds >= window.endSeconds : stream.info.completed;
}

std::string FormatTime(double seconds)
{
    const auto whole = static_cast<int>(seconds);
    return std::format("{}:{:02}", whole / 60, whole % 60);
}

}  // namespace

SkipAnalyzer::SkipAnalyzer() : m_thread([this](const std::stop_token& stop) { Run(stop); })
{
    m_progressListenerId = StreamManager::GetInstance().AddProgressListener(
        [this](const ConversionProgressEvent& event)
        {
            if (event.inFolder)
            {
                Wake();
            }
        });
}

SkipAnalyzer::~SkipAnalyzer()
{
    StreamManager::GetInstance().RemoveProgressListener(m_progressListenerId);
    m_thread.request_stop();
    m_wake.notify_all();
}

void SkipAnalyzer::Wake()
{
    {
        std::lock_guard lock(m_mutex);
        m_woken = true;
    }
    m_wake.notify_all();
}

std::filesystem::path SkipAnalyzer::FingerprintFile(const FileRecord& record, SkipKind kind)
{
    return record.getMetadataFolder() / std::format("{}-fingerprint.bin", SkipKinds::Name(kind));
}

void SkipAnalyzer::AnalyzeFolders(const FileRecord& record, SkipKind kind)
{
    const auto all = Library::GetInstance().GetAllCachedFiles();
    std::vector<SectionResult> results;
    for (const auto& section : SectionsOf(record))
    {
        results.push_back(AnalyzeSection(section, all, kind));
    }

    // A file in several folders keeps the result of the one with the most
    // fingerprinted episodes: it's applied last.
    std::ranges::sort(results, {}, &SectionResult::fingerprinted);
    for (const auto& result : results)
    {
        Library::GetInstance().SetSkipRanges(kind, result.updates);
    }
}

void SkipAnalyzer::Run(const std::stop_token& stop)
{
    while (!stop.stop_requested())
    {
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait_for(lock, stop, kCheckInterval, [this] { return m_woken; });
            m_woken = false;
        }
        if (!stop.stop_requested() && SkipSetting::Get())
        {
            CheckStreams();
        }
    }
}

void SkipAnalyzer::CheckStreams()
{
    for (const auto& stream : StreamManager::GetInstance().GetStreamProgress())
    {
        if (!stream.info.target || stream.info.record.folderLocations.empty() ||
            DurationOf(stream.info.record) < kMinEpisodeSeconds)
        {
            continue;
        }
        for (const auto kind : {SkipKind::Intro, SkipKind::Credits})
        {
            CheckWindow(stream, kind);
        }
    }
}

bool SkipAnalyzer::Attempted(const StreamProgress& stream, SkipKind kind)
{
    std::lock_guard lock(m_mutex);
    return !m_failed.insert(std::format("{}/{}", stream.info.streamId, SkipKinds::Name(kind))).second;
}

void SkipAnalyzer::CheckWindow(const StreamProgress& stream, SkipKind kind)
{
    const auto& record = stream.info.record;
    const auto file = FingerprintFile(record, kind);
    // Read rather than only looked for: one in an older format is redone.
    if (!WindowWritten(stream, kind) || FingerprintFiles::Read(file) || Attempted(stream, kind))
    {
        return;
    }

    const auto window = SkipKinds::Window(kind, DurationOf(record));
    const StreamFolderSource source{
        .folder = stream.info.folder, .playlist = stream.info.target->playlist, .manifestName = ManifestName(*stream.info.target)};
    const auto fingerprint = FingerprintJob::Run(source, window);
    if (!fingerprint || !FingerprintFiles::Write(file, *fingerprint))
    {
        Log::Warning(LogCategory::Skip, "couldn't fingerprint the {} window of {}", SkipKinds::Name(kind),
            record.libraryName);
        return;
    }

    {
        // Fingerprinted: a later failure on this conversion may be retried.
        std::lock_guard lock(m_mutex);
        m_failed.erase(std::format("{}/{}", stream.info.streamId, SkipKinds::Name(kind)));
    }
    Log::Info(LogCategory::Skip, "fingerprinted the {} window of {} ({}–{})", SkipKinds::Name(kind),
        record.libraryName, FormatTime(window.startSeconds), FormatTime(window.endSeconds));
    AnalyzeFolders(record, kind);
}
