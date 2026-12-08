#pragma once

// "Skip intros and end credits in folders automatically": episodes in a
// folder are fingerprinted from their conversions (see SkipAnalyzer), and
// the session skips the intro and the credits they share (see
// SkipPlayback). Stored in settings.json as "skipIntrosAndCredits"
// (default false).
class SkipSetting
{
   public:
    static constexpr bool defaultValue = false;

    static bool Get();
    static void Set(bool enabled);
};
