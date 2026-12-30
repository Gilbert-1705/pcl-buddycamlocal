# Changelog

All notable changes to this project are documented here. Versions follow
[Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.5.1] - 2026-12-30

### Changed
- The extension no longer checks how the start script in a camera update
  begins, which the marketplace's source check reported
  (`internal/cam/update.go`). The packing script checks it before signing and
  the camera before it installs. The signature, the list of allowed files and
  all other checks of a package stay.

The firmware is unchanged apart from its version.

## [0.5.0] - 2026-12-29

Holds the fixes from Prusa's review of 0.4.0, listed under 0.4.1.

### Added
- H.264 video over RTSP at `rtsp://<camera>:554/video` for a printer's camera
  in Connect Local, Home Assistant, VLC or a recorder. Off by default (`rtsp`,
  `rtsp_port`, `rtsp_fps`, `rtsp_kbps`; all but the port also on the Cameras
  tab). RTSP Digest with the picture user and password, TCP only, at most two
  viewers, and the encoder runs only while somebody watches. The log says how
  long a viewer watched and why the connection ended.
- A page in the sidebar with one line per camera, for going through several
  quickly. An operator can switch it off under *Where it shows*.
- *Take over from* in a camera's settings fills the form with the settings of
  another camera you paired; orientation, picture user and password stay.

### Fixed
- The link to *Camera setup* in the assistant led back to the Cameras tab.

The start script is unchanged: the update needs no restart of the camera.

## [0.4.1] - 2026-12-28

Fixes from Prusa's review of 0.4.0. The firmware is unchanged apart from its
version. Not released on its own; 0.5.0 holds these fixes.

### Security
- Unpairing a camera drops a new picture password the camera had not taken
  yet; before, the next key paired under the same camera id received it.
  Logs, an update on offer and open requests go with it. Pairing drops them
  too, which clears records left by earlier versions.
- The page links only to private addresses (RFC 1918) for a camera waiting
  to be paired; before, any IPv4 address was taken.
- A camera's address, settings and logs are only shown to the person who
  paired it, and only that person can ask for its logs.

## [0.4.0] - 2026-12-24

First release for the Prusa Plugin Marketplace.

### Added
- `release.yml` hands a published release to the marketplace's builder;
  `release-check.yml` runs it as a dry run on pull requests; CodeQL for the
  extension and the workflows.
- The project's public update key is the default of `update_public_key` in
  `module.yaml`, so the extension the marketplace builds takes signed
  updates without setup.

### Changed
- The firmware release workflow is now `firmware-release.yml`. It signs
  only after approval in the environment `release`, which now holds
  `BCL_UPDATE_KEY`, and refuses to sign when the committed public key is not
  the half of that key.
- README and extension README written for users of the marketplace; the
  release steps in `docs/updates.md` set the tag on the checked commit.
- Clock log: "already set" instead of "set by ntpd" when an earlier camd
  set the clock.

### Security
- Renaming a paired camera is bound to the person who paired it (before,
  any person who operates could rename it). Every page route that changes
  something refuses a request without a signed-in person
  (`camera/PERSON_REQUIRED`). Who may do what is in `docs/security-notes.md`.
- Built with Go 1.26.12 (GO-2026-7052 in net/http/httputil; the extension
  does not use the affected reverse proxy).
- Tests for numbers at the edges of int32 and int64 in settings,
  `settings_rev` and update offsets.

The start script is unchanged: the update needs no restart of the camera.

## [0.3.3] - 2026-12-20

### Changed
- Clock: once set, camd checks it against `ntp_server` every 6 hours and
  corrects an offset of 1 s or more (up to 1 hour; a larger one is only
  logged), for cameras whose ntpd does not keep the time. Each check tries
  up to three addresses of the name, so one silent pool server no longer
  makes it fail. The log shows ntpd's command line once.
- camd logs the time zone it uses at start. Camera setup now preselects the
  time zone that matches the browser's instead of UTC.

The start script is unchanged: the update needs no restart of the camera.

## [0.3.2] - 2026-12-20

### Fixed
- Wi-Fi signal: the camera's driver reports the level as 0–100 without the
  dBm flag; camd now reports it as dBm (level − 100, as Realtek drivers
  derive it). On my camera 43 became −57 dBm, the value the access point
  showed.
- Clock: if the clock is still unset 90 s after camd starts (ntpd did not
  set it), camd asks `ntp_server` itself once a minute (SNTP, answer must
  echo a random request stamp) and sets the clock. The log says whether
  ntpd runs and why a question failed. Only while the clock is before 2025.

The start script is unchanged: the update needs no restart of the camera.

## [0.3.1] - 2026-12-20

First release meant to be installed as an update from the Cameras tab.

### Changed
- `lp_app.sh`: the check for a staged update is written as `if` (ShellCheck
  SC2015 on the CI runner); same behaviour. Because the start script
  differs from 0.3.0, the update contains it and the camera restarts.

## [0.3.0] - 2026-12-20

### Added
- Signed camera updates from the Cameras tab (docs/updates.md). The person
  who paired a camera uploads a `.bclup`; module and camera check the ECDSA
  P-384 signature, SHA-256, file list and version. The camera keeps the
  previous version and goes back to it if the new one does not reach
  Connect Local within 180 s or does not start three times; the outcome is
  shown on the page. Updates that replace `lp_app.sh` are marked with a
  warning.
- Public device routes `update/chunk` and `update/result`; page routes
  `PUT`/`DELETE /cameras/{id}/update`. The extension needs a data folder
  and the option `update_public_key` (built into release packages).
- Release workflow: on a published GitHub release it builds and tests, signs
  the update with the repository secret `BCL_UPDATE_KEY`, checks its own
  signature and attaches card package, update, extension and `SHA256SUMS`.
- `firmware/scripts/make-update.sh` (key, public key, package; OpenSSL only)
  and `firmware/tests/update-e2e.sh`.

### Note
- Cameras with 0.2.x cannot take updates. Install 0.3.0 by card once.

## [Extension 0.2.3] - not released (firmware stays 0.2.2)

### Fixed
- Page requests with unknown fields are refused with `400 camera/BAD_REQUEST`
  instead of being dropped (lab finding BC-L1). Settings replace the whole
  set, so `{"wifi_ssid": …}` or a misspelt key used to reset the camera to
  its card and restart camd. The cameras' own requests still may carry
  fields this module does not know, so a newer firmware keeps working.

## [0.2.2] - not released

### Fixed
- Camera setup made a camera.conf without `pcl_pin`, and without a CA file
  on the card such a camera trusted no server and never reported (found on
  my camera). The page now asks how the camera trusts the server:
  certificate fingerprint (default, then required) or CA certificate on the
  card (`buddycam/pcl-ca.pem`, with a note on host name and time server).
- camd says plainly in its log when it has neither `pcl_pin` nor
  `pcl-ca.pem`, instead of a TLS error on every try.

## [0.2.1] - not released

### Changed
- **No API token any more.** The cameras' three routes are public in Connect
  Local (`routes.public`, approved at install); a camera proves itself with
  the key it was paired with. Before pairing nothing about a camera is
  stored: its request is kept in memory for ten minutes, at most 8 at a time
  (`429 camera/TOO_MANY_UNPAIRED`), and the camera's record is made when a
  signed-in person pairs it. Firmware 0.2.1 sends no `Authorization` header
  and ignores `pcl_token` (with a note in the log); tokens made for 0.2.0
  can be revoked. The setup page no longer asks for one.
- Camera setup prefills the time server with `pool.ntp.org`; the file is
  only made once "Use this time server" is ticked or another server is
  entered. An empty server gets a note on what it costs. The card example
  sets `pool.ntp.org` too.

### Added
- Assistant "Add a camera" on the Cameras tab: settings file, network
  (firewall, DNS, time), start (waits for the camera), picture (link to the
  camera's own address, which `hello` now carries) and code. Opens by itself
  while no camera is known.
- A camera asking to be paired shows "Waiting to be paired" and a link to
  its picture (BC-04).

### Fixed
- Connecting to Connect Local gives up after 10 s instead of the system's
  ~2 min, so a dropped packet no longer delays the next try (BC-05).
- The client waits for an address on wlan0 before its first try (BC-06).
- Right after pairing the camera reports its status at once.
- The Wi-Fi signal is shown in dBm only when it is negative; the raw line of
  `/proc/net/wireless` is logged once to learn this driver's format (BC-08).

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
