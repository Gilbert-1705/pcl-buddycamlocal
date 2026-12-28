# Security notes

## What is exposed

| Port | Service | Protection |
|---|---|---|
| 80 (`still_port`) | `GET /still`, one JPEG | HTTP Basic (`still_user`, `still_password`); off without a password |
| 554 (`rtsp_port`) | `/video`, H.264 over RTSP, TCP only | off by default (`rtsp=1` turns it on); RTSP Digest with the same user and password |

Nothing else listens: no SSH, no telnet.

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
- **Video is off until somebody turns it on** (since 0.5.0), on the card or,
  as the person who paired the camera, on the page.
- **Video over TCP only.** RTP travels inside the authenticated RTSP
  connection. A request for UDP or multicast is refused (461), so the camera
  cannot be made to send a stream to a third address.
- **RTSP limits.** Everything but `OPTIONS` needs the password. A nonce is
  random and valid for one connection; three wrong answers close it, each
  after 300 ms. Six connections, two viewers; a connection that does not get
  to `PLAY` within 15 s is closed. Requests are at most 2 KB. A viewer that
  cannot keep up loses frames, not the others. Frames in memory are capped at
  512 KB.
- **Constant-time comparison** of the credentials.
- **Hardening of camd:** stack protector, `_FORTIFY_SOURCE=2`, full RELRO.
- **Nothing in the camera's flash** is changed.
- **Connect Local only over verified TLS.** The camera sends its key only
  to a server whose certificate matches `pcl_pin` (SHA-256) or chains to
  `buddycam/pcl-ca.pem`. There is no switch to skip the check.
- **Paired, no token (since 0.2.1).** The cameras' routes are public
  in Connect Local (approved at install): a camera has no account. Before
  pairing it can only ask to be paired; the module keeps such a request in
  memory for ten minutes, at most 8 at a time, and stores nothing about the
  camera. A signed-in person pairs it with a code that only someone who sees
  the camera's picture can read. After that every request must carry the
  paired key. A token would only have kept strangers from asking; with
  Connect Local inside the home network that is not worth a secret on the
  card that expires every year at the latest. The module
  keeps the SHA-256 of the camera's key, never the key; five wrong codes
  lock pairing for ten minutes.
- **Remote settings are a short, checked list** (picture size, flip,
  quality, interval, clients, user, password, IR-cut, LED, video on/off with
  frame and bit rate), checked in the
  module and again by camd's own parser. Wi-Fi, network, time and the
  `pcl_*` keys can only be changed on the card. A picture password sent
  from the page is kept by the module only until the camera reports it
  applied, or until the camera is unpaired (since 0.4.1).
- **Who may do what.** Every page route that changes something needs a
  signed-in person (since 0.4.0). The person who paired a camera alone may
  rename it, change its settings, ask for its logs, restart it, unpair it
  and offer it an update, and only that person sees its address, settings
  and logs (since 0.4.1). Any person who may operate the module may pair a
  waiting camera and forget one that is not paired (it belongs to nobody).
  Everyone who may view the extension sees the other cameras' names and
  live status, and the address of a camera waiting to be paired.
- **Address of a waiting camera (since 0.4.1).** A `hello` needs no
  credential, and the page makes a link of the address in it. Only private
  addresses (RFC 1918) are taken, so the link cannot lead out of the local
  network.
- **Signed updates (since 0.3.0).** The camera installs only a package whose
  ECDSA P-384 signature checks out against `buddycam/update.pub` on its card,
  whose SHA-256 matches, that holds only `camd`, `VERSION` and `lp_app.sh`,
  and whose version is newer than its own. The module checks the same before
  it offers a package, and offers it only to the camera the pairer chose. The
  key on the card cannot be changed by an update. The previous version stays
  on the card until the new one has reached Connect Local; otherwise the
  start script puts it back (details: [updates.md](updates.md)).
- **Signing key in GitHub (since 0.3.0).** Unlike my Spool Station, whose
  update key never leaves my computer, this project signs in GitHub Actions:
  the private key is the secret `BCL_UPDATE_KEY` of the environment
  `release`, used only by the firmware release workflow on a release I
  publish, and only after my approval there (since 0.4.0; before, a
  repository secret). Whoever can push workflows to the repository and
  approve in that environment can sign. That is the price for releases that
  are built and signed in one place. Keep write access to the repository to
  yourself and the account behind two-factor sign-in. If the key leaks: new
  key, new `update.pub` on every card by hand.
- **TLS from a maintained library.** Mbed TLS 3.6 LTS at a pinned commit,
  configured for a TLS 1.2 client only (ECDHE with AES-GCM or
  ChaCha20-Poly1305). With `pcl_pin` the chain is not checked, the server's
  certificate must be exactly the pinned one; the handshake signature still
  proves the server holds its key. Nothing is sent before that check.

## Known limits

- HTTP Basic over plain HTTP: the password is readable for anyone who can
  read the Wi-Fi traffic (WPA2 keeps outsiders out, not other devices on the
  same network). TLS on the camera is planned together with pairing.
- RTSP Digest uses MD5, because that is what players speak. The password is
  not sent, but somebody who records the login can try passwords against it
  offline: use a long random one (the page makes one). The video itself is
  not encrypted. Turning video on does not make `/still` any safer: it still
  sends the password with HTTP Basic.
- A device on the same network can keep all six RTSP connections busy and
  lock viewers out for as long as it goes on. Pictures and Connect Local are
  not affected.
- `camera.conf` holds the Wi-Fi and picture passwords in plain text on the
  FAT card.
- Anyone who reaches Connect Local can ask to be paired as a camera. That
  pairs nothing (a person has to enter the code from the picture), but
  fills the list on the page with up to 8 requests for ten minutes. Keep
  Connect Local off the internet, or block `/api/v1/modules/…pcl-buddycamlocal/device/`
  at your reverse proxy for outside addresses.
- Somebody who sends requests with a waiting camera's id can replace its
  pairing request; the code entered from the real picture then does not
  match and pairing fails until the camera asks again (10 s). Nothing is
  paired to the wrong key unless the code from that camera's picture is
  known.
- A device in the local network can ask to be paired with its own address
  and would get the picture password if you enter it there. Pair only a
  camera you just started, and compare the address with your router's list.
- Logs fetched from the camera are kept by the module for 24 hours, or until
  the camera is unpaired.
- The camera's key (`buddycam/pcl-id`) and a picture password set from the
  page (`buddycam/remote.conf`) are in plain text on the card, like
  `camera.conf`.
- Connecting gives up after 10 seconds; the camera then tries again after
  30 seconds (pictures are not affected).
- Mbed TLS must be kept current by hand (pinned commit in
  `scripts/fetch-deps.sh`); Dependabot does not see it.
- `camd` runs as root, like every process on the camera; the stock system
  has no other users.
- The Rockchip libraries and the kernel are the camera's own and cannot be
  checked or updated by this project.
- The boot script's checks were tested with dash, not with the camera's
  BusyBox shell. The same holds for its update and rollback steps.
- The clock check in camd (since 0.3.2) uses plain SNTP, like ntpd: a
  device on the network path could set a wrong time while the clock is
  unset, and by up to an hour every 6 hours after that (0.3.3). It only asks
  `ntp_server` from the card and only accepts an answer to its own random
  request stamp. With `pcl_pin` the TLS check does not
  depend on the time.
- The update fallback does not catch a power cut while files are moved, or
  a new `lp_app.sh` that fails before its update block. Then the card has to
  be written again on a computer.
- A signed package is valid for every camera with that key, forever: the
  camera refuses older and equal versions, but nothing revokes a package.
- Signing waits for my approval in the environment `release` (required
  reviewer, only `v*` tags). The key itself stays in GitHub.
