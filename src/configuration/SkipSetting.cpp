#include "SkipSetting.hpp"

#include "Settings.hpp"
#include "../log/Log.hpp"

namespace
{
constexpr auto kSettingKey = "skipIntrosAndCredits";
}

bool SkipSetting::Get() { return Settings::GetBoolSetting(kSettingKey).value_or(defaultValue); }

void SkipSetting::Set(bool enabled)
{
    Log::Info(LogCategory::Skip, "skipping intros and end credits {}", enabled ? "on" : "off");
    Settings::SetBoolSetting(kSettingKey, enabled);
}
