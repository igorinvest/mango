#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>

#include "httplib.h"
#include "pipeline/stream/StreamManager.hpp"
#include "server/HlsSegmentList.hpp"

class FileRecord;

// /stream/<id>/stream.ts of a Progressive stream (DLNA): the MPEG-TS
// segments ffmpeg writes, joined into one chunked response as they're
// finished. Starts at the segment that contains ?start=<seconds> or the
// TV's TimeSeekRange.dlna.org, and waits for segments not converted yet.
class ProgressiveStream
{
   public:
    // Answers GET and HEAD (httplib sends HEAD here without the body).
    static void Serve(
        const httplib::Request& req, httplib::Response& res, const FoundStream& stream, const std::string& streamId);

   private:
    // Where the response starts, from ?start= or the TimeSeekRange header.
    [[nodiscard]] static double StartSeconds(const httplib::Request& req);
    static void SetDlnaHeaders(
        const httplib::Request& req, httplib::Response& res, double startSeconds, double durationSeconds);
};

// Reads the joined stream for one response, a chunk at a time.
class ProgressiveReader
{
   public:
    enum class Step
    {
        Wrote,
        // The next segment isn't finished yet.
        Waiting,
        // Every segment sent, or the conversion failed.
        Ended,
        // The stream was stopped or replaced, or the client went away.
        Gone,
    };

    // isCurrent tells whether streamId is still the current stream, and
    // whether its conversion failed (see StreamManager).
    struct StreamCheck
    {
        std::function<bool()> isCurrent;
        std::function<bool()> hasFailed;
        // A chunk was served (see StreamActivity).
        std::function<void()> noteActivity;
    };

    ProgressiveReader(std::filesystem::path folder, double startSeconds, StreamCheck check);

    // Writes the next chunk through write (false: the client is gone).
    [[nodiscard]] Step Next(const std::function<bool(const char*, std::size_t)>& write);

   private:
    [[nodiscard]] Step WhenNoSegment();
    [[nodiscard]] bool OpenSegment(std::size_t index);
    void ReadPlaylist();

    std::filesystem::path m_folder;
    double m_startSeconds;
    StreamCheck m_check;
    HlsSegmentList m_list;
    // The next segment to open; unset until the start segment is known.
    std::optional<std::size_t> m_next;
    std::ifstream m_segment;
};
