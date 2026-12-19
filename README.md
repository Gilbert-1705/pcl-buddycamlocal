# BuddyCam Local (pcl-buddycamlocal)

[Deutsch](README.de.md)

Local firmware for the Buddy3D printer camera, to be managed from
Prusa Connect Local. The camera talks to nothing but your own network: no
vendor app, no cloud.

> **Status: early development (0.1.2, private).** The firmware serves JPEG
> pictures over HTTP with a password; a Connect Local page fills in its
> settings file. 0.1.0 ran on one camera (Wi-Fi, pictures, password);
> 0.1.1/0.1.2 fix its log and colour problems; not yet confirmed on a
> camera. Pairing with Connect Local, settings sent to the camera and signed
> updates come in later phases (see [Roadmap](#roadmap)).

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
for Timelapse and Bed Guard. It runs entirely in the browser: no process, no
permissions, nothing sent or stored.

## Install

1. Format a microSD card as FAT32.
2. Build (below) and copy the contents of `firmware/out/sdcard/` to the root
   of the card.
3. Make `camera.conf` on the Connect Local page and save it to the root of
   the card, or copy `camera.conf.example` to `camera.conf` and fill in at
   least `wifi_ssid`, `wifi_psk` and `still_password`. Every setting is
   described in that file.
4. Put the card into the camera and restart it.

Logs are on the card in `buddycam/logs/` (`boot.log`, `camd.log`).

Do not put the vendor's update files (`*_update_ota.tar`) on the card: the
stock start script would install them.

## Build

Needs Linux x86-64 with `git`, `make` and a C compiler (for the host tests).

```sh
make -C firmware test     # host tests, no camera needed
make -C firmware sdcard   # first run downloads ~370 MB, result in firmware/out/sdcard/
```

The cross toolchain and the Rockit/rkaiq headers come from a sparse checkout
of the [Luckfox Pico SDK](https://github.com/LuckfoxTECH/luckfox-pico) at a
pinned commit into `firmware/.sdk/` (not part of this repository). At run time
`camd` uses the camera's own Rockchip libraries.

## Security

- The picture password travels in HTTP Basic over plain HTTP. Anyone who can
  read your Wi-Fi traffic can read it. Use a password used nowhere else and,
  if you can, a separate network for cameras.
- `camera.conf` holds the Wi-Fi and picture passwords in plain text on the
  card. Keep the card to yourself.
- No remote shell: no SSH, no telnet.
- Details: [docs/security-notes.md](docs/security-notes.md).

## Roadmap

1. **Pictures over HTTP with a password** (this version).
2. Camera setup page in Connect Local (this version). Next: pairing (code
   shown in the picture), status and settings sent from Connect Local.
3. Preview in Connect Local, night mode.
4. Signed updates with fallback to the previous version.
5. RTSP video.

## Credits

The board details (pins, IR-cut driver) were first worked out and published
by the [buddy3d-local](https://github.com/shmuelzon/buddy3d-local) project.
This firmware is written from scratch; see [docs/hardware.md](docs/hardware.md).

Not affiliated with Prusa Research. "Buddy3D" names the camera this firmware
is for.

## License

[MIT](LICENSE). Third-party parts used at build or run time: [NOTICE](NOTICE).
