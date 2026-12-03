#include "DlnaServerSetting.hpp"

#include "Settings.hpp"
#include "../log/Log.hpp"

namespace
{
constexpr auto kSettingKey = "dlnaServerEnabled";
}

bool DlnaServerSetting::Get() { return Settings::GetBoolSetting(kSettingKey).value_or(defaultValue); }

void DlnaServerSetting::Set(bool enabled)
{
    Log::Info(LogCategory::Settings, "DLNA media server {}", enabled ? "on" : "off");
    Settings::SetBoolSetting(kSettingKey, enabled);
}
