# Mango Streaming Server

A lightweight app for macOS, Windows and Linux that plays the videos on your computer on your TV.
Pick a file, and Mango casts it to a Chromecast, AirPlay device or DLNA TV, converting it on
the fly only when the TV can't play it as-is.

**Nothing to install on the TV.** Mango plays through the player your TV already has, so
there's no TV app to install, sign in to or keep updated.

<img width="512" height="336" alt="Windows screenshot" src="https://github.com/user-attachments/assets/29a60d9f-9390-4df5-9b1e-6f8127dfc4ca" />
<img width="1165" height="788" alt="MacOS screenshot" src="https://github.com/user-attachments/assets/1bd44631-1d3d-45ea-9f5a-e07f40215bf7" />

## Why Mango?

A lightweight alternative to Plex and Jellyfin, for when you just want to watch a movie on your TV:

- **No TV app.** Chromecasts play Mango's stream in their own built-in player, and AirPlay
  and DLNA TVs in theirs. Nothing to install on the TV, on any of them.
- **Zero setup.** No server, no Docker, no account. Pick a file and play it, or add a folder
  to build a library.
- **Private.** No sign-up, no telemetry. Your library stays on your computer, and only pairing
  over the internet, which is off until you turn it on, uses an outside service.
- **Native.** A small native app that starts instantly.
- **Converts only when needed**, using your computer's hardware encoder when there is one.
- **Audio and subtitle tracks** built into the file or next to it, picked by your preferred
  language and switchable mid-stream.
- **Folders play as playlists**, so a season plays through on its own.
- **Works without a Chromecast:** most smart TVs speak DLNA.
- **Or watch on the computer:** the macOS and Windows apps have a built-in player.

Mango doesn't try to be a full media server: no metadata libraries, user accounts or streaming
to browsers and phones. [COMPARISON.md](COMPARISON.md) compares Mango with VLC, Plex and Jellyfin.

## Three ways to stream

- **Local streaming:** your computer plays its own videos on a TV on its network. Nothing to
  set up.
- **Pairing on your network:** two Mangos on the same network pair with a code, and each plays
  the other's library on its own TV. Nothing goes through the internet.
- **Pairing over the internet:** the same, between Mangos on different networks: your home
  computer and a laptop at a holiday house, for example.

|                    | Local streaming      | Pairing on your network   | Pairing over the internet |
| ------------------ | -------------------- | ------------------------- | ------------------------- |
| **Videos from**    | This computer        | A Mango on your network   | A Mango anywhere          |
| **Setup**          | None                 | Pair once, with a code    | Pair once, with a link    |
| **Pairing service** | Not used            | Not used                  | Introduces the two Mangos |
| **Video travels**  | Over your network    | Over your network         | Over the internet, directly between the Mangos, encrypted |
| **Converts video** | This computer        | The Mango with the video  | The Mango with the video  |
| **Turned on in**   | Always on            | Settings → Remote → **Local network only** | Settings → Remote → **Everywhere** |

In all three, the TV is on the same network as the Mango it plays through.

## Download

Get Mango for Windows from the
[Microsoft Store](https://apps.microsoft.com/detail/9NRNZQHLVB5F), or grab the latest build for
any platform from the [Releases](https://github.com/igorinvest/mango/releases) page.

### macOS

Unzip it and drag **Mango Streaming Server.app** to your Applications folder.

This build isn't notarized by Apple, so macOS Gatekeeper will warn that it's from an
"unidentified developer" the first time you open it. This is expected — pick **one** of the
following:

- Right-click (or Control-click) the app → **Open** → confirm **Open** in the dialog.
- Or open **System Settings → Privacy & Security**, scroll down, and click **Open Anyway** next
  to the Mango Streaming Server entry.
- Or, in Terminal: `xattr -cr "/Applications/Mango Streaming Server.app"`

You only need to do this once.

### Windows

The easiest way (and the latest version) is the [Microsoft Store](https://apps.microsoft.com/detail/9NRNZQHLVB5F), which
installs and updates Mango for you.

To install from Releases instead, download `MangoStreamingServer.cer` and the `.msix` package
from the release, then:

1. Right-click `MangoStreamingServer.cer` → **Install Certificate** → **Local Machine** → place it
   in the **Trusted People** store. This isn't signed by a public certificate authority, so
   Windows needs to be told to trust it first — the equivalent of the macOS Gatekeeper step above.
   You only need to do this once.
2. Double-click the `.msix` file → **Install**.

### Linux

Download `mango-desktop_<version>_amd64.deb` from the release, then:

```sh
sudo apt install ./mango-desktop_<version>_amd64.deb
```

It adds **Mango** to the app menu. To run Mango with no window, as a console server or a
background service, install the `mango` package instead: see [LINUX.md](LINUX.md).

## Requirements

- **macOS** 15.7 or later, on Apple silicon.
- **Windows** 10 version 1809 (build 17763) or later, x64.
- **Linux:** Ubuntu 24.04 or later, or Debian 13 or later, x64.
- A Chromecast (or other Google Cast device), an AirPlay device (macOS only) or a DLNA TV on the
  same network as your computer.

## Getting started

1. Launch **Mango Streaming Server**. Your TVs show up in the sidebar as Mango finds them.
2. Click **+** to add a video, or **Add Folder** to add every video in a folder.
3. Pick a TV in the sidebar and click **Play**. Use the card's menu to pick audio and subtitle
   tracks, and the bar at the bottom to pause, seek or switch tracks.

Mango resumes where you left off, and after a video from a folder it plays the next one.

To play another computer's videos, turn on remote streaming in **Settings → Remote** on both
and pair them, from **Nearby devices** on the same network or with a pairing link from
anywhere: see [Remote streaming](GUIDE.md#remote-streaming).

## Learn more

The [user guide](GUIDE.md) has the details:

- [Playing a folder](GUIDE.md#playing-a-folder) and [DLNA TVs](GUIDE.md#dlna-tvs)
- [Remote streaming](GUIDE.md#remote-streaming): pairing, playing, and what to know
- [Supported formats](GUIDE.md#supported-formats) and
  [external subtitles and audio](GUIDE.md#external-subtitles-and-audio)
- [Transcoding settings](GUIDE.md#transcoding-settings) and
  [limitations](GUIDE.md#limitations)

Also: [CONFIGURATION.md](CONFIGURATION.md) for the settings files, [LINUX.md](LINUX.md) for
running Mango with no window on Linux, and [DEVELOPERS.md](DEVELOPERS.md) for building from source.

## License

Mango's source is published under the [PolyForm Noncommercial License 1.0.0](https://polyformproject.org/licenses/noncommercial/1.0.0): free to use,
change and share for noncommercial purposes. The license grants no rights to the Mango name or logo.

Mango bundles `ffmpeg`/`ffprobe` binaries built under the LGPL license (no GPL-only components
enabled). See the [FFmpeg project](https://ffmpeg.org/legal.html) for details.
