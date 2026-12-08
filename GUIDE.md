# Mango user guide

The details behind the [README](README.md): how each feature works, what the settings do, and
what Mango can't do.

- [Playing a folder](#playing-a-folder)
- [DLNA TVs](#dlna-tvs)
- [Remote streaming](#remote-streaming)
- [Supported formats](#supported-formats)
- [External subtitles and audio](#external-subtitles-and-audio)
- [Transcoding settings](#transcoding-settings)
- [Limitations](#limitations)

## Playing a folder

Playing a video from a folder section turns that section into a playlist. When the video ends,
the Now Playing bar shows **Playing next in 5…** with the next video's title, and then plays it
on the same device. **Cancel** stops the chain; **Now** skips the countdown. During playback,
the bar shows **Up next** with a **Next** button to skip ahead by hand.

- **The order is the grid's current sort.** With Name sort, numbers are compared by value, so
  `Episode 2` comes before `Episode 10`. Changing the sort during playback changes what comes
  next. The search box doesn't filter the playlist.
- **Only the videos directly in that folder** are played. At the end of the folder playback
  stops; it doesn't continue into subfolders or the next season's folder. Videos in **Added
  Manually** have no playlist.
- **Each video starts like it would from its Play button:** it resumes if it was half-watched
  (otherwise from the beginning), with your preferred audio and subtitle languages.
- **Only a real ending starts the next video.** Stopping playback, the TV switching to another
  app, or a conversion that failed partway never does.
- **Play next video in folder automatically** in the sidebar turns this off (it's on by
  default). With it off, Up next and Next are hidden too.
- The Mango app has to stay open for the next video to start.

## DLNA TVs

Many TVs without Chromecast or AirPlay (Samsung, LG, Sony, Panasonic and others) have DLNA. Mango
works with them in two ways. DLNA support is basic: a TV either plays the stream or it doesn't.

- **Play to a DLNA TV:** DLNA TVs show up in the sidebar next to the Chromecasts, labeled
  **DLNA**. Pick one and click **Play**, like with a Chromecast. Play, pause, seek, stop and
  **Play next video in folder** work the same way. On Linux, `devices` lists them.
- **Browse Mango from the TV:** turn on **Settings → General → Share library with TVs (DLNA)**
  (`set dlna on` in the Linux console). Mango then shows up in the TV's own media app as
  **Mango on &lt;your computer&gt;**, with your folders and videos, and you pick what to play on the
  TV. It's off by default; while it's on, any device on your local network can browse and play
  your library.

**Limits:**

- No subtitles. The audio is your preferred language's track.
- Video the TV can't play as-is is converted to H.264 up to 1080p, with AAC or AC-3 audio. There's
  no Supported Formats tab for DLNA: change the `progressive` profile in
  [`stream-profiles.json`](CONFIGURATION.md#stream-profilesjson-what-your-tv-can-play-without-conversion).
- Some TVs won't play Mango's stream: DLNA support differs a lot between models.
- **Play to a DLNA TV:** seeking restarts the stream at the new position, with a short black
  screen.
- **Browse Mango from the TV:** videos always start from the beginning, don't show in Now Playing
  and don't update your resume positions. Paired Mangos' libraries aren't listed.

## Remote streaming

Remote streaming lets two Mangos use each other's libraries. The videos are on another Mango,
which converts them and sends them over. The TV still has to be on the same network as the
Mango it plays through.

- A Mango you pair with becomes your **client**: it lists your library and plays your videos on
  its own TV. In the other direction, a Mango whose library you play is your **source**. The
  same two devices can be each other's client and source.
- **Settings → Remote** picks how far it reaches. It's **Off** by default.
  - **Local network only:** pair and stream only with Mangos on the same network. Nothing goes
    through the internet.
  - **Everywhere:** pair and stream with Mangos on any network, through Mango's pairing
    service. Mangos on the same network can still pair from Nearby devices.

### Pairing on your network

1. On both Mangos, open **Settings → Remote** and pick **Local network only** or **Everywhere**.
   Each lists the other under **Nearby devices**.
2. On one of them, pick the other Mango and choose **Play &lt;name&gt;'s library here** or **Share
   this library with &lt;name&gt;**.
3. Both show the same code. Check that it matches and click **Pair** on both.

No link and no internet are needed. Both Mangos must be on the same network, not a guest
network or a Wi-Fi with client isolation.

### Pairing over the internet

This needs **Everywhere**.

1. On the Mango that has the videos, click **Show Pairing Code** under **My clients**. It shows a
   QR code and a link that work once and expire after 10 minutes.
2. On the other Mango, paste the link under **My sources** and click **Pair**.

Both Mangos must be running while they pair. Afterwards, they find each other again on their
own at every launch.

### Playing

However they paired, a source's videos show up in the Media Library under its name, next to
your own. Play them like any other video: pick a TV in the sidebar and click **Play**. **Refresh
Library** loads the source's library again. While a source is offline its videos stay listed,
marked offline.

### Good to know

- Both computers must stay on, awake and running Mango during playback. The source does the
  conversion, so its transcoding settings and hardware matter, not the client's.
- **Allow my clients to stream** stops your clients from playing your library without
  unpairing them. **Remove** unpairs a device; to use it again, pair again.
- Over the internet, the devices find each other through Mango's pairing service, which only
  introduces them. Videos go directly from one Mango to the other, encrypted, and pairing is
  verified end to end, so the service can't read or change them.
- If both networks block direct connections (some mobile and carrier-grade NAT networks do),
  pairing over the internet fails with "Can't connect".
- On Linux, remote streaming also works from the `mango` command and the service: see
  [LINUX.md](LINUX.md#remote-streaming). A Linux machine running the service can be an
  always-on source.

## Supported formats

- **Video files:** `.mkv`, `.mp4`, `.mov`, `.avi`, `.webm`, `.m2ts`, `.ts`. These are the files
  **+** offers and **Add Folder** picks up.
- **Video and audio codecs:** anything ffmpeg can decode — H.264, H.265 (HEVC), VP9, MPEG-2,
  MPEG-4 and more; AAC, AC-3, E-AC-3, DTS, FLAC, Opus, MP3 and more. What your TV plays is
  streamed as-is; everything else is converted on the fly (see
  [Transcoding settings](#transcoding-settings)).
- **HDR:** an HDR video your TV can play as-is is streamed untouched, so it plays in HDR on an
  HDR TV. For 4K HDR files, which are usually HEVC, tick HEVC in Supported Formats and set Target
  Quality to 4K, so they aren't converted.
- **Subtitles:** text tracks built into the file (SRT, ASS/SSA, WebVTT, mov_text) and external
  `.srt`, `.vtt`, `.ass` and `.ssa` files are converted to WebVTT for the TV. Image-based
  subtitles (Blu-ray PGS, DVD and DVB) can't be shown and are left out of the subtitle menu.
- **External audio:** `.mka`, `.ac3`, `.eac3`, `.dts`, `.aac`, `.m4a`, `.flac`, `.mp3`, `.opus`
  (see below).

## External subtitles and audio

Subtitle and audio files that sit next to a video show up in its audio/subtitle menu, after the
tracks built into the file. Picking one works like picking a built-in track, on Chromecast and
AirPlay, before playback or mid-stream.

- **Subtitles:** `.srt`, `.vtt`, `.ass`, `.ssa`. Files that aren't UTF-8 (for example older
  Cyrillic or Central European subtitles) are converted automatically.
- **Audio:** `.mka`, `.ac3`, `.eac3`, `.dts`, `.aac`, `.m4a`, `.flac`, `.mp3`, `.opus` — typically
  a dub shipped as a separate file.

**Which files are found.** For a video named `Movie.mkv`, the same rules apply to subtitles and
audio:

- **Named after the video**, next to it or in any folder up to 3 levels below it:
  `Movie.srt`, `Movie.en.forced.srt`, `Movie.rus.ac3`, `Extras/Audio/Movie.mka`. The name must
  start with the video's name followed by `.`, `_` or `-` — `Movie 2.srt` belongs to
  `Movie 2.mkv`, not `Movie.mkv`.
- **Any file in a subtitles or audio folder** next to the video, and in that folder's subfolders,
  when none there is named after the video (a single movie's release):
  - subtitles: `Subs`, `Subtitles`, `<anything> Subs` (`RUS Subs`), `<anything> Subtitles`;
  - audio: `Audio`, `Sound`, `Sounds`, `<anything> Sound` (`Rus Sound`), `<anything> Sounds`;
  - a folder named after the video counts too: `Subs/Movie/2_English.srt`.

  When a folder holds files for several episodes, each episode only gets the files named after
  it.
- **Another episode's folder is skipped:** `Subs/S01E02/` is never searched for `S01E01.mkv`.

**Language and tags** are read from the file name: `Movie.en.srt`, `Movie.English.srt`,
`Movie.rus.ac3`. When the name has no language, it's taken from the folders the file is in, so
`RUS Subs/[Studio]/Movie.Studio.ass` and `Rus Sound/LostFilm/Movie.mka` are Russian. `forced`,
`sdh`/`hi`/`cc` and `commentary` in the name are recognized too. A file with no recognizable
language is still listed (by its file name); it just isn't picked automatically by language.

**Default tracks.** The preferred audio and subtitle languages apply across built-in and
external tracks alike: if you usually watch with Russian audio, a Russian `.mka` is picked even
when the video has no built-in Russian track. When both have the same language, the built-in
track wins.

## Transcoding settings

The sidebar's transcode mode covers most cases:

- **Automatic** copies the video as-is when your TV can play it, and converts it otherwise.
- **Force Decode** always converts the video. Use it when a TV won't play a copied file.
- **Force Copy** never converts the video. It's the fastest option, but only works if your TV
  supports the file's format.

The rest is in **Settings** (the gear next to the status in the sidebar, or ⌘, on macOS and
Ctrl+, on Windows). Every setting there applies right away.

**Target Quality** (720p, 1080p or 4K, in Settings → Video) caps the size of the video
Mango streams. Converted video is scaled down to fit it, never up, and a file larger than the
target is converted even if your TV could play it as-is. Lower it if playback stutters on weak
Wi-Fi. Force Copy ignores it.

**Supported Formats** (in Settings → Video) tells Mango what your TV plays, so Automatic knows
what it can copy:

- **Video:** for each codec, the highest resolution your TV plays it at, or **Not supported**
  to always convert files in that codec. Older Chromecasts (before Chromecast with Google TV)
  can't play H.265 (HEVC): set it to Not supported for them.
- **Rotated video:** tick it if your TV shows phone recordings upright when they're copied.
  Unticked, rotated videos are always converted, which fixes their orientation.
- **Audio:** ticked codecs are copied, unticked ones are converted to AAC.

On macOS there's a tab for Chromecast and one for AirPlay. Changes apply to the next video you
play.

**Languages** (in Settings) sets your preferred audio and subtitle languages and when subtitles
show. **Advanced** turns on debug logging (from the next launch) and opens the logs and
settings folders.

For finer control (bitrates, the formats each protocol copies, and settings that aren't in the
app), Mango keeps its configuration in JSON files you can edit by hand: see
[CONFIGURATION.md](CONFIGURATION.md). Settings → Advanced → **Open Settings Folder** opens them.

## Limitations

- **One video per app.** Starting another video from the app stops the one it was playing, without
  asking, even on another TV. But each paired Mango playing your library and each TV browsing it
  over DLNA has its own video, playing at the same time as yours: none of them stops the others.
  Each conversion adds CPU or GPU load. Settings → General → **One video at a time** brings back
  a single video for everyone: starting one stops every other.
- **Converted videos take disk space.** The converted video is written to disk while it plays, in
  the `streams` folder, one folder per TV, next to that stream's log (Settings → Advanced →
  **Open Logs Folder** opens it). It's kept while it's the latest one of the app, a
  paired Mango or a browsing TV, so replaying it starts right away. It's deleted, keeping its logs, once
  that one starts another video, or after a week nobody watched it. Quitting keeps a finished
  video, so a TV still playing it can continue after Mango restarts. An unfinished one is
  deleted. A long conversion
  can take several gigabytes.
- **Same network.** Chromecast and DLNA TVs are found only on the computer's own network: not
  from a guest network, another VLAN or subnet, or a Wi-Fi with client isolation. To play from
  elsewhere, use [Remote streaming](#remote-streaming).
- **Mango has to keep running.** Playback stops if Mango quits or the computer shuts down or goes
  to sleep. Playing the next video in a folder also needs Mango running.
- **Converted video is H.264.** A video your TV can't play as-is (HEVC, VP9 and so on, when they
  aren't ticked in Supported Formats) is converted to H.264. Audio it can't play is converted to
  AAC.
- **Converted HDR looks washed out.** Conversion makes standard (SDR) video without adjusting
  HDR's colors and brightness, so a converted HDR video looks pale. HDR stays HDR only when it's
  streamed as-is (see [Supported formats](#supported-formats)).
- **No image-based subtitles.** Blu-ray PGS, DVD and DVB subtitles can't be shown.
- **Platforms.** The macOS app runs on Apple silicon Macs only. Windows and Linux builds are for
  x64; there's no ARM build yet.

DLNA TVs and remote streaming have a few limits of their own: see [DLNA TVs](#dlna-tvs) and
[Remote streaming](#good-to-know).
