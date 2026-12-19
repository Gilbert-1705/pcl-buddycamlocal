# Security notes

## What is exposed

| Port | Service | Protection |
|---|---|---|
| 80 (`still_port`) | `GET /still`, one JPEG | HTTP Basic (`still_user`, `still_password`); off without a password |

Nothing else listens: no SSH, no telnet, no RTSP in this version.

Since 0.2.0 the camera can call out to Connect Local (only with `pcl_url`
set). Management never reaches the camera from the network: settings, log
requests and restarts travel in the answers to the camera's own requests.

## Decisions

- **Settings are data, not code.** `camera.conf` is read line by line by
  `lp_app.sh` (fixed key names, every value checked) and by `camd` (typed
  keys with ranges). Values never reach `eval`, `.` or `sed` patterns; the
  Wi-Fi name goes into `wpa_supplicant.conf` as hex. Logged errors name the
  key, never the value.
- **Password required.** Without `still_password` (12–64 characters) the
  picture server does not start. There is no default password.
- **Guessing is slow.** A wrong password is answered after 300 ms, and at
  most `still_max_clients` connections are served at once.
- **Slow clients cannot block others.** Each connection has its own thread
  (64 KB stack), 5 s read and write limits, and a 2 KB request limit.
- **Constant-time comparison** of the credentials.
- **Hardening of camd:** stack protector, `_FORTIFY_SOURCE=2`, full RELRO.
- **Nothing in the camera's flash** is changed.
- **Connect Local only over verified TLS.** The camera sends its token only
  to a server whose certificate matches `pcl_pin` (SHA-256) or chains to
  `buddycam/pcl-ca.pem`. There is no switch to skip the check.
- **Paired, not just tokened.** The API token (scope `operate`, made for
  the cameras) only lets a camera ask to be paired. A person pairs it with a
  code that only someone who sees the camera's picture can read. The module
  keeps the SHA-256 of the camera's key, never the key; five wrong codes
  lock pairing for ten minutes.
- **Remote settings are a short, checked list** (picture size, flip,
  quality, interval, clients, user, password, IR-cut, LED), checked in the
  module and again by camd's own parser. Wi-Fi, network, time and the
  `pcl_*` keys can only be changed on the card. A picture password sent
  from the page is kept by the module only until the camera reports it
  applied.
- **Only the pairer may change.** Other operators may look and fetch logs.
- **TLS from a maintained library.** Mbed TLS 3.6 LTS at a pinned commit,
  configured for a TLS 1.2 client only (ECDHE with AES-GCM or
  ChaCha20-Poly1305). With `pcl_pin` the chain is not checked, the server's
  certificate must be exactly the pinned one; the handshake signature still
  proves the server holds its key. Nothing is sent before that check.

## Known limits

- HTTP Basic over plain HTTP: the password is readable for anyone who can
  read the Wi-Fi traffic (WPA2 keeps outsiders out, not other devices on the
  same network). TLS on the camera is planned together with pairing.
- `camera.conf` holds the Wi-Fi and picture passwords and the Connect
  Local token in plain text on the FAT card. Whoever has the card can pair
  nothing with it (pairing needs the code in the picture), but can call the
  module's device API as a not-yet-paired camera.
- Logs fetched from the camera are kept by the module for 24 hours and are
  visible to every operator of Connect Local.
- The camera's key (`buddycam/pcl-id`) and a picture password set from the
  page (`buddycam/remote.conf`) are in plain text on the card, like
  `camera.conf`.
- Connect Local tokens expire (90 days by default, at most 365). The camera
  then stops reporting and logs `pcl_token refused (401)`; it keeps serving
  pictures.
- Connecting does not time out on its own: a server that does not answer
  the TCP handshake holds the client for the system's connect time limit
  (pictures are not affected).
- Mbed TLS must be kept current by hand (pinned commit in
  `scripts/fetch-deps.sh`); Dependabot does not see it.
- `camd` runs as root, like every process on the camera; the stock system
  has no other users.
- The Rockchip libraries and the kernel are the camera's own and cannot be
  checked or updated by this project.
- The boot script's checks were tested with dash, not with the camera's
  BusyBox shell.
