#include "PipeReader.hpp"

#include <unistd.h>

#include <array>
#include <cerrno>

namespace
{
constexpr std::size_t kChunkBytes = 4096;
}  // namespace

PipeReader::PipeReader(std::intptr_t nativeHandle) : m_handle(nativeHandle) {}

PipeReader::~PipeReader()
{
    if (m_handle >= 0)
    {
        close(static_cast<int>(m_handle));
    }
}

std::string PipeReader::Read()
{
    std::array<char, kChunkBytes> buffer{};
    while (true)
    {
        const auto count = read(static_cast<int>(m_handle), buffer.data(), buffer.size());
        if (count > 0)
        {
            return {buffer.data(), static_cast<std::size_t>(count)};
        }
        if (count < 0 && errno == EINTR)
        {
            continue;
        }
        return {};
    }
}
