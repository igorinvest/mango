# How Mango is built

**Small parts that barely know each other. That's what makes Mango easy to extend and hard to attack.**

Most media servers grow into one big program. Every feature can reach every other, and a web dashboard sits on the network next to your videos. Mango goes the other way. It's a C++23 engine made of small parts, each with one job, that talk only through narrow interfaces. The apps on macOS, Windows and Linux and the console server are thin layers on top of the same engine.

```text
   macOS app     Windows app     Linux app     Console / service
        └──────────────┴──── commands in, state out ───┘
                                │
                          mango::Engine        one public header
                                │
                             Session           the playback flows
       ┌──────────────┬─────────┴───────┬────────────────────┐
    Library     Stream pipeline     Receivers          Remote streaming
                      │          Chromecast · DLNA       encrypted peer link
                Media backend    · a paired Mango
                   (ffmpeg)      · the app's own player
                      │
          HTTP server: media files only
```

## Parts that don't know about each other

Every part sees only the interface of the next one:

- **The session** runs playback (start, seek, resume, the next episode). It knows "a device" and "a stream". It doesn't know which kind of TV it's talking to, that ffmpeg exists, or what the UI looks like.
- **A receiver** knows one kind of device: how to find it, load a video and control it. Chromecast, DLNA and paired Mangos are each one class behind the same interface.
- **The stream pipeline** turns a file into a stream for a given target. It never learns who will play it, or where.
- **The media backend** is the only part that knows about ffmpeg. Everything else asks it to "probe this file" or "convert this".
- **The HTTP server** serves the current stream's files and nothing else. It knows nothing about sessions, devices or pairing.
- **Remote streaming** pairs Mangos and carries requests between them. It doesn't make streams. When a paired Mango asks for a video, the library's Mango fetches it from its own HTTP server, the same way a TV would.

What that buys you:

- **A new kind of TV is one class.** DLNA support was added this way. Play, seek, resume and playing a folder through worked on it without touching the session.
- **No conversion is one build switch.** `MANGO_CONVERSION=OFF` swaps in an empty media backend. ffmpeg, ffprobe and every process launcher are left out of the build. Pairing, the peer link and the HTTP server don't notice.
- **Remote streaming reuses the whole pipeline without being part of it.** A video played from another home is converted and served by the same code as one played on your own TV.
- **Each part is tested on its own.** Fake media, session and HTTP backends stand in for ffmpeg, the engine and the network. The tests run the real session and remote code with no TV in the room.
- **Platform code lives in its own files** (`_Apple`, `_Windows`, `_Linux`, `_Posix`). The session, the receivers, remote streaming and DLNA have no `#ifdef`s at all. The few left elsewhere sit at the lowest level: a file path, a time call, the video encoders each OS has.

## The player is just another TV

Mango's built-in video player isn't a special mode. To the engine, it's one more device:

- **It's in the device list** next to your Chromecasts and DLNA TVs. You pick it the same way.
- **It plays the same stream.** It gets the same URL from the same HTTP server that a Chromecast would.
- **It reports back like a TV.** Its position and its end go through the same rules as a Chromecast's status. So resume, "watched" and the next episode starting by itself work the same in the app's player as on the TV.
- **A paired Mango's devices are devices too.** "Mum's TV · Mum's PC" appears in your list, and so does her Mango's own player. Play, pause, seek and stop reach them through the same calls as the TV in your living room.

One playback path covers every screen. A feature written for one device works on all of them.

## Secure because there's less to attack

The same design is what keeps Mango safe. Each part exposes only what its one job needs, and control has exactly one way in.

**The HTTP server only serves media.**

- Its routes are the stream files, a cover image and the CORS preflight the Cast player needs. That's all.
- There's no web dashboard and no control API, so there's no login page to guess. There's also no cross-site scripting, no cross-site request forgery, and no way to read your library over HTTP.
- **Stream URLs can't be guessed.** Every stream gets a 128-bit random ID from the operating system's secure random source. Only the current stream answers, and when it stops its URLs stop working.
- **The port is closed most of the time.** It opens when something starts streaming, only on your LAN address (never a VPN or tunnel), and closes when playback ends.
- Every request is checked against DNS rebinding and path traversal. Bodies are capped at 4 KB, and errors go back without internal details.

**Control never comes over HTTP.**

- The apps and the console call the engine directly, in their own process.
- Another Mango controls it only over an authenticated, encrypted link.
- One way in means one authorization system to get right.

**Pairing is device to device. No account, no cloud login.**

- Every Mango has its own Ed25519 key. The private half is kept in the system's secret store (Keychain on macOS, Credential Manager on Windows).
- An invite is short-lived and works once. The QR code carries the inviter's device ID, and both sides prove they know the invite secret over both public keys. So the service that introduces them can't put itself in the middle.
- Every connection offer is signed, bound to its sender, recipient and session, and checked before use. Messages from devices that aren't paired are ignored.
- The Mango with the library decides what a paired device may do. Playing on someone else's player is off until they allow it, per device, and any pairing can be revoked.

**Your video never passes through our servers.** The signaling service only introduces two Mangos to each other. The video goes directly between them over encrypted WebRTC, with no relay in between. Public STUN servers tell each Mango its own internet address, and see nothing else.

**And you don't have to trust our servers at all.** The signaling server is open source too: a small Node.js service in `signal/`, next to the engine. Run it yourself and point Mango at it with `remoteSignalingUrl` in settings.json (see [CONFIGURATION.md](CONFIGURATION.md)). Your Mangos then find each other through your server, not ours.

**Off by default.** Remote streaming does nothing until you turn it on. Without it, Mango makes no connection outside your home network. It never opens ports on your router, needs no certificates and sends no telemetry.

**A bug in one part stays in that part.** The HTTP server has no route to playback control or to the pairing keys. Between Mangos, only stream and cover requests are forwarded, and everything else is refused. Another Mango browsing your library never sees where your files live on disk.

## One engine, every app

Because the apps only draw, the logic is written once:

- starting a stream
- polling the TV
- remembering tracks and positions
- playing a folder through

A fix reaches macOS, Windows, Linux and the console at the same time.

The surface the apps see is small:

- **One public header**, `Engine.hpp`, with the internals hidden behind it.
- **Commands in, JSON state out.** A change made anywhere, in the app, the console or by a paired Mango, shows up in every UI right away.
- **One optional settings struct at launch**, for the data folder, file dialogs, secret store and app version. Pass what your platform has, or nothing: `mango::Engine engine;` is a working server.

That's how the console server works, and it's the quickest way to try the engine yourself. See [DEVELOPERS.md](DEVELOPERS.md).

## What we traded for it

- **C++ costs more per line** than Swift or C#. We pay that once instead of once per platform.
- **JSON between the engine and the apps** is less typed than generated bindings. In return, every language sees the same state, and it's easy to log and test.
- **Plain HTTP on your home network.** Chromecast and DLNA TVs can't fetch media from a home server over TLS. Random per-stream IDs and a port that's closed most of the time limit what that exposes.
- **Both computers stay awake** while you watch from another home, because one relays for the other. On the same network, the TV streams straight from the Mango with the library.
- **No relay server.** Streaming between homes needs a direct connection. A few strict networks (some mobile carriers and office firewalls) block it, and there the link doesn't connect instead of sending your video through a third party.
