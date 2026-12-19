# Changelog

All notable changes to this project are documented here. Versions follow
[Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.1.0] - not released

### Added
- Firmware phase 1: boot script `lp_app.sh` (Wi-Fi, DHCP or static address,
  NTP, LAN-only mode, supervision of camd) and camera daemon `camd`.
- `GET /still`: one JPEG from the hardware encoder per request, HTTP Basic
  authentication, requests close together share one picture, per-connection
  time limits and a connection limit.
- Settings in `camera.conf`, read as text and checked key by key; never run
  as a shell script.
- IR-cut filter moved in front of the sensor at start, IR LEDs off, status
  LED while pictures are served.
- Connect Local extension `buddycamlocal` (page only, kind asset): a
  "Camera setup" tab that fills in camera.conf with the firmware's checks,
  makes a random picture password, offers the file for download and shows the
  picture address for Timelapse and Bed Guard. Nothing is sent or stored.
  English and German.
- CI feeds a generated camera.conf to camd's parser and the boot script's
  checks; the manifest is read with the Connect Local SDK's parser.
- Host tests (settings, HTTP parsing, authentication, picture sharing, HTTP
  server end to end, boot script checks) and CI build with the pinned
  Luckfox Pico SDK subset.
