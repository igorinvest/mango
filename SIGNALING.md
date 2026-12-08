# The signaling service

Remote streaming over the internet (**Everywhere** in Settings → Remote) needs a way for two
Mangos to find each other. That's the signaling service: a small server both Mangos connect to.
It introduces them, passes a few setup messages between them, and then has no part in the
connection. Video never goes through it.

Streaming at home, and remote streaming set to **Local network only**, don't use it.

## What it does

1. **Each Mango connects** with an outgoing WebSocket over TLS (`wss://`) and proves it holds its
   device key by signing a random challenge. There are no accounts: a device is known only by its
   ID, the SHA-256 of its public key.
2. **Pairing:** the Mango that shares its library registers an invite. It sends only a hash of the
   invite secret; the secret itself is in the link or QR code. When the other Mango joins with the
   link, the service matches the hash, tells each device the other's ID and public key, and deletes
   the invite. An invite works once and expires after 10 minutes at most.
3. **Connecting:** the two Mangos exchange WebRTC offers and answers through the service. After
   that they talk directly, encrypted, and the service isn't involved.

## What it can and can't see

It sees:

- the IP address and device ID of each connected Mango, and when it's connected;
- invite hashes;
- the connection offers and answers, which include the devices' network addresses.

It doesn't see your library, file names, video or anything you play. Everything it knows is in
memory and gone when it restarts. It logs only its start, and the IP address of a client that
hits a rate limit or sends wrong invite secrets.

## Why it doesn't need to be trusted

- **Pairing is checked by the Mangos.** Before saving each other, both devices prove they know
  the invite secret with an HMAC over both public keys. The service only has the hash, so it can't
  pair itself in between.
- **Offers are signed.** Each offer and answer is signed with the sender's device key and checked
  against the key saved at pairing. The offer carries the fingerprint the encryption is bound to,
  so a changed offer is rejected.
- **Unpaired devices are ignored.** The service forwards a message to any connected device, but
  Mango drops messages from devices it isn't paired with.

A broken or hostile service can stop Mangos from finding each other. It can't read or change what
they send.

## Limits

- Messages are at most 64 KB, and each device can send about 10 a second.
- Each IP address can have up to 20 connections. After 10 wrong invite secrets, an address can
  try once a minute; more than that gets it disconnected.
- There's no relay (TURN). If both networks block direct connections, as some mobile carriers and
  office networks do, the two Mangos can't connect.

## Running your own

The service is open source: a Node.js program in `signal/`, with one dependency (`ws`). The
protocol is described in `signal/README.md`.

```sh
cd signal
npm ci --omit=dev
npm start                    # listens on 127.0.0.1:5010; PORT and HOST change that
npm run smoke -- wss://signal.example.com/v1    # checks a running server end to end
```

- **Put a TLS proxy in front of it** (Caddy, nginx, a Cloudflare tunnel), since Mango connects
  with `wss://`. The WebSocket is at `/v1`, and `GET /health` reports its status.
- **Pass on the client's address.** The service reads it from the `CF-Connecting-IP` header,
  which Cloudflare sets. Behind another proxy, have the proxy set that header. Otherwise every
  client looks like the proxy's address, and the limit of 20 connections applies to all of them
  together.
- **Point every Mango at it:** set `remoteSignalingUrl` in settings.json (see
  [CONFIGURATION.md](CONFIGURATION.md)), for example `"wss://signal.example.com/v1"`, and restart
  Mango. Two Mangos only find each other over the internet if they use the same service.
- Requires Node.js 22 or later. It stores nothing, so there's nothing to back up.

The official release builds use a service hosted by the Mango developer, behind Cloudflare.
