# BuddyCam Local – Connect Local extension

The Prusa Connect Local half of pcl-buddycamlocal.

**Camera setup page (since 0.1.0).** One tab under Settings → Extensions →
BuddyCam Local that fills in `camera.conf` for a camera's SD card:

- every value checked by the same rules the firmware uses
  (`firmware/src/config.c`, `firmware/sdcard/lp_app.sh`); CI feeds a
  generated file to the firmware's own parser
- a random picture password (browser crypto, 24 characters)
- download of `camera.conf`, and the picture address to paste as
  `camera_url` into Timelapse or Bed Guard

Everything on that page happens in the browser; nothing typed there is sent
to the server or saved. Since 0.2.0 it also fills in the Connect Local link
(`pcl_url`, `pcl_pin`, and the time server, prefilled and to be confirmed).

**Cameras page (since 0.2.0, needs firmware 0.2.0).** Cameras that report to
Connect Local, with pairing (six-digit code drawn into the camera's
picture), live status, settings, logs on request and restart. The camera
always calls in; the module never connects to a camera. A Go process
(`kind: sink`, `internal/cam`) serves the device and page API described in
[`docs/device-api.md`](../docs/device-api.md) and keeps its records in the
core's state store (`core-state.*`). It has no options, no egress and opens
no port.

Who may do what: any operator sees the cameras and may pair one or ask for
its logs; only the person who paired a camera may change its settings,
restart it or unpair it. A new picture password is kept only until the
camera has taken it.

## Build and install

```sh
make core       # Prusa Connect Local v0.1.0-beta.3 into .core (checked by commit)
make test       # Go vet and tests, generator tests, manifest check
make check      # type check of the page
make release    # release/buddycamlocal/ (binaries per platform) and the .tar.gz
prusa-connect module add github.com/gilbert-1705/pcl-buddycamlocal@0.2.0 -from release/buddycamlocal -approve
```
