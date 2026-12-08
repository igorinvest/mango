// Finding intros and end credits (src/pipeline/skip/), with made-up
// fingerprints: random values for each episode's own audio, and a shared
// random piece put at a different place in each, with a few bits flipped
// as re-encoding does.

#include <cmath>
#include <filesystem>
#include <format>
#include <random>

#include "../src/media/ffmpeg/install/FFmpegInstalls.hpp"
#include "../src/pipeline/skip/FingerprintJob.hpp"
#include "../src/pipeline/skip/FolderPieces.hpp"
#include "../src/pipeline/skip/PieceMatcher.hpp"
#include "../src/platform/ChildProcess.hpp"
#include "session/playback/SkipPlayback.hpp"
#include "TestCheck.hpp"

namespace
{

using Values = std::vector<std::uint32_t>;

constexpr double kItem = 0.1238;
constexpr double kWindowSeconds = 600.0;
constexpr double kTolerance = 1.0;

int Items(double seconds) { return static_cast<int>(std::lround(seconds / kItem)); }

std::mt19937& Random()
{
    static std::mt19937 random(20261208);
    return random;
}

Values RandomValues(double seconds)
{
    Values values(Items(seconds));
    for (auto& value : values)
    {
        value = Random()();
    }
    return values;
}

// Up to 2 flipped bits per value.
Values Noisy(const Values& values)
{
    Values noisy = values;
    std::uniform_int_distribution<int> bit(0, 31);
    std::uniform_int_distribution<int> flips(0, 2);
    for (auto& value : noisy)
    {
        for (int i = flips(Random()); i > 0; --i)
        {
            value ^= 1u << bit(Random());
        }
    }
    return noisy;
}

// A window of random audio, with pieces (values, at seconds) put in.
Fingerprint Window(const std::vector<std::pair<const Values*, double>>& pieces, double startSeconds = 0.0)
{
    auto values = RandomValues(kWindowSeconds);
    for (const auto& [piece, at] : pieces)
    {
        const auto noisy = Noisy(*piece);
        std::ranges::copy(noisy, values.begin() + Items(at - startSeconds));
    }
    return {.startSeconds = startSeconds, .itemSeconds = kItem, .values = std::move(values)};
}

bool Near(double actual, double expected) { return std::abs(actual - expected) <= kTolerance; }

// The range of a piece of `seconds` put at `at`, rounded inward.
bool RangeIs(const FolderPieces::Result& result, const std::string& id, double at, double seconds)
{
    const auto found = result.ranges.find(id);
    return found != result.ranges.end() && Near(found->second.startSeconds, at + FolderPieces::kInwardSeconds) &&
           Near(found->second.endSeconds, at + seconds - FolderPieces::kInwardSeconds);
}

std::vector<FolderPieces::Episode> Episodes(const std::vector<Fingerprint>& windows)
{
    std::vector<FolderPieces::Episode> episodes;
    for (std::size_t i = 0; i < windows.size(); ++i)
    {
        episodes.push_back({.id = std::format("e{}", i + 1), .fingerprint = windows[i]});
    }
    return episodes;
}

void PairFindsAShiftedPiece()
{
    const auto intro = RandomValues(60.0);
    const auto a = Window({{&intro, 100.0}});
    const auto b = Window({{&intro, 300.0}});

    const auto match = PieceMatcher::Match(a, b);
    Check(match.stretches.size() == 1 && !match.sameEpisode, "one shared stretch");
    if (match.stretches.size() == 1)
    {
        const auto& stretch = match.stretches.front();
        Check(Near(stretch.aStart, 100.0) && Near(stretch.aEnd, 160.0), "where it is in a");
        Check(Near(stretch.offset, 200.0), "and in b");
    }
    Check(PieceMatcher::Match(Window({}), Window({})).stretches.empty(), "unrelated audio shares nothing");
}

void PairIgnoresSilenceAndDuplicates()
{
    const Values silence(Items(40.0), 0x12345678u);
    Check(PieceMatcher::Match(Window({{&silence, 50.0}}), Window({{&silence, 80.0}})).stretches.empty(),
        "silence isn't a piece");

    const auto episode = Window({});
    auto copy = episode;
    copy.values = Noisy(copy.values);
    const auto match = PieceMatcher::Match(episode, copy);
    Check(match.sameEpisode && match.stretches.empty(), "two copies of one episode are ignored");
}

void FolderIntroAtDifferentPlaces()
{
    const auto intro = RandomValues(60.0);
    const std::vector<double> at{30.0, 95.0, 0.0, 210.0, 47.5};
    std::vector<Fingerprint> windows;
    for (const double seconds : at)
    {
        windows.push_back(Window({{&intro, seconds}}));
    }

    const auto result = FolderPieces::Find(SkipKind::Intro, Episodes(windows));
    Check(result.ranges.size() == at.size(), "found in every episode");
    for (std::size_t i = 0; i < at.size(); ++i)
    {
        Check(RangeIs(result, std::format("e{}", i + 1), at[i], 60.0), std::format("episode {}'s intro", i + 1));
    }
}

void FolderEpisodeWithoutIntro()
{
    const auto intro = RandomValues(50.0);
    const auto result = FolderPieces::Find(SkipKind::Intro,
        Episodes({Window({}), Window({{&intro, 120.0}}), Window({{&intro, 80.0}}), Window({{&intro, 60.0}}),
            Window({{&intro, 100.0}})}));
    Check(result.ranges.size() == 4 && !result.ranges.contains("e1"), "the pilot without it skips nothing");
    Check(RangeIs(result, "e2", 120.0, 50.0), "the others do");
}

void FolderTooFewShareIt()
{
    const auto intro = RandomValues(50.0);
    const auto result = FolderPieces::Find(SkipKind::Intro,
        Episodes({Window({{&intro, 120.0}}), Window({{&intro, 80.0}}), Window({}), Window({}), Window({})}));
    Check(result.ranges.empty(), "2 of 5 isn't two-thirds");
    Check(FolderPieces::RequiredEpisodes(2) == 2 && FolderPieces::RequiredEpisodes(5) == 4 &&
              FolderPieces::RequiredEpisodes(6) == 4,
        "two-thirds, at least 2");
}

void FolderShortenedIntro()
{
    const auto intro = RandomValues(60.0);
    const Values shortened(intro.begin(), intro.begin() + Items(57.0));
    const auto result = FolderPieces::Find(SkipKind::Intro,
        Episodes({Window({{&intro, 40.0}}), Window({{&intro, 70.0}}), Window({{&shortened, 90.0}}),
            Window({{&intro, 20.0}})}));
    Check(result.ranges.size() == 4, "a slightly shortened intro keeps its episode");
    Check(RangeIs(result, "e1", 40.0, 57.0) && RangeIs(result, "e3", 90.0, 57.0),
        "and every episode skips only the shared part");
}

void FolderPicksIntroAndCreditsByPlace()
{
    const auto early = RandomValues(40.0);
    const auto late = RandomValues(45.0);
    std::vector<Fingerprint> windows;
    for (const double shift : {0.0, 30.0, 60.0, 15.0})
    {
        windows.push_back(Window({{&early, 100.0 + shift}, {&late, 400.0 + shift}}));
    }
    const auto episodes = Episodes(windows);

    Check(RangeIs(FolderPieces::Find(SkipKind::Intro, episodes), "e2", 130.0, 40.0), "the earliest is the intro");
    Check(RangeIs(FolderPieces::Find(SkipKind::Credits, episodes), "e2", 430.0, 45.0), "the latest the credits");
}

void FolderPieceTwiceInAnEpisode()
{
    const auto intro = RandomValues(40.0);
    const auto result = FolderPieces::Find(SkipKind::Intro,
        Episodes({Window({{&intro, 50.0}, {&intro, 300.0}}), Window({{&intro, 80.0}}), Window({{&intro, 60.0}}),
            Window({{&intro, 20.0}})}));
    Check(!result.ranges.contains("e1"), "found twice: nothing skipped there");
    Check(result.ranges.size() == 3, "the others still skip it");
}

void FolderFewEpisodesNeedLongerPieces()
{
    const auto shortPiece = RandomValues(20.0);
    Check(FolderPieces::Find(SkipKind::Intro, Episodes({Window({{&shortPiece, 50.0}}), Window({{&shortPiece, 90.0}})}))
              .ranges.empty(),
        "20 s shared by 2 episodes could be chance");

    const auto longPiece = RandomValues(40.0);
    const auto result =
        FolderPieces::Find(SkipKind::Intro, Episodes({Window({{&longPiece, 50.0}}), Window({{&longPiece, 90.0}})}));
    Check(RangeIs(result, "e1", 50.0, 40.0) && RangeIs(result, "e2", 90.0, 40.0), "40 s is enough");
}

void CreditsWindowTimes()
{
    // An end window starting 1,800 s into a 2,400 s episode.
    const auto credits = RandomValues(50.0);
    std::vector<Fingerprint> windows;
    for (const double at : {2300.0, 2320.0, 2290.0})
    {
        windows.push_back(Window({{&credits, at}}, 1800.0));
    }
    const auto result = FolderPieces::Find(SkipKind::Credits, Episodes(windows));
    Check(RangeIs(result, "e2", 2320.0, 50.0), "in the episode's own time");
}

void FingerprintFileRoundTrip()
{
    const auto folder = std::filesystem::temp_directory_path() / "mango-skip-tests";
    std::filesystem::create_directories(folder);
    const auto file = folder / "fingerprint.bin";

    const Fingerprint written{.startSeconds = 1234.5, .itemSeconds = kItem, .values = RandomValues(10.0)};
    Check(FingerprintFiles::Write(file, written), "written");
    const auto read = FingerprintFiles::Read(file);
    Check(read && read->values == written.values && Near(read->startSeconds, 1234.5) &&
              std::abs(read->itemSeconds - kItem) < 1e-6,
        "read back");
    Check(!FingerprintFiles::ReadToolOutput(file, 0.0), "a stored file isn't tool output");
    std::filesystem::remove_all(folder);
}

// ---- Real audio ------------------------------------------------------------
// Episodes ffmpeg makes and encodes like a conversion does (AAC in HLS
// fMP4), fingerprinted by ffmpeg and mango-fingerprint: whether real
// Chromaprint values of re-encoded audio still match.

constexpr double kRealEpisodeSeconds = 300.0;
constexpr double kRealPieceSeconds = 45.0;

// Three voices whose pitches jump every few tenths of a second, drawn from
// a hash of the time and seed: unlike any other seed's.
std::string Tones(double seed, double seconds)
{
    std::string expression;
    for (const auto& [rate, salt] : {std::pair{4, 0.0}, std::pair{3, 1.7}, std::pair{5, 3.1}})
    {
        expression += std::format("{}0.25*sin(2*PI*t*(220+660*abs(sin(floor(t*{})*12.9898+{}))))",
            expression.empty() ? "" : "+", rate, seed + salt);
    }
    return std::format("aevalsrc='{}':s=44100:d={}", expression, seconds);
}

bool MakeEpisode(const std::filesystem::path& folder, double seed, double pieceAt)
{
    std::filesystem::create_directories(folder);
    const auto* install = FFmpegInstalls::Primary();
    const std::vector<std::string> arguments{"-nostdin", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
        Tones(seed, pieceAt), "-f", "lavfi", "-i", Tones(0.5, kRealPieceSeconds), "-f", "lavfi", "-i",
        Tones(seed + 100.0, kRealEpisodeSeconds - pieceAt - kRealPieceSeconds), "-filter_complex",
        "[0][1][2]concat=n=3:v=0:a=1", "-c:a", "aac", "-b:a", "128k", "-f", "hls", "-hls_segment_type", "fmp4",
        "-hls_time", "6", "-hls_playlist_type", "vod", "-hls_fmp4_init_filename", "init.mp4",
        "-hls_segment_filename", (folder / "stream%d.m4s").string(), (folder / "stream.m3u8").string()};
    auto process = install ? ChildProcess::Start(install->ffmpeg, arguments) : nullptr;
    return process && process->Wait();
}

void RealAudioFindsTheIntro()
{
    const auto root = std::filesystem::temp_directory_path() / "mango-skip-real";
    std::filesystem::remove_all(root);
    const std::vector<std::pair<std::string, double>> pieceAt{{"e1", 20.0}, {"e2", 65.0}, {"e3", 100.0}};

    std::vector<FolderPieces::Episode> episodes;
    for (const auto& [id, at] : pieceAt)
    {
        const auto folder = root / id;
        Check(MakeEpisode(folder, static_cast<double>(episodes.size()) * 10.0 + 1.0, at), "ffmpeg made " + id);
        const auto window = SkipKinds::Window(SkipKind::Intro, kRealEpisodeSeconds);
        auto fingerprint = FingerprintJob::Run({.folder = folder, .playlist = PlaylistType::HLS,
                                                   .manifestName = "stream.m3u8"},
            window);
        Check(fingerprint.has_value(), "fingerprinted " + id);
        if (fingerprint)
        {
            episodes.push_back({.id = id, .fingerprint = std::move(*fingerprint)});
        }
    }

    const auto result = FolderPieces::Find(SkipKind::Intro, episodes);
    for (const auto& [id, at] : pieceAt)
    {
        const auto found = result.ranges.find(id);
        Check(found != result.ranges.end() && std::abs(found->second.startSeconds - at) < 2.0 &&
                  std::abs(found->second.endSeconds - (at + kRealPieceSeconds)) < 2.0,
            std::format("{}: the piece at {:.0f} s", id, at));
    }
    std::filesystem::remove_all(root);
}

mango::LibraryEntry Episode(std::optional<SkipRange> intro, std::optional<SkipRange> credits)
{
    mango::LibraryEntry entry;
    entry.fastHash = "e1";
    entry.durationSeconds = 2400.0;
    entry.intro = intro;
    entry.credits = credits;
    return entry;
}

using Converted = mango::SkipPlayback::Converted;
constexpr Converted kAllConverted{.seconds = 2400.0, .completed = true};

void PlaybackSkipsTheIntroOnce()
{
    const auto entry = Episode(SkipRange{60.0, 150.0}, std::nullopt);
    mango::SkipPlayback skips;
    skips.Start("e1");
    Check(!skips.Target(entry, 30.0, kAllConverted), "before the intro");
    Check(skips.Target(entry, 61.0, kAllConverted) == 150.0, "into the intro: to its end");
    Check(!skips.Target(entry, 100.0, kAllConverted), "seeking back into it plays it");

    skips.Start("e1");
    Check(!skips.Target(entry, 149.0, kAllConverted), "too close to its end");
    Check(skips.Target(entry, 70.0, kAllConverted) == 150.0, "a new playback skips it again");

    mango::SkipPlayback other;
    other.Start("e2");
    Check(!other.Target(entry, 70.0, kAllConverted), "another video's playback");
}

void PlaybackWaitsForTheConversion()
{
    const auto entry = Episode(SkipRange{60.0, 150.0}, std::nullopt);
    mango::SkipPlayback skips;
    skips.Start("e1");
    Check(!skips.Target(entry, 61.0, Converted{.seconds = 155.0, .completed = false}), "not converted far enough");
    Check(skips.Target(entry, 62.0, Converted{.seconds = 160.0, .completed = false}) == 150.0, "converted past it");
}

void PlaybackCreditsAtTheEndFinish()
{
    mango::SkipPlayback skips;
    skips.Start("e1");
    const auto atEnd = Episode(std::nullopt, SkipRange{2300.0, 2360.0});
    Check(!skips.Target(atEnd, 2310.0, Converted{.seconds = 2395.0, .completed = false}), "the end isn't converted");
    Check(skips.Target(atEnd, 2310.0, kAllConverted) == 2399.0, "to just before the end");

    skips.Start("e1");
    const auto beforeAScene = Episode(std::nullopt, SkipRange{2100.0, 2160.0});
    Check(skips.Target(beforeAScene, 2110.0, kAllConverted) == 2160.0, "a scene after the credits plays");
}

}  // namespace

std::vector<TestCase> SkipTestCases()
{
    return {
        {"skip: a pair shares a shifted piece", PairFindsAShiftedPiece},
        {"skip: silence and duplicates", PairIgnoresSilenceAndDuplicates},
        {"skip: intro at different places", FolderIntroAtDifferentPlaces},
        {"skip: an episode without the intro", FolderEpisodeWithoutIntro},
        {"skip: too few episodes share it", FolderTooFewShareIt},
        {"skip: a shortened intro", FolderShortenedIntro},
        {"skip: intro and credits by place", FolderPicksIntroAndCreditsByPlace},
        {"skip: a piece twice in an episode", FolderPieceTwiceInAnEpisode},
        {"skip: few episodes need longer pieces", FolderFewEpisodesNeedLongerPieces},
        {"skip: credits in the episode's time", CreditsWindowTimes},
        {"skip: fingerprint files", FingerprintFileRoundTrip},
        {"skip: playback skips the intro once", PlaybackSkipsTheIntroOnce},
        {"skip: playback waits for the conversion", PlaybackWaitsForTheConversion},
        {"skip: credits at the end finish", PlaybackCreditsAtTheEndFinish},
        {"skip: real audio through ffmpeg", RealAudioFindsTheIntro},
    };
}
