# Device API

The camera talks to the extension over Prusa Connect Local's HTTP API. Every
path below is relative to the module's mount:

```
https://<pcl>/api/v1/modules/<namespace>/
```

For a module installed from `github.com/gilbert-1705/pcl-buddycamlocal` the
namespace is `com.github.aux.gilbert-1705.pcl-buddycamlocal`.

The camera always asks; Connect Local never connects to the camera. Status,
settings, log requests and restarts travel in the answers to the camera's
regular `state` call. Nothing on the camera listens for management.

The device routes (three, five since 0.3.0) are public (`routes.public` in module.yaml, approved
by the operator at install): a camera has no account and needs no token.
Every body names the `camera` and carries its `key`: 64 lower-case hex digits
the camera made at random and keeps on its card. Before pairing, a request
can only ask to be paired; nothing about such a camera is stored, it is kept
in memory for ten minutes, at most 8 cameras at a time (`429
camera/TOO_MANY_UNPAIRED` beyond). After pairing, every request must carry
the paired key. Bodies are JSON, at most 1 MiB. Errors are RFC 9457
problem+json with a stable `code`. The module ignores fields it does not
know in a camera's body (a newer firmware may send more); page requests
with unknown fields are refused (`400 camera/BAD_REQUEST`).

Since 0.2.1. Up to 0.2.0 the camera also sent a PCL API token (`pcl_token`);
firmware 0.2.1 ignores that key, and tokens made for the cameras can be
revoked.

## Trust

The camera sends its key only over `https://` to a server it trusts:
either the SHA-256 of the server certificate in `pcl_pin` (camera.conf), or
a CA certificate in `buddycam/pcl-ca.pem` on the card (chain and host name
are checked). There is no "do not check" mode. Without either, the camera
logs the fingerprint it saw and sends nothing.

## Pairing

As in pcl-spool-station: the module keeps only the key's SHA-256
(`pair/<camera>`).

1. Every `hello` carries the camera's `key` and a 6-digit `pair_code` (a
   paired camera sends one too, in case the module has forgotten the
   pairing). It also sends its own IPv4 address (`ip`), which the page uses
   for a link to the picture; only a private address (RFC 1918) is taken,
   any other is ignored. A camera that is not paired draws the code
   into its pictures (`/still`), so a person who can see the camera's
   picture can pair it. The answer is
   `403 camera/PAIRING_REQUIRED`; the request is kept for ten minutes.
2. A person enters the code on the page (`POST /cameras/{id}/pair`
   `{"code":"482913"}`).
3. From then on every request must carry that key, or it is answered
   `403 camera/KEY_REFUSED`.

Five wrong codes block pairing that camera for ten minutes
(`429 camera/PAIRING_LOCKED`); the code guessed at is not taken again
(`params.new_code: true` in the next `hello` answer), and the camera shows a
new one. Only the person who paired a camera may unpair it, rename it,
change its settings, ask for its logs, restart it or offer it an update.
Unpairing removes what the pairing kept for the camera: a picture password it
has not taken yet, the logs, an update on offer and open requests. A camera
that finds itself unpaired makes a new key.

## Camera

### `POST /device/v1/hello`

After start and after every reconnect.

```json
{ "camera": "cam_3f9a0c11d2e4", "key": "<64 hex>", "pair_code": "482913",
  "firmware": "0.2.0", "settings_rev": 3 }
```

Answer:

```json
{ "camera": "cam_3f9a0c11d2e4", "name": "Printer camera", "settings_rev": 4,
  "settings": { "still_quality": 85, "flip": 0 }, "server_time": "2026-12-19T15:00:00Z" }
```

`settings` is present when `settings_rev` differs from the camera's.

### `POST /device/v1/state`

Every 10 s.

```json
{ "camera": "cam_…", "key": "<64 hex>", "settings_rev": 4,
  "status": { "firmware": "0.2.0", "uptime_s": 3600, "fps": 30.0,
              "mem_available_kb": 6200, "rssi_dbm": -58, "ip": "192.0.2.20",
              "pictures": 1240, "width": 1920, "height": 1080,
              "settings_error": "" } }
```

Answer, every field optional:

```json
{ "settings_rev": 5, "settings": { … }, "log": "lg_9c1e…", "restart": "camd",
  "update": { "version": "0.3.1", "size": 230000, "sha256": "<64 hex>",
              "signature": "<base64 DER>" } }
```

- `settings`: apply, then report the new `settings_rev` in the next `state`.
  A refused setting is reported in `status.settings_error` (keys only).
- `log`: upload the logs with this request id (below).
- `restart`: `camd` (the daemon) or `camera` (reboot). Sent once.
- `update` (since 0.3.0): a signed package is offered; sent until the camera
  reports on it or runs that version. See [updates.md](updates.md).

### `POST /device/v1/log`

```json
{ "camera": "cam_…", "key": "<64 hex>", "request": "lg_9c1e…",
  "boot": "<last 32 KiB of boot.log>", "camd": "<last 32 KiB of camd.log>" }
```

The logs hold no passwords or tokens by design. The module keeps the last
upload per camera for the page, at most 64 KiB each, and drops it after a day.

### `POST /device/v1/update/chunk` (since 0.3.0)

```json
{ "camera": "cam_…", "key": "<64 hex>", "sha256": "<64 hex>", "offset": 0 }
```

Answer: up to 64 KiB of the offered package from `offset`, as
`application/octet-stream`. Only the package offered to this camera.

### `POST /device/v1/update/result` (since 0.3.0)

```json
{ "camera": "cam_…", "key": "<64 hex>", "version": "0.3.1", "ok": false,
  "reason": "signature does not match buddycam/update.pub" }
```

Kept for the page; an offer of that version goes away.

## On the camera

- Identity: `buddycam/pcl-id` on the card (`camera`, `key`, `paired`),
  made from `/dev/urandom` on first start. Whoever has the card has the key.
- The pairing code is drawn into every picture (white digits on black, top
  left) only after the module answered `PAIRING_REQUIRED`, and taken out
  after the first answer `200`.
- New settings go to `buddycam/remote.conf` (written to a new file, synced,
  renamed): `settings_rev`, the accepted keys, and `refused=` with the keys
  camd's own parser refused. camd then exits with code 3 and the boot script
  starts it again at once; it reads `camera.conf`, then `remote.conf`, and
  reports the new `settings_rev`. If the result does not pass camd's checks,
  `camera.conf` alone is used. Without `pcl_url`, `remote.conf` is ignored.
- A `still_password` from the page stays in `remote.conf` until another one
  comes, also when later settings do not carry it (the module forgets it
  once applied). Settings without any key mean "all from the card".
- `restart: camd` exits with code 3, `restart: camera` with code 4; the boot
  script then syncs the card and reboots.
- Logs sent: the last 32 KiB of `logs/boot.log` and `logs/camd.log`, from a
  line start, control characters replaced by `?`.
- One TLS connection per request (`Connection: close`), TLS 1.2 with ECDHE
  and AES-GCM or ChaCha20-Poly1305 (the suites Connect Local offers), 10 s
  read limit. On errors the camera tries again after 30 s, after a refused
  key after 60 s.

## Settings the page may change

`name` (page only, 1–40 characters), `width`/`height` (one of the sizes the
generator offers), `flip` 0–3, `still_quality` 1–99,
`still_min_interval_ms` 0–10000, `still_max_clients` 1–8, `still_user`,
`still_password` (12–64 characters), `ircut` 0/1, `led` 0/1,
`rtsp` 0/1, `rtsp_fps` 5–30, `rtsp_kbps` 250–6000 (since 0.5.0; an older camera
reports them in `settings_error` and applies the rest).

Not from the page: Wi-Fi, address, NTP, time zone, `pcl_*`. They stay on the
card, so a mistake from the network cannot take the camera off the network.

A new picture password is kept by the module only until the camera reports
that it applied it; afterwards the module keeps only "set on <date>".

## Page

| Route | |
|---|---|
| `GET /cameras` | every camera: record, live status, pairing; its address, settings and last log only for the person who paired it |
| `PATCH /cameras/{id}` | `{ "name" }`; a paired camera only by the person who paired it |
| `PUT /cameras/{id}/settings` | the settings above; only the person who paired |
| `POST /cameras/{id}/log` | ask for the logs; they appear in `GET /cameras` within ~10 s; only the person who paired |
| `POST /cameras/{id}/restart` | `{ "what": "camd" | "camera" }`; only the person who paired |
| `POST /cameras/{id}/pair`, `DELETE /cameras/{id}/pair` | as above |
| `DELETE /cameras/{id}` | forget an unpaired camera (it belongs to nobody: any person who operates) |
| `PUT /cameras/{id}/update` | upload a `.bclup` (staged, at most 4 MiB); only the person who paired |
| `DELETE /cameras/{id}/update` | withdraw the offer; only the person who paired |

Every route here except `GET /cameras` needs a signed-in person
(`403 camera/PERSON_REQUIRED` otherwise).

`GET /cameras` also says whether updates are set up (`updates`) and, per
camera, the offer and the last result (`update`).

## Error codes

| code | status | |
| --- | --- | --- |
| `camera/BAD_REQUEST` | 400 | malformed request |
| `camera/PAIRING_REQUIRED` | 403 | not paired: show the code; `params.new_code` asks for a new one |
| `camera/KEY_REFUSED` | 403 | paired with another key |
| `camera/PERSON_REQUIRED` | 403 | (page) a change without a signed-in person |
| `camera/UNKNOWN_CAMERA` | 404 | (page) no such camera |
| `camera/WRONG_PAIRING_CODE` | 400 | (page) |
| `camera/PAIRING_LOCKED` | 429 | (page) five wrong codes |
| `camera/NO_PAIRING` | 404 | (page) not asking to be paired, or not paired |
| `camera/ALREADY_PAIRED` | 409 | (page) unpair first |
| `camera/NOT_YOUR_PAIRING` | 403 | (page) only the person who paired it |
| `camera/BAD_SETTING` | 400 | (page) `params.key` names the setting |
| `camera/OFFLINE` | 409 | (page) log or restart asked of a camera not seen for 30 s |
| `camera/STORE_UNAVAILABLE` | 503 | the record store did not answer |
| `camera/UPDATE_UNAVAILABLE` | 503 | (page) the module has no data folder |
| `camera/UPDATE_KEY_MISSING` | 503 | (page) `update_public_key` is not set |
| `camera/BAD_UPDATE` | 400 | (page) package refused; `detail` says why |
| `camera/NO_UPDATE_OFFER` | 404 | no such package offered to this camera |
