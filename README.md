# BuddyCam Local (pcl-buddycamlocal)

[Deutsch](README.de.md)

Local firmware for the Buddy3D printer camera, to be managed from
Prusa Connect Local. The camera talks to nothing but your own network: no
vendor app, no cloud.

> **Status: 0.5.0.** Tested on a Buddy3D camera of a Prusa CORE One:
> pictures over HTTP, RTSP video, pairing, status, settings, logs, restart
> and signed updates with fallback, all from Connect Local and without an
> API token. Use at your own risk; see
> [Security](#security).

You need two parts:

- **The firmware**, on the camera's microSD card. The stock firmware in the
  camera's flash is not touched: take the card out and the camera starts as
  it came from the factory.
- **The extension** for Prusa Connect Local, from the Plugin Marketplace
  (Settings → Extensions) or from a GitHub release.

## How it works

- Everything lives on the microSD card. The camera's start script runs
  `lp_app.sh` from the card in place of the stock app. Nothing is written to
  the camera's flash: take the card out, restart, and the camera is as it
  came from the factory.
- `lp_app.sh` joins Wi-Fi, sets the clock and keeps `camd` running.
- `camd` takes a picture only when one is asked for: sensor → ISP → hardware
  JPEG encoder. Requests that arrive close together share one picture.

## Pictures

```
GET http://<camera>/still      (HTTP Basic: still_user / still_password)
```

One JPEG per request, 1920×1080 by default (about 80 KB at quality 80).
Without `still_password` the picture server stays off. Wrong credentials
answer 401 after a short delay; more than `still_max_clients` connections at
once answer 503.

Programs that take a snapshot address work without changes, for example the
Connect Local extensions Timelapse and Bed Guard:

```
camera_url = http://camera:<still_password>@<camera>/still
```

## Connect Local page

The extension in [`extension/`](extension/README.md) adds **Settings →
Extensions → BuddyCam Local → Camera setup** to Prusa Connect Local. It fills
in `camera.conf` with the same checks the firmware applies, makes a random
picture password, offers the file for download and shows the picture address
for Timelapse and Bed Guard. That page runs entirely in the browser: nothing
typed there is sent or stored.

With `pcl_url` and `pcl_pin` (or a CA file) in `camera.conf` (firmware 0.2.1) the camera
reports to Connect Local every 10 seconds over verified TLS; no API token is
needed. The **Cameras** tab lists it, and its assistant ("Add a camera")
walks through settings file, network, start, picture and code: you pair the
camera with the six-digit code drawn into its picture. Then the person who paired it can change its picture settings,
restart it, fetch its logs or unpair it; anyone else with access sees only its
status. The camera always calls in; nothing on it listens for management.
Protocol: [docs/device-api.md](docs/device-api.md).

With several cameras, **BuddyCam Local** in the sidebar (0.5.0) lists them one
line each; *Settings* opens the form right there. *Take over from* fills it
with another camera's settings, to check and save; orientation, picture user
and password stay the camera's own. If you do not want the sidebar entry,
switch it off under *Where it shows* on the extension's page.

### Video over RTSP (0.5.0, off by default)

`rtsp=1` in `camera.conf`, or **Video (RTSP)** in the camera's settings on the
Cameras tab, serves H.264 video at

```
rtsp://<camera>:554/video
```

for Connect Local, Home Assistant, VLC, ffmpeg or a recorder, with the picture
user and password. Default: 15 frames per second at about 2 Mbit/s (`rtsp_fps`,
`rtsp_kbps`), in the picture size set for the camera. At most two viewers;
the encoder runs only while somebody watches. Video goes over TCP only; most
players switch by themselves, others need a setting such as
`-rtsp_transport tcp`. The video is not encrypted. Connect Local shows it live
when this address is entered as the stream of a printer's camera; a browser
alone cannot play RTSP.

### Updates (0.3.0)

The person who paired a camera can upload a signed update (`.bclup`, from a
GitHub release) for it on the Cameras tab. The camera checks the signature
against `buddycam/update.pub` on its card, keeps the previous version and
goes back to it if the new one does not reach Connect Local within three
minutes. **If an update fails in a way this does not catch, take the card
out and write it again on a computer.** Updates that replace the start
script carry the higher risk; the page says so before such an update.
Cameras with 0.2.x need 0.3.0 by card once. Details:
[docs/updates.md](docs/updates.md).

Connect Local needs a record backend for this (`resources.db`, for example
SQLite), as for other extensions that keep data. At install, approve the
extension's public routes (`/device/v1/hello`, `state`, `log`, and since
0.3.0 `update/chunk` and `update/result`): the
cameras have no account and prove themselves with the key they were paired
with.

## Install

1. **Extension:** install *BuddyCam Local* in Prusa Connect Local from the
   Plugin Marketplace, or from a [release](https://github.com/Gilbert-1705/pcl-buddycamlocal/releases)
   with `prusa-connect module add github.com/gilbert-1705/pcl-buddycamlocal@<version> -from <unpacked release> -approve`.
   Approve its public routes and the data folder when asked (see above).
   Connect Local needs a record backend (`resources.db`, for example SQLite).
2. **Card:** format a microSD card as FAT32 and copy the contents of
   `pcl-buddycamlocal-<version>-sdcard.zip` from the same release to its
   root. It holds `buddycam/update.pub`, the key updates are checked with.
3. **Settings:** open the **Cameras** tab and follow *Add a camera*, or use
   **Camera setup**: it makes `camera.conf` with the same checks the firmware
   applies. Save it to the root of the card. Or copy `camera.conf.example` to
   `camera.conf` and fill in at least `wifi_ssid`, `wifi_psk` and
   `still_password`; every setting is described in that file.
4. Put the card into the camera, restart it and pair it with the six-digit
   code drawn into its picture.

Later versions come as updates on the Cameras tab (`.bclup` from a release).

Logs are on the card in `buddycam/logs/` (`boot.log`, `camd.log`) and can be
fetched on the Cameras tab.

Do not put the vendor's update files (`*_update_ota.tar`) on the card: the
stock start script would install them.

## Build

Needs Linux x86-64 with `git`, `make` and a C compiler; the host tests also use
`curl`, `nc`, `python3` and `ffmpeg`.

```sh
make -C firmware test     # host tests, no camera needed
make -C firmware sdcard   # first run downloads ~370 MB, result in firmware/out/sdcard/
make -C firmware pcl-host # the Connect Local client on this machine, for tests/pcl-e2e.sh and tests/update-e2e.sh
```

Mbed TLS 3.6 (TLS client) and jsmn (JSON) are fetched at pinned commits into
`firmware/.deps/` and built into `camd`; their licences go onto the card in
`buddycam/licenses/`.

The cross toolchain and the Rockit/rkaiq headers come from a sparse checkout
of the [Luckfox Pico SDK](https://github.com/LuckfoxTECH/luckfox-pico) at a
pinned commit into `firmware/.sdk/` (not part of this repository). At run time
`camd` uses the camera's own Rockchip libraries.

## Security

- The picture password travels in HTTP Basic over plain HTTP. Anyone who can
  read your Wi-Fi traffic can read it. Use a password used nowhere else and,
  if you can, a separate network for cameras.
- RTSP video is off by default. It asks for the same password without sending
  it, but the video itself is not encrypted.
- `camera.conf` holds the Wi-Fi and picture passwords in plain text on the
  card. Keep the card to yourself.
- No remote shell: no SSH, no telnet.
- Connect Local is reached only over TLS with a pinned certificate or your
  CA; settings from the network are limited to picture settings, so Wi-Fi
  and network stay on the card.
- The camera's key is on the card. Lose the card: unpair the camera on the
  page, and the key on it is worth nothing.
- The cameras' routes in Connect Local are public (they need no account).
  Before pairing they can only ask to be paired, at most 8 cameras at a
  time, and nothing about them is stored. Keep Connect Local inside your
  network.
- Updates are signed in GitHub Actions on a published release, after my
  approval in a protected environment; the camera accepts only packages that
  match the key on its card and are newer than what it runs.
- Details: [docs/security-notes.md](docs/security-notes.md).

## Roadmap

1. Pictures over HTTP with a password (0.1).
2. Camera setup page in Connect Local; pairing, status, settings, logs and
   restart from Connect Local (0.2).
3. Signed updates with fallback to the previous version (0.3).
4. Prusa Plugin Marketplace (0.4).
5. RTSP video (0.5).
6. Preview in Connect Local, night mode.

## Credits

The board details (pins, IR-cut driver) were first worked out and published
by the [buddy3d-local](https://github.com/shmuelzon/buddy3d-local) project.
This firmware is written from scratch; see [docs/hardware.md](docs/hardware.md).

Not affiliated with Prusa Research. "Buddy3D" names the camera this firmware
is for.

## License

[MIT](LICENSE). Third-party parts used at build or run time: [NOTICE](NOTICE).
