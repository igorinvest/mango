# Mango compared with VLC, Plex and Jellyfin

Mango is a desktop app that plays your video files on a TV: a Chromecast, an AirPlay device
(macOS) or a DLNA TV. There's no server to set up, no account, and nothing to install on the TV.

How it differs from the others:

- **Nothing to install on the TV.** Mango uses the player the TV already has: Chromecast's
  built-in player, AirPlay or the TV's DLNA player. Plex and Jellyfin play through their own
  app on the TV.
- **No setup.** Install the app and pick a file. No Docker, config files or sign-up.
- **Library features.** Mango keeps a library of your folders, converts only what the TV can't
  play, picks audio and subtitles in your language, plays a season episode by episode, and can
  play your library on a TV in another home.
- **Native app** for macOS, Windows and Linux. No containers, ports to open or users to manage.

## Supports Chromecast natively

Chromecast has a built-in player for **DASH**, a streaming format that sends video in short
pieces, with audio and subtitles as separate streams. Mango streams DASH straight to that player.
VLC converts the video into one file and sends that instead. Plex and Jellyfin open their own
receiver apps on the TV.

This means:

- **The standard Cast player.** The TV shows Google's own player, not a third-party app.
- **Fast seeking.** The video comes in short pieces, so a jump starts playing quickly.
- **Track switching.** Video, audio and subtitles are separate streams, so you can change the
  audio language or subtitles in the middle of a movie.
- **Less conversion.** Mango copies what the TV can play and converts only the rest, so the
  picture keeps its quality and the computer does less work.

(On macOS, Mango streams to AirPlay in HLS, the format Apple devices use.)

## Feature table

| | Mango | VLC | Plex | Jellyfin |
|---|---|---|---|---|
| Setup | Install, pick a file | Install, open a file | Install server, sign in, add libraries | Install server, create users, add libraries, set up remote access |
| Runs as | Native app (macOS, Windows, Linux); optional Linux service | Native app | Server + apps | Server, often in Docker |
| Account needed | No | No | Yes (Plex account) | Local users on your server |
| Docker needed | No | No | Optional | Common |
| Cast to Chromecast | Yes, DASH to the built-in player | Yes, one converted file | Yes, through the Plex receiver app | Yes, through the Jellyfin receiver app |
| Cast to DLNA TVs | Yes, play to the TV or browse Mango from the TV | No | Browse the server from the TV | Through the DLNA plugin |
| Cast to AirPlay | Yes (macOS) | No | Yes (from Apple devices) | Limited |
| Media library | Your folders | No | Yes, with posters and info | Yes, with posters and info |
| Converts only what the TV can't play | Yes | Yes | Yes | Yes |
| Subtitle and audio files next to the video | Found and picked automatically | Opened by hand | Yes | Yes |
| Switch tracks during playback | Yes | Yes | Yes | Yes |
| Season plays episode after episode | Yes | With a playlist | Yes | Yes |
| Watch on a TV in another place | Pair two Mangos, no port forwarding | No | Yes (paid plan) | Port forwarding, reverse proxy or VPN |
| Telemetry | None | None | Yes | None |
| Cost | Free for personal use | Free | Free, some features paid | Free |

Plex and Jellyfin change often. Check their own sites for the latest plans and features.

## Mango vs VLC

VLC is a good player for files on your computer, and it can also cast. When it casts, it
converts the whole file into one stream, and you open files one at a time.

Mango is built for casting. It keeps a library of your folders, finds the subtitle and audio
files next to each video, picks your languages, plays a season in order, remembers where you
stopped, and can play your library on a TV in another place. Setup is the same as VLC: install
it and press Play.

## Mango vs Plex

Plex casts well, but it's a larger system: a server, a Plex account you sign in to even at
home, and a paid plan to watch away from home.

Mango only does the casting part. At home, nothing leaves your network: no account, no sign-in,
no usage data. Watching on a TV in another place is free: pair two Mangos with a QR code.
Mango's signaling server only connects the two devices. The video goes directly between them,
encrypted end to end, so the server can't see or change it. The TV plays Mango's streams in its
built-in player, not a separate app.

## Mango vs Jellyfin

Jellyfin is free and open source, but you run it yourself: you install the server (often in
Docker), create users, and set up port forwarding, a reverse proxy or a VPN to watch away from
home, then keep it all updated.

Mango is a desktop app with no setup. Remote streaming works without changing your router
settings.

## What Mango doesn't do

Mango plays your video files on a TV. It isn't a full media center, so it has:

- no posters, descriptions or trailers;
- no user profiles;
- no playback in a web browser, and no phone apps yet;
- no Docker image.

If you need those, use Plex or Jellyfin. You can run them next to Mango on the same folders:
Mango only reads your files and never moves or changes them.

## Learn more

- [README](README.md): what Mango does and how to use it
- [User guide](GUIDE.md): how each feature works, the settings, and the limits
- [LINUX.md](LINUX.md): Mango on Linux, including running it as a service
