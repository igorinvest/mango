#include "Fingerprint.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>

namespace SkipKinds
{

std::string_view Name(SkipKind kind) { return kind == SkipKind::Intro ? "intro" : "credits"; }

SkipRange Window(SkipKind kind, double durationSeconds)
{
    const double length = std::min(kWindowSeconds, durationSeconds / 2.0);
    if (kind == SkipKind::Intro)
    {
        return {.startSeconds = 0.0, .endSeconds = length};
    }
    return {.startSeconds = durationSeconds - length, .endSeconds = durationSeconds};
}

}  // namespace SkipKinds

namespace FingerprintFiles
{

namespace
{

constexpr std::array<char, 4> kToolMagic{'M', 'F', 'P', '2'};
constexpr std::array<char, 4> kStoredMagic{'M', 'S', 'K', '2'};

// More values than any window can have (20 minutes is about 9,700).
constexpr std::uint32_t kMaxValues = 1'000'000;

void WriteUint32(std::ostream& output, std::uint32_t value)
{
    const std::array<char, 4> bytes{static_cast<char>(value & 0xff), static_cast<char>((value >> 8) & 0xff),
        static_cast<char>((value >> 16) & 0xff), static_cast<char>((value >> 24) & 0xff)};
    output.write(bytes.data(), bytes.size());
}

std::optional<std::uint32_t> ReadUint32(std::istream& input)
{
    std::array<unsigned char, 4> bytes{};
    if (!input.read(reinterpret_cast<char*>(bytes.data()), bytes.size()))
    {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
}

bool ReadMagic(std::istream& input, const std::array<char, 4>& magic)
{
    std::array<char, 4> read{};
    return input.read(read.data(), read.size()) && read == magic;
}

std::optional<std::vector<std::uint32_t>> ReadValues(std::istream& input)
{
    const auto count = ReadUint32(input);
    if (!count || *count > kMaxValues)
    {
        return std::nullopt;
    }
    std::vector<std::uint32_t> values;
    values.reserve(*count);
    for (std::uint32_t i = 0; i < *count; ++i)
    {
        const auto value = ReadUint32(input);
        if (!value)
        {
            return std::nullopt;
        }
        values.push_back(*value);
    }
    return values;
}

}  // namespace

std::optional<Fingerprint> ReadToolOutput(const std::filesystem::path& file, double startSeconds)
{
    std::ifstream input(file, std::ios::binary);
    if (!ReadMagic(input, kToolMagic))
    {
        return std::nullopt;
    }
    const auto sampleRate = ReadUint32(input);
    const auto itemSamples = ReadUint32(input);
    const auto delaySamples = ReadUint32(input);
    auto values = ReadValues(input);
    if (!sampleRate || *sampleRate == 0 || !itemSamples || *itemSamples == 0 || !delaySamples || !values)
    {
        return std::nullopt;
    }
    const auto rate = static_cast<double>(*sampleRate);
    return Fingerprint{.startSeconds = startSeconds + *delaySamples / rate / 2.0,
        .itemSeconds = *itemSamples / rate,
        .values = std::move(*values)};
}

// The start is stored in whole milliseconds and the item duration in whole
// microseconds, so the file reads the same on every platform. Written in
// place, never renamed over: on Windows a rename fails while anything (an
// antivirus scan) has the file open. A file cut off by a crash fails Read,
// its count no longer matching, and the window is then fingerprinted again.
bool Write(const std::filesystem::path& file, const Fingerprint& fingerprint)
{
    std::ofstream output(file, std::ios::binary | std::ios::trunc);
    output.write(kStoredMagic.data(), kStoredMagic.size());
    WriteUint32(output, static_cast<std::uint32_t>(std::lround(fingerprint.startSeconds * 1000.0)));
    WriteUint32(output, static_cast<std::uint32_t>(std::lround(fingerprint.itemSeconds * 1'000'000.0)));
    WriteUint32(output, static_cast<std::uint32_t>(fingerprint.values.size()));
    for (const auto value : fingerprint.values)
    {
        WriteUint32(output, value);
    }
    output.flush();
    return static_cast<bool>(output);
}

std::optional<Fingerprint> Read(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary);
    if (!ReadMagic(input, kStoredMagic))
    {
        return std::nullopt;
    }
    const auto startMs = ReadUint32(input);
    const auto itemUs = ReadUint32(input);
    auto values = ReadValues(input);
    if (!startMs || !itemUs || *itemUs == 0 || !values)
    {
        return std::nullopt;
    }
    return Fingerprint{
        .startSeconds = *startMs / 1000.0, .itemSeconds = *itemUs / 1'000'000.0, .values = std::move(*values)};
}

}  // namespace FingerprintFiles
