#include "PipeReader.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <array>

namespace
{
constexpr std::size_t kChunkBytes = 4096;

HANDLE AsHandle(std::intptr_t handle) { return reinterpret_cast<HANDLE>(handle); }
}  // namespace

PipeReader::PipeReader(std::intptr_t nativeHandle) : m_handle(nativeHandle) {}

PipeReader::~PipeReader()
{
    if (AsHandle(m_handle) != nullptr && AsHandle(m_handle) != INVALID_HANDLE_VALUE)
    {
        CloseHandle(AsHandle(m_handle));
    }
}

// ReadFile fails with ERROR_BROKEN_PIPE once the child's write end is
// closed: the end of the pipe.
std::string PipeReader::Read()
{
    std::array<char, kChunkBytes> buffer{};
    DWORD count = 0;
    if (!ReadFile(AsHandle(m_handle), buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) ||
        count == 0)
    {
        return {};
    }
    return {buffer.data(), static_cast<std::size_t>(count)};
}
