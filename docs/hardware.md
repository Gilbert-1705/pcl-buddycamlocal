# Hardware notes

The Buddy3D camera (Core One) as far as this firmware uses it.

| Part | Detail | Used by |
|---|---|---|
| SoC | Rockchip RV1103, one Cortex-A7 core with NEON | everything |
| RAM | 34 MB for Linux, ~6 MB free while the camera runs (measured, see below) | – |
| `/tmp` | tmpfs of 16.8 MB, **counts against RAM** | `lp_app.sh` copies only `camd` there |
| Sensor | 1920×1080, tuning files in `/etc/iqfiles` on the camera | `camera.c` |
| Wi-Fi | 2.4 GHz only. GPIO 34 and 53 power it: never touch them | `lp_app.sh` |
| Status LED | GPIO 56 (green) | `board.c` |
| IR LEDs | GPIO 55 enables them (brightness on PWM 7, not used yet) | `board.c` switches them off |
| IR-cut filter | bistable coil on a TMI8150B motor driver at `/dev/spidev0.0`, SPI mode 0, at most ~5 MHz (the 50 MHz default garbles data); enable on GPIO 54. Write `[0x80 \| reg, value]`, read `[reg, 0]`. Register 0x00 = chip ID 0x81. Register 0x02 bit 3 enables the outputs (0 after power-up). Register 0x11: bit 7 drive, bits 3..2 direction, 0x88 = filter in front of the sensor, 0x84 = away; pulse ~200 ms, then 0x00 | `board.c` (day position at start) |
| Light sensor | SARADC channel 1, higher = darker | not used yet |
| Reset button | SARADC channel 0 via the kernel `adc-keys` driver | not used yet |

## Sources

- Pin numbers and the IR-cut driver protocol: published by
  [buddy3d-local](https://github.com/shmuelzon/buddy3d-local) (README,
  "Hardware notes"), verified there on a camera. This project takes over the
  facts, not the code.
- Rockchip APIs: headers of the Luckfox Pico SDK at the pinned commit
  (`firmware/Makefile`, `SDK_COMMIT`).

## Measurements (one camera, daylight, previous firmware buddy3d-local v0.2.0)

- RAM available while streaming video and serving stills: ~6.2 MB.
- One 1080p JPEG at quality 80: ~78 KB, 52–55 ms in the encoder.
- 20 pictures one after the other over Wi-Fi: 165–200 ms each.
- Two requests at the same time: both answered within ~0.3 s.

Not measured: night (IR, grey image), this firmware's own memory use.
