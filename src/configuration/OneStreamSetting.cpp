#include "OneStreamSetting.hpp"

#include "Settings.hpp"
#include "../log/Log.hpp"

namespace
{
constexpr auto kSettingKey = "oneStreamAtATime";
}

bool OneStreamSetting::Get() { return Settings::GetBoolSetting(kSettingKey).value_or(defaultValue); }

void OneStreamSetting::Set(bool enabled)
{
    Log::Info(LogCategory::Stream, "one video at a time {}", enabled ? "on" : "off");
    Settings::SetBoolSetting(kSettingKey, enabled);
}
