# BuddyCam Local

Manage Buddy3D printer cameras that run the **BuddyCam Local** firmware from
Prusa Connect Local: pair them, see their status, change their picture
settings, fetch their logs, restart them and install signed firmware
updates. No vendor app, no cloud, no API token.

The firmware lives on the camera's microSD card and leaves the stock
firmware in the camera's flash untouched. Get it, and the full
documentation, from the project:
<https://github.com/Gilbert-1705/pcl-buddycamlocal>

## What you get

A page in the sidebar, **BuddyCam Local**, with one line per camera, quick to
go through when there are several; it can be switched off under *Where it
shows*. And two tabs under Settings → Extensions → BuddyCam Local:

- **Cameras**: every camera that reports to Connect Local, with live status
  (firmware, uptime, frame rate, Wi-Fi signal, free memory, address).
  *Add a camera* walks through settings file, network, start, picture and
  pairing. A camera is paired with the six-digit code drawn into its own
  picture.
  - Anyone signed in sees the cameras and their status, may pair a waiting
    one and forget a camera nobody has paired.
  - Only the person who paired a camera sees its address, settings and logs,
    and may rename it, change its settings, fetch its logs, restart it,
    upload an update for it or unpair it. The settings of another camera the
    same person paired can be taken over into the form, except orientation,
    picture user and password.
  - Settings include H.264 video over RTSP for a printer's camera in Connect
    Local, Home Assistant, VLC or a recorder. It is off until switched on and
    needs firmware 0.5.0.
- **Camera setup**: fills in `camera.conf` for the camera's SD card (Wi-Fi,
  address, time, picture password, Connect Local link), checked by the same
  rules as the firmware. It runs in the browser; nothing typed there is sent
  or stored.

Updates: upload a signed `.bclup` from a
[release](https://github.com/Gilbert-1705/pcl-buddycamlocal/releases) on the
Cameras tab. The camera checks the signature against the key on its card,
keeps the previous version and goes back to it if the new one does not
start or does not reach Connect Local within three minutes. If an update
fails in a way this does not catch, the card has to be written again on a
computer; the page warns before updates that carry that risk.

## What it needs and asks for

- **A record backend** in Connect Local (`resources.db`, for example
  SQLite): cameras, pairings and results are kept in the host's record store.
- **Five public routes**, approved at install: `/device/v1/hello`, `state`,
  `log`, `update/chunk` and `update/result`. Cameras have no account; they
  prove themselves with the key they were paired with. Before pairing a
  camera can only ask to be paired; at most 8 such requests are held, in
  memory only, for 10 minutes.
- **A data folder** for uploaded update packages until the camera took them.
- **No outgoing connections, no ports.** The cameras always call in; the
  extension never connects to a camera.
- The option **update_public_key** holds the project's public release key.
  Set it to your own key if you build and sign the firmware yourself; empty
  turns updates off.

Keep Connect Local inside your own network: the cameras' routes are public
by design. Details: [security notes](https://github.com/Gilbert-1705/pcl-buddycamlocal/blob/main/docs/security-notes.md),
[device API](https://github.com/Gilbert-1705/pcl-buddycamlocal/blob/main/docs/device-api.md),
[updates](https://github.com/Gilbert-1705/pcl-buddycamlocal/blob/main/docs/updates.md).

Not affiliated with Prusa Research.

## Build

```sh
make core       # Prusa Connect Local v0.1.0-beta.3 into .core (checked by commit)
make test       # Go vet and tests, generator tests, manifest check
make check      # type check of the page
make release    # release/buddycamlocal/ (binaries per platform) and the .tar.gz
prusa-connect module add github.com/gilbert-1705/pcl-buddycamlocal@<version> -from release/buddycamlocal -approve
```

License: MIT.
