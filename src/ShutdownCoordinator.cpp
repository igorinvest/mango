#include "ShutdownCoordinator.hpp"

#include "log/Log.hpp"
#include "pipeline/library/Library.hpp"
#include "pipeline/playback/PlaybackHistory.hpp"
#include "pipeline/stream/StreamManager.hpp"

void ShutdownCoordinator::StopActiveStream()
{
    // Written before the streams stop and their logs close. Debug builds
    // still show it on stderr.
    Log::Info(LogCategory::Engine, "quitting");
    Log::Flush();

    Library::GetInstance().StopScanning();
    StreamManager::GetInstance().StopUnfinishedStreams();
    // Waited for: the clean-up thread stops with the process.
    StreamManager::GetInstance().CleanUpFolders();
    PlaybackHistory::GetInstance().Flush();
}
