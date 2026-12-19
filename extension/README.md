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

Everything happens in the browser. The module has no process, no routes, no
storage and no permissions: it is a page only (`kind: asset`). Nothing typed
there is sent to the server or saved.

Pairing, settings sent to the camera and the camera's picture in Connect
Local come with a process in a later version.

## Build and install

```sh
make core       # Prusa Connect Local v0.1.0-beta.3 into .core (checked by commit)
make test       # generator tests, manifest check with the SDK's parser
make check      # type check of the page
make release    # release/buddycamlocal/ and release/buddycamlocal-<version>.tar.gz
prusa-connect module add github.com/gilbert-1705/pcl-buddycamlocal@0.1.1 -from release/buddycamlocal -approve
```
