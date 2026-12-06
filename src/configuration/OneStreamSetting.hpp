#pragma once

// "One video at a time": every stream start stops every other stream -
// another paired Mango's, a TV browsing Mango - and deletes its converted
// files, as Mango did before several streams at once. Stored in settings.json as
// "oneStreamAtATime" (default false).
class OneStreamSetting
{
   public:
    static constexpr bool defaultValue = false;

    static bool Get();
    static void Set(bool enabled);
};
