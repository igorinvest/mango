#pragma once

#include <cstdint>
#include <string>

// The read end of a pipe whose write end a child process holds as its
// stdout (see ChildProcessOptions::stdoutPipe). Closed when destroyed. One
// implementation lives in PipeReader_Posix.cpp, the other in
// PipeReader_Windows.cpp.
class PipeReader
{
   public:
    // Takes ownership of nativeHandle: a file descriptor on macOS and
    // Linux, a HANDLE on Windows.
    explicit PipeReader(std::intptr_t nativeHandle);
    ~PipeReader();

    PipeReader(const PipeReader&) = delete;
    PipeReader& operator=(const PipeReader&) = delete;
    PipeReader(PipeReader&&) = delete;
    PipeReader& operator=(PipeReader&&) = delete;

    // Blocks until bytes arrive and returns them. Empty once the pipe has
    // ended (every write end is closed: the child exited) or can't be
    // read.
    [[nodiscard]] std::string Read();

   private:
    std::intptr_t m_handle;
};
