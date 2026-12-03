#pragma once

// "Share library with TVs (DLNA)": whether Mango runs as a DLNA media
// server that TVs browse in their own Media/Sources app (browse mode, see
// docs/scope/dlna-scope.md, Part 2). Stored in settings.json as
// "dlnaServerEnabled", off by default so Mango doesn't show up on every TV
// in the house unasked. While on, the HTTP port stays open, whatever
// "Listen only while streaming" says. Playing to a DLNA TV from Mango
// (push) doesn't need it.
class DlnaServerSetting
{
   public:
    static constexpr bool defaultValue = false;

    static bool Get();
    static void Set(bool enabled);
};
