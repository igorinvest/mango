#pragma once

#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "ChangeListener.hpp"

class Settings {
public:
  Settings(const Settings&) = delete;
  Settings& operator=(const Settings&) = delete;
  Settings(Settings&&) = delete;
  Settings& operator=(Settings&&) = delete;

  static Settings& GetInstance()
  {
    static Settings instance;
    return instance;
  }

  static std::optional<std::string> GetStringSetting(const std::string &key);
  static void SetStringSetting(const std::string &key, const std::optional<std::string> &value);

  // std::nullopt when key is unset, null, or holds a string.
  static std::optional<int> GetIntSetting(const std::string &key);

  // std::nullopt when key is unset, null, or holds a non-bool.
  static std::optional<bool> GetBoolSetting(const std::string &key);
  static void SetBoolSetting(const std::string &key, bool value);

  // Empty when key is unset, null, or holds anything but a list of strings.
  static std::vector<std::string> GetStringListSetting(const std::string &key);
  static void SetStringListSetting(const std::string &key, const std::vector<std::string> &value);

  // Called after every setter, on the setter's thread, without the lock.
  // In-process only: settings.json is read once at start, so a change
  // another process saves there is seen at the next start.
  static void SetChangeListener(ChangeListener::Handler handler);

 private:
  using SettingValue = std::optional<std::variant<bool, int, std::string, std::vector<std::string>>>;

  Settings();

  // Callers hold m_mutex.
  void Load();
  void Save();
  [[nodiscard]] static std::filesystem::path FilePath();

  // Guards m_settings: settings are read from HTTP and stream threads and
  // written from the session thread.
  mutable std::mutex m_mutex;
  ChangeListener m_changes;

  std::unordered_map<std::string, SettingValue> m_settings = {
      // Track preferences (see TrackPreferencesStore).
      {"audioLanguages", std::vector<std::string>{}},
      {"subtitleMode", "foreignAudioOnly"},
      {"subtitleLanguages", std::vector<std::string>{}},
      {"streamsFolder", "streams"},
      {"libraryMetadataFolder", "library-metadata"},
      {"videoTranscodeMode", "automatic"},
      {"encodingPreset", "1080p"},
      {"streamStartDelayMs", 3000},
      {"streamStartReadyPercent", 10},
      {"autoplayNextInFolder", true},
      // Where the HTTP server starts looking for a free port (see
      // NetworkUtils::FindAvailablePort).
      {"serverPort", 8080},
      {"listenOnlyWhileStreaming", true},
      // One video at a time, as before several streams (see OneStreamSetting).
      {"oneStreamAtATime", false},
      // Skipping intros and end credits in folders (see SkipSetting).
      {"skipIntrosAndCredits", false},
      // DLNA media server (browse mode, see DlnaServerSetting). Off by default.
      {"dlnaServerEnabled", false},
      // Made once on first start (see DlnaServerIdentity), so TVs keep
      // seeing the same server.
      {"dlnaServerUuid", std::nullopt},
      // Remote streaming (see src/remote/RemoteStreaming.hpp). Mode "off",
      // "local" or "everywhere"; unset: from the older
      // "remoteStreamingEnabled" (true: "everywhere"), else "off". An unset
      // name is the host name. No signaling URL: stays disconnected.
      // remoteStreamingAllowed false refuses paired devices' connections
      // (pairing still works, and turns it back on).
      {"remoteStreamingMode", std::nullopt},
      {"remoteStreamingAllowed", true},
      {"remoteDeviceName", std::nullopt},
      // Where local signaling starts looking for a free port (see
      // src/remote/local/LocalNetwork.cpp). Like serverPort.
      {"remoteLocalPort", 8180},
      // How many ports from there local signaling tries before the system
      // picks one (1 to 100).
      {"remoteLocalPortAttempts", 10},
      // The longest wait between tries to reach a source that's offline,
      // in seconds (see src/remote/link/PeerConnections.cpp).
      {"remoteRetryMaxSeconds", 900},
      {"remoteSignalingUrl", std::nullopt},
      // false: B always plays a peer's stream through its own relay, even
      // when the TV could fetch it from the peer (see
      // src/remote/streaming/DirectPath.hpp). For troubleshooting; no UI.
      {"remoteDirectPlayback", true},
      // The app session's (see src/session/SessionCore.cpp).
      {"librarySortOrder", "dateAdded"},
      {"lastUsedDevice", std::nullopt},
      // Debug-level lines in Release builds (see src/log/Log.cpp).
      {"logDebug", false},
      // The apps' system notifications (see src/session/SessionState.hpp).
      {"showSystemNotifications", false}};
};
