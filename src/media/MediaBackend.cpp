#include "MediaBackend.hpp"

#include <mutex>

#if MANGO_NO_CONVERSION
#include "NoMediaBackend.hpp"
#else
#include "ffmpeg/FfmpegBackend.hpp"
#endif

namespace
{
std::mutex backendMutex;
std::unique_ptr<MediaBackend> backend;
}  // namespace

MediaBackend& MediaBackends::Get()
{
    std::lock_guard lock(backendMutex);
    if (!backend)
    {
#if MANGO_NO_CONVERSION
        backend = std::make_unique<NoMediaBackend>();
#else
        backend = std::make_unique<FfmpegBackend>();
#endif
    }
    return *backend;
}

void MediaBackends::SetForTesting(std::unique_ptr<MediaBackend> replacement)
{
    std::lock_guard lock(backendMutex);
    backend = std::move(replacement);
}
