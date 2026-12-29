# Architecture

```
SD card                         camera (RAM)
├── lp_app.sh  ──── runs ────▶  Wi-Fi, DHCP/static, NTP, supervises camd
├── camera.conf                 (read as text, never executed)
└── buddycam/
    ├── bin/camd ── copied ──▶  /tmp/buddycam/bin/camd
    ├── VERSION
    └── logs/                   boot.log, camd.log (1 MB, one old copy)
```

`camd`:

| File | Job |
|---|---|
| `main.c` | start, signals, order of start and stop |
| `config.c` | `camera.conf`: typed keys, ranges, checks |
| `camera.c` | ISP (rkaiq), VI channel without binding, hardware JPEG encoder, H.264 encoder while somebody watches |
| `picture.c` | shared picture: one encode at a time, results shared within `still_min_interval_ms` |
| `server.c` | HTTP server, one thread per connection, limits |
| `http.c` | request parsing, Basic authentication, base64 |
| `video.c` | ring of encoded frames shared by the viewers; tells `camera.c` when to encode |
| `rtsp_server.c` | RTSP server, one thread per connection, video inside that connection |
| `rtsp.c` | RTSP parsing, Digest authentication, RTP packets for H.264 (RFC 6184) |
| `board.c` | LEDs and IR-cut filter |

`picture.c`, `http.c` and `config.c` have no hardware code and run in the
host tests (`firmware/tests/`), `server.c` too, with a fake encoder. `video.c`,
`rtsp.c` and `rtsp_server.c` are tested with frames from a file and ffmpeg as
the player (`tests/rtsp.sh`).

## Later phases

- **Pairing and settings:** the camera asks Connect Local (pull), shows a
  pairing code in the picture, and gets its settings from there. No
  management port on the camera, no outgoing connections from Connect Local.
- **Updates:** signed package (ECDSA P-384) downloaded in pieces to the card,
  previous version kept, fallback if the new one does not report back within
  180 s.
