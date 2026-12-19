# Security notes

## What is exposed

| Port | Service | Protection |
|---|---|---|
| 80 (`still_port`) | `GET /still`, one JPEG | HTTP Basic (`still_user`, `still_password`); off without a password |

Nothing else listens: no SSH, no telnet, no RTSP in this version.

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

## Known limits

- HTTP Basic over plain HTTP: the password is readable for anyone who can
  read the Wi-Fi traffic (WPA2 keeps outsiders out, not other devices on the
  same network). TLS on the camera is planned together with pairing.
- `camera.conf` holds the Wi-Fi and picture passwords in plain text on the
  FAT card.
- `camd` runs as root, like every process on the camera; the stock system
  has no other users.
- The Rockchip libraries and the kernel are the camera's own and cannot be
  checked or updated by this project.
- The boot script's checks were tested with dash, not with the camera's
  BusyBox shell.
