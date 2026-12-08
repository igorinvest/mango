#include "FingerprintTool.hpp"

#include <system_error>

#include "../../file/File.hpp"
#include "../../log/Log.hpp"
#include "../../media/MediaBackend.hpp"
#include "../../platform/ChildProcess.hpp"
#include "../../platform/ExecutablePath.hpp"

namespace FingerprintTool
{

namespace
{

constexpr std::string_view kToolName = "mango-fingerprint";

// What mango-fingerprint expects: mono 16-bit PCM at this rate.
constexpr int kSampleRate = 11025;

struct WorkFiles
{
    std::filesystem::path pcm;
    std::filesystem::path fingerprint;
    std::filesystem::path log;

    explicit WorkFiles(const std::filesystem::path& folder)
        : pcm(folder / "skip-audio.pcm"), fingerprint(folder / "skip-fingerprint.bin"), log(folder / "skip-ffmpeg.log")
    {
    }

    void Remove() const
    {
        std::error_code error;
        for (const auto* file : {&pcm, &fingerprint, &log})
        {
            std::filesystem::remove(*file, error);
        }
    }
};

bool Decode(const std::filesystem::path& playlist, const WorkFiles& files)
{
    // Background work: it must never slow a conversion someone is watching.
    const AudioDecodeRequest request{.input = playlist, .output = files.pcm, .sampleRate = kSampleRate,
        .logFile = files.log, .lowestPriority = true};
    if (!MediaBackends::Get().DecodeAudio(request))
    {
        Log::Warning(LogCategory::Skip, "decoding {} failed (see {})", File::ToUtf8(playlist), File::ToUtf8(files.log));
        return false;
    }
    return true;
}

bool RunTool(const WorkFiles& files)
{
    const auto tool = ResolveBundledTool(kToolName);
    if (!File::Exists(tool))
    {
        Log::Warning(LogCategory::Skip, "{} isn't next to Mango: no fingerprints", kToolName);
        return false;
    }
    ChildProcess::RedirectOptions options;
    options.lowestPriority = true;
    auto process = ChildProcess::Start(
        tool, {File::ToUtf8(files.pcm), File::ToUtf8(files.fingerprint)}, std::move(options));
    if (!process || !process->Wait())
    {
        Log::Warning(LogCategory::Skip, "{} failed", kToolName);
        return false;
    }
    return true;
}

}  // namespace

std::optional<Fingerprint> Run(const std::filesystem::path& playlist, const std::filesystem::path& workFolder)
{
    const WorkFiles files(workFolder);
    std::optional<Fingerprint> fingerprint;
    if (Decode(playlist, files) && RunTool(files))
    {
        fingerprint = FingerprintFiles::ReadToolOutput(files.fingerprint, 0.0);
    }
    if (fingerprint)
    {
        files.Remove();
    }
    else
    {
        // The ffmpeg log stays for a look; the audio is large.
        std::error_code error;
        std::filesystem::remove(files.pcm, error);
    }
    return fingerprint;
}

}  // namespace FingerprintTool
