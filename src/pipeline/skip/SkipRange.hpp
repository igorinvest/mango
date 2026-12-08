#pragma once

// A stretch of an episode to skip, in seconds from its start: the intro or
// the end credits most episodes of its folder share (see SkipAnalyzer).
struct SkipRange
{
    double startSeconds = 0.0;
    double endSeconds = 0.0;

    [[nodiscard]] bool Contains(double seconds) const { return seconds >= startSeconds && seconds < endSeconds; }
    [[nodiscard]] double Length() const { return endSeconds - startSeconds; }
    bool operator==(const SkipRange&) const = default;
};
