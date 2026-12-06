#include "ProgressiveStream.hpp"

#include <array>
#include <thread>

#include "../dlna/DlnaProtocol.hpp"
#include "../file/DecimalText.hpp"
#include "../log/Log.hpp"
#include "../media/StreamOutputLayout.hpp"
#include "../pipeline/library/FileRecord.hpp"
#include "../pipeline/stream/StreamManager.hpp"
#include "StreamActivity.hpp"

namespace
{

using namespace std::chrono_literals;

// How often a waiting response looks for the next segment.
constexpr auto kSegmentPoll = 250ms;
constexpr std::size_t kChunkBytes = 64 * 1024;
constexpr std::string_view kTimeSeekHeader = "TimeSeekRange.dlna.org";

std::optional<std::string> ReadText(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return std::nullopt;
    }
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

ProgressiveReader::StreamCheck CheckFor(const std::string& streamId, const StreamOwner& owner)
{
    return {.isCurrent = [streamId] { return StreamManager::GetInstance().FindStream(streamId).has_value(); },
        .hasFailed = [streamId] { return StreamManager::GetInstance().HasStreamFailed(streamId); },
        .noteActivity = [owner] { StreamActivity::NoteRequest(owner); }};
}

}  // namespace

void ProgressiveStream::Serve(
    const httplib::Request& req, httplib::Response& res, const FoundStream& stream, const std::string& streamId)
{
    const auto& fileRecord = stream.record;
    const double startSeconds = StartSeconds(req);
    SetDlnaHeaders(req, res, startSeconds, static_cast<double>(fileRecord.mediaInfo.durationSec));
    StreamActivity::NoteRequest(stream.owner);
    Log::Info(LogCategory::Stream, "{} {} from {} at {:.1f} s", req.method, req.path, req.remote_addr, startSeconds);

    auto reader = std::make_shared<ProgressiveReader>(stream.folder, startSeconds, CheckFor(streamId, stream.owner));
    res.set_chunked_content_provider(std::string(mango::DlnaProtocol::kTsMimeType),
        [reader](std::size_t, httplib::DataSink& sink)
        {
            const auto step = reader->Next([&sink](const char* data, std::size_t size) { return sink.write(data, size); });
            switch (step)
            {
                case ProgressiveReader::Step::Wrote: return true;
                case ProgressiveReader::Step::Waiting: std::this_thread::sleep_for(kSegmentPoll); return true;
                case ProgressiveReader::Step::Ended: sink.done(); return true;
                case ProgressiveReader::Step::Gone: break;
            }
            return false;
        });
}

double ProgressiveStream::StartSeconds(const httplib::Request& req)
{
    if (req.has_header(std::string(kTimeSeekHeader)))
    {
        if (const auto start =
                mango::DlnaProtocol::ParseTimeSeekStart(req.get_header_value(std::string(kTimeSeekHeader))))
        {
            return *start;
        }
    }
    if (req.has_param("start"))
    {
        return DecimalText::Parse(req.get_param_value("start")).value_or(0.0);
    }
    return 0.0;
}

void ProgressiveStream::SetDlnaHeaders(
    const httplib::Request& req, httplib::Response& res, double startSeconds, double durationSeconds)
{
    res.set_header("transferMode.dlna.org", "Streaming");
    res.set_header("contentFeatures.dlna.org", std::string(mango::DlnaProtocol::kContentFeatures));
    res.set_header("Accept-Ranges", "none");
    if (req.has_header(std::string(kTimeSeekHeader)))
    {
        res.set_header(std::string(kTimeSeekHeader), mango::DlnaProtocol::TimeSeekReply(startSeconds, durationSeconds));
    }
}

ProgressiveReader::ProgressiveReader(std::filesystem::path folder, double startSeconds, StreamCheck check)
    : m_folder(std::move(folder)), m_startSeconds(startSeconds), m_check(std::move(check))
{
}

ProgressiveReader::Step ProgressiveReader::Next(const std::function<bool(const char*, std::size_t)>& write)
{
    if (m_segment.is_open())
    {
        std::array<char, kChunkBytes> buffer{};
        m_segment.read(buffer.data(), buffer.size());
        const auto count = static_cast<std::size_t>(m_segment.gcount());
        if (count > 0)
        {
            if (m_check.noteActivity)
            {
                m_check.noteActivity();
            }
            return write(buffer.data(), count) ? Step::Wrote : Step::Gone;
        }
        m_segment.close();
    }

    if (m_next && *m_next < m_list.segments.size())
    {
        return OpenSegment(*m_next) ? Step::Wrote : Step::Gone;
    }
    return WhenNoSegment();
}

// Every finished segment is sent, or the start isn't converted yet.
ProgressiveReader::Step ProgressiveReader::WhenNoSegment()
{
    if (!m_check.isCurrent())
    {
        return Step::Gone;
    }

    ReadPlaylist();
    if (!m_next)
    {
        m_next = m_list.SegmentAt(m_startSeconds);
    }
    if (m_next && *m_next < m_list.segments.size())
    {
        return OpenSegment(*m_next) ? Step::Wrote : Step::Gone;
    }
    if (m_list.ended || m_check.hasFailed())
    {
        return Step::Ended;
    }
    return Step::Waiting;
}

bool ProgressiveReader::OpenSegment(std::size_t index)
{
    const auto path = m_folder / m_list.segments[index].fileName;
    m_segment.open(path, std::ios::binary);
    if (!m_segment)
    {
        Log::Error(LogCategory::Stream, "progressive stream: can't open {}", m_list.segments[index].fileName);
        return false;
    }
    m_next = index + 1;
    return true;
}

// Keeps the last list when the playlist can't be read or has fewer
// segments (read while ffmpeg replaced it).
void ProgressiveReader::ReadPlaylist()
{
    const auto text = ReadText(m_folder / StreamOutputLayout::kHlsMediaPlaylistName);
    if (!text)
    {
        return;
    }
    auto list = HlsSegmentList::Parse(*text);
    if (list.segments.size() >= m_list.segments.size())
    {
        m_list = std::move(list);
    }
}
