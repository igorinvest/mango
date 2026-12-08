# Mango configuration files

Mango keeps its configuration in JSON files that you can edit by hand. Most of it is also in the
app's **Settings** (see [Transcoding settings](GUIDE.md#transcoding-settings) in the user guide); this
page is for finer control and for what's only in the files.

`stream-profiles.json` and `encoding-defaults.json` are read every time a video starts, so edits
to them apply to the next video without a restart. `settings.json` is only read at startup: quit
Mango before editing it, since changing a setting in the app rewrites it and would undo your
edits.

## Where the files are

- **macOS:** `~/Library/Containers/<Mango's container>/Data/Library/Application Support/Mango/`.
  In Finder, the container folder is listed as **Mango Streaming Server**.
- **Windows (Microsoft Store or `.msix`):**
  `%LOCALAPPDATA%\Packages\<Mango's package>\LocalCache\Roaming\Mango\`. The package folder
  is the one whose name contains `MangoStreamingServer`.
- **Linux:** `~/.local/share/Mango/` (or `$XDG_DATA_HOME/Mango/`).

Settings → Advanced → **Open Settings Folder** opens it.

## Missing and invalid files

If a file is missing, Mango recreates it with the defaults. To undo your changes, delete the
file (or use **Restore Defaults** in Supported Formats). Keep the JSON valid and the key names
exact: if Mango can't read `stream-profiles.json` or `encoding-defaults.json` (because of a
syntax error, a misspelled key or an unknown key), it renames it to
`stream-profiles.json.invalid` (or `encoding-defaults.json.invalid`), so your edits aren't lost,
and writes the defaults in its place. The same goes for `device-profiles.json`. Mango shows a
warning when it does this.

## `encoding-defaults.json`: quality of converted videos

These settings only apply to tracks Mango has to convert. Tracks it copies keep their
original quality.

```json
{
  "presets": {
    "720p":  {"maxWidth": 1280, "maxHeight": 720,  "videoBitrate": "3000k",  "audioBitrate": "192k"},
    "1080p": {"maxWidth": 1920, "maxHeight": 1080, "videoBitrate": "6000k",  "audioBitrate": "256k"},
    "4k":    {"maxWidth": 3840, "maxHeight": 2160, "videoBitrate": "16000k", "audioBitrate": "256k"}
  },
  "videoPixFmt": "yuv420p",
  "audioCodec": "aac"
}
```

- `presets`: one entry per Target Quality. `maxWidth`/`maxHeight` is the largest video that
  quality allows; sizes are compared long side to long side, so a portrait phone video
  (1080×1920) counts as 1080p. The bitrates are picked by the size of the video Mango outputs,
  not by the Target Quality: a 720p file gets the `720p` bitrates even on the 4K setting. Raise
  `videoBitrate` for better picture quality, or lower it if playback stutters.
- `videoPixFmt` and `audioCodec`: leave these as they are unless you know your TV needs
  something else.

Files written by Mango versions before Target Quality used a different format. Mango keeps an
old file as `encoding-defaults.json.invalid` and writes the new defaults; copy your bitrates
over by hand if you'd changed them.

## `stream-profiles.json`: what your TV can play without conversion

This is the file Supported Formats edits. It has one profile per protocol: `dash` for
Chromecast, `hls` for AirPlay and the local player, and `progressive` for DLNA TVs (one MPEG-TS
stream; there's no Supported Formats tab for it, so this file is the only place to change it). A video track is copied when it matches one of the profile's
entries and fits the Target Quality. Otherwise it's converted to H.264.

- `videoCapabilities`: video codecs the TV plays (`h264`, `hevc`, `vp9`, …), each with
  `maxWidth`, `maxHeight` and `maxFps`. A codec can have several entries (for example H.264 at
  4K up to 30 fps and at 1080p up to 60 fps); a video is copied if it fits any of them.
  Changing a codec in Supported Formats replaces its entries, including any fps limits you set
  by hand.
- `audioCapabilities`: audio codecs the TV plays (`aac`, `opus`, …), each with `maxChannels`
  and `maxSampleRate`.
- `rotationSupported`: the **Rotated video** checkbox (`false` if missing).
- `segmentDurationSec`: the length of each streamed chunk in seconds.

Leave the other fields (file names, extensions, subtitle settings) unchanged. A file written by
an earlier version stays valid, but keeps its old defaults: use **Restore Defaults** to pick up
H.265 (HEVC) support for Chromecast.

## `settings.json`: general settings

- `videoTranscodeMode`: `automatic`, `forceDecode` or `forceCopy` (the same as the sidebar
  setting).
- `encodingPreset`: `720p`, `1080p` or `4k` (the Target Quality setting; `1080p` by default).
- `audioLanguages`: preferred audio languages, best first, as language codes (e.g.
  `["jpn", "eng"]`). Empty: the file's default track.
- `subtitleMode`: when subtitles show for a file you didn't pick tracks for: `off`,
  `foreignAudioOnly` (when the audio isn't in one of your languages; the default), `always` or
  `forcedOnly`. Forced subtitles in the audio's language show in every mode but `off`.
- `subtitleLanguages`: preferred subtitle languages, best first. Empty: the same as
  `audioLanguages`.

  Playback never changes these. Tracks you pick are remembered for the file, and their
  languages for the rest of its folder (`folder_tracks.json`).
- `autoplayNextInFolder`: the **Play next video in folder automatically** setting (`true` by
  default).
- `serverPort`: the port where Mango starts looking for one to serve video to your TVs (`8080`
  by default). It takes the first free one from there.
- `listenOnlyWhileStreaming`: opens the HTTP port only while something streams (`true` by
  default).
- `oneStreamAtATime`: **One video at a time** (`false` by default). When on, starting a video
  stops every other video Mango is streaming, a paired Mango's or a DLNA TV's too, and deletes its
  converted files.
- `skipIntrosAndCredits`: **Skip intros and end credits** (`false` by default). When on, Mango
  listens to episodes of a folder as it converts them, at the lowest priority, and finds the
  intro and the end credits most of them share. From then on it skips them while they play: once
  per playback, so seeking back plays them. Credits near the very end finish the episode, so the
  next one starts. They're found once two episodes of a folder are converted, and only when the
  same audio is in each; an episode without them plays as it is.
- `dlnaServerEnabled`: **Share library with TVs (DLNA)** (`false` by default). While it's on, the
  HTTP port stays open whatever `listenOnlyWhileStreaming` says.
- `dlnaServerUuid`: the ID TVs know Mango by when they browse it. Made on first use; leave it as
  it is, or TVs see Mango as a new server.
- `searchChromecast`, `searchDlna`, `showLocalPlayer`: **Look for devices** (all `true` by
  default). Off, Mango doesn't look for Chromecasts or DLNA TVs, or doesn't list its own player
  (AirPlay on macOS, This PC on Windows), and paired Mangos can't push to those either. A paired
  Mango's own devices are always listed.
- `showSystemNotifications`: a notification when a video finishes while Mango's window isn't
  in front (`false` by default).
- `logDebug`: more detail in the logs, from the next launch (`false` by default).
- `streamStartDelayMs`: how long Mango waits after starting the conversion before telling the
  TV to play (in milliseconds, up to `30000`). Raise it if playback fails or stalls right after
  starting.
- `streamStartReadyPercent`: the wait ends early once this percentage of the file has been
  converted (`0` to `100`).
- `remoteStreamingMode`: the **Remote streaming** choice: `"off"` (the default), `"local"`
  (only Mangos on the same network, nothing goes through the internet) or `"everywhere"`. When
  it's missing, an older `remoteStreamingEnabled: true` counts as `"everywhere"`.
- `remoteStreamingAllowed`: **Allow my clients to stream** (`true` by default).
- `remoteDeviceName`: this device's name as paired Mangos see it. They see a change at once
  when connected, else at their next connection. Unset: the computer's name.
- `remoteSignalingUrl`: the signaling service. Release builds have it built in; builds from
  source need it set (see [LINUX.md](LINUX.md#the-signaling-server)).
- `remoteLocalPort`: the port where Mango starts looking for one to talk to Mangos on the same
  network (`8180` by default). It takes the first free one from there, so it stays the same
  from one launch to the next. Set it if another app uses that port, or to open one port in a
  firewall.
- `remoteLocalPortAttempts`: how many ports from `remoteLocalPort` Mango tries before letting
  the system pick any free one (`10` by default, `1` to `100`).
- `remoteRetryMaxSeconds`: the longest wait, in seconds, between tries to reach a paired Mango
  that can't be reached (`900`, 15 minutes, by default; `5` to `86400`). The wait starts at
  5 seconds and doubles after each failed try. A Mango on the same network connects as soon as
  it shows up, whatever the wait.
- `ffmpegFolder` (Linux only): a folder with an `ffmpeg` and `ffprobe` to use when the
  bundled ones lack an encoder (see [LINUX.md](LINUX.md)).
