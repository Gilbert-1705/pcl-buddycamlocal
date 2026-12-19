# Changelog

All notable changes to this project are documented here. Versions follow
[Semantic Versioning](https://semver.org/).

## [Unreleased]

### Changed
- Camera setup prefills the time server with `pool.ntp.org`. The file is only made once the box "Use this time server" is ticked or another server is entered; without one, a note says what goes wrong (log times, CA certificate dates).

## [0.2.0] - not released

### Added
- Extension 0.2.0: a Go process and a Cameras tab. Cameras that report to
  Connect Local are listed with their status; a camera is paired with the
  six-digit code in its picture; the person who paired it may change its
  settings, restart it or unpair it; any operator may fetch its logs.
  Device and page API in `docs/device-api.md`.
- Camera setup fills in the Connect Local link (`pcl_url`, `pcl_token`,
  `pcl_pin`) and shows the command to read the certificate fingerprint.
- camd accepts `pcl_url`, `pcl_token` and `pcl_pin` (checked: https only,
  no path; `pcl_` token; 64 hex digits).
- Firmware 0.2.0: camd reports to Connect Local when `pcl_url` is set. TLS
  1.2 with Mbed TLS 3.6.8, trust by pinned certificate (`pcl_pin`) or
  `buddycam/pcl-ca.pem`, no unchecked mode. Camera id and key in
  `buddycam/pcl-id`; pairing code drawn into the pictures while not paired;
  status every 10 s (uptime, frame rate, free memory, Wi-Fi signal, address,
  pictures served); settings from the page in `buddycam/remote.conf`, checked
  by camd's parser, then a quick restart of camd; logs on request; restart
  of camd or the camera.
- Boot script: passes the card folder to camd (`-d`), restarts camd at once
  after exit code 3, reboots the camera after exit code 4.
- `tests/pcl-e2e.sh`: the client on the host against a real Connect Local
  (pairing, status, settings, logs, restart, unpairing, wrong pin and
  token).
- The card package carries the licences of Mbed TLS, jsmn and this project
  in `buddycam/licenses/`.

## [0.1.2] - not released

### Fixed
- 0.1.1 hung at start on the camera right after "isp: sensor": the switch
  to the daylight scene ran before any frame flowed and never returned, so
  no picture was served. It now runs in a thread of its own once the frame
  thread has seen frames, and logs before and after; start-up no longer
  waits for it.
- Every start-up step is logged (ISP running, VI channel, encoder, scene,
  white balance) so a hang on the camera shows where it stopped.

## [0.1.1] - not released

### Fixed
- camd's own log lines were missing from camd.log on the camera: stdout
  to a file stayed fully buffered. Every line is now written with one
  write(), from any thread.
- Pictures with a strong colour cast (white looked cyan) on the first test
  on a camera. Likely cause: nothing took the VI channel's frames between
  requests, so the ISP pipeline and with it auto white balance and exposure
  stood still. A thread now takes every frame and hands one to the encoder
  on request; the frame rate is logged after one minute and then hourly.
- The ISP is set to the IQ file's daylight tuning (scene normal/day) and
  auto white balance at start; both are logged.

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
