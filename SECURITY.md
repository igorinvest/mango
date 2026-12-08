# Security

What Mango opens on your network, what leaves your computer, what a paired device can do, and
what Mango doesn't protect against. How the code is organized is in
[ARCHITECTURE.md](ARCHITECTURE.md).

## Reporting a vulnerability

Don't open a public issue. Report it privately with **Report a vulnerability** on the
repository's **Security** tab.

## What listens on your network

| What | Port | On by default | When it's open | Setting |
|---|---|---|---|---|
| HTTP server for video | TCP 8080, or the next free port | Yes | Only while something streams. All the time if **Listen only while streaming** is off or **Share library with TVs (DLNA)** is on | Settings → General → **Listen only while streaming** |
| Chromecast discovery | UDP 5353 (mDNS) | Yes | All the time while Mango runs | Settings → General → Look for devices → **Chromecast** |
| DLNA TV discovery | UDP 1900 (SSDP) | Yes | All the time while Mango runs | Settings → General → Look for devices → **DLNA TVs** |
| DLNA library sharing | UDP 1900 (SSDP), plus the HTTP port | No | All the time while it's on | Settings → General → **Share library with TVs (DLNA)** |
| Remote streaming on the local network | TCP 8180, or the next free port, plus mDNS | No | All the time while remote streaming is **Local network only** or **Everywhere** | Settings → **Remote** |

All of these are reachable only from your local network.

Mango never opens ports on your router (no UPnP port mapping) and isn't meant to be reached from
the internet. The HTTP server binds to your LAN address only, not to VPN or tunnel interfaces.

## The HTTP server

TVs fetch video from Mango over plain HTTP. Chromecasts, AirPlay devices and DLNA TVs can't log in
or use TLS with a home server, so these requests have no authentication.

What limits the exposure:

- **It serves only media.** The routes are the stream files, a cover image, the CORS preflight
  the Cast player needs, and the DLNA browse routes when that's on. There's no web interface and
  no control API: nothing on HTTP can start, stop or change playback, read settings or list your
  library (except DLNA browse, below).
- **Stream URLs are random.** Each stream gets a 128-bit random ID from the operating system's
  secure random source. Only current streams answer. When a stream stops, its URLs stop working.
- **Requests are checked.** The `Host` header must be an IP address, `localhost` or a `.local`
  name, which blocks DNS rebinding from web pages. File names are checked against path
  traversal, and only regular files in the stream's folder are served. Request bodies are
  limited to 4 KB. Errors don't include file paths or other internal details.
- **The port is closed most of the time.** By default it opens when a stream starts and closes
  about 30 seconds after playback ends.

### Sharing the library with TVs (DLNA)

**Settings → General → Share library with TVs (DLNA)** is off by default. While it's on:

- Mango announces itself on the local network, and the HTTP port stays open.
- **Any device on the network can list your library and play any video in it.** DLNA has no
  way to log in, so Mango can't tell your TV from another device.
- Only the videos in your library are listed: folder names, file names and covers. Nothing else
  on your disk is.
- Videos shared this way have fixed URLs based on the file's content hash, not random IDs.

Turn it on only on a network you trust.

## Remote streaming

Remote streaming is **Off** by default. While it's off, Mango makes no connection outside your
local network.

### Device keys

- Each Mango creates its own Ed25519 key pair. Its device ID is the SHA-256 of the public key.
  There are no accounts.
- The private key is stored in the Keychain on macOS and in Credential Manager on Windows. On
  Linux it's in `~/.local/share/Mango/remote/identity.json`, readable only by your user.
  Deleting that folder unpairs everything and gives the device a new ID.

### Pairing

- **With a link or QR code** (needs **Everywhere**): the link carries a 128-bit secret and the
  inviting device's ID. It works once and expires after 10 minutes. The signaling service only
  gets a hash of the secret. Both devices prove they know the secret by computing an HMAC over
  both public keys, so the service can't pair itself in between.
- **On the same network** (**Nearby devices**): both screens show a 6-digit code computed from
  both public keys and random values from each side. One side commits to its key before seeing
  the other's, so a device in the middle can't pick keys that produce the same code. You check
  that the codes match and click **Pair** on both.
- A Mango accepts pairing requests only while its **Nearby devices** list is open. Other requests
  are refused without showing a prompt.

### Connections

- Paired Mangos connect with WebRTC. The video and all messages go directly between the two
  devices, encrypted with DTLS. There's no relay server.
- Each connection offer is signed with the sender's device key and names its sender, recipient
  and session. The other side checks the signature against the key it saved when pairing. Offers
  from unpaired devices are ignored.
- The offer includes the DTLS fingerprint, so a server that passes offers along can't take over
  the connection. At most it can drop messages and stop the devices from connecting.

### What a paired device can do

- **A client** (a Mango you share your library with) can list your library and play its videos
  on its own TVs. It sees titles, folder names and covers, but not where the files are on your
  disk. It can't change your library or settings.
- **Allow my clients to stream** in Settings → Remote stops all clients from playing without
  unpairing them. **Remove** unpairs one device.
- **Playing on your TVs:** a paired Mango can start playback on your TVs only after you allow it
  for that device.
- Over the link, only stream and cover requests are forwarded to the HTTP server. Other requests
  are refused.

### What leaves your computer

With **Local network only**, nothing: pairing and connections use the local network only.

With **Everywhere**:

- **The signaling service** (`wss://`, outgoing) sees each connected device's ID and IP address,
  invite hashes, and the signed connection offers, which include the devices' network addresses.
  It doesn't see your library or any video, and it doesn't store anything. How it works, and how
  to run your own, is in [SIGNALING.md](SIGNALING.md).
- **Public STUN servers** (`stun.cloudflare.com`, `stun.l.google.com`) see your public IP
  address. They tell each Mango its internet address and see nothing else.

### On other networks

With remote streaming on, Mango announces itself over mDNS (`_mango._tcp`, with its device ID)
and keeps the local signaling port open on every network the computer joins, including public
Wi-Fi. Other devices there can see that a Mango is present, but they can't pair without the code
being confirmed on your screen, or connect without a paired key.

## Your files and data

- Mango only reads your video files. It never moves, renames or changes them.
- Converted video is written to the logs folder while it plays. It's deleted when it's replaced
  by another video, after a week unwatched, or when Mango quits.
- Settings, the library and logs stay on your computer. Logs include file names and paths, so
  check them before attaching one to a public bug report.
- There's no telemetry, no analytics and no update check.

## What Mango doesn't protect against

- **Other devices on your network.** Video goes over plain HTTP. A device that can see your
  network traffic can watch a stream, or fetch it while it plays. With DLNA sharing on, any
  device on the network can play your library.
- **The internet.** Exposing the HTTP port through port forwarding isn't supported.
- **Your own computer.** Anyone with access to your user account can read Mango's settings,
  library and pairing key.
- **The bundled ffmpeg.** Mango reads every video with ffmpeg. A video crafted to exploit an
  ffmpeg bug would affect Mango too.
