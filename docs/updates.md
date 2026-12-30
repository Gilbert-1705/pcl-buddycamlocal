# Camera updates

Since 0.3.0 a camera can be updated from the Connect Local page. The package
is signed when a release is published on GitHub; the camera checks the
signature against a public key on its card and keeps the previous version
until the new one has reached Connect Local.

**If an update goes wrong in a way the fallback does not catch, the card has
to come out of the camera** and be written again on a computer. Updates that
replace the start script (`lp_app.sh`) carry the higher risk; the page warns
before such an update.

## First install

Cameras with 0.2.x cannot take updates: their start script does not know
how. Install 0.3.0 by card once (README, "Install"). The card package of a
release already holds `buddycam/update.pub`.

## Package (`.bclup`)

```
BCLUP1\n
{"version":"0.3.1","size":230000,"sha256":"<64 hex>","signature":"<base64 DER>"}\n
<payload>
```

The payload is a list of files, each `name size\n` followed by `size`
bytes. Only these names are allowed, each at most once:

| name | checked |
|---|---|
| `camd` | 32-bit little-endian ARM ELF |
| `lp_app.sh` | starts with `#!/bin/sh` (by the packing script and the camera, not by the module) |
| `VERSION` | equals `version` in the header |

`camd` and `VERSION` are always in the package; `lp_app.sh` only if it
changed since the previous release. The payload is at most 2 MiB.

The signature is ECDSA P-384 with SHA-384 over this text:

```
pcl-buddycamlocal update v1
version=<version>
size=<payload bytes>
sha256=<payload SHA-256, 64 lower-case hex>
```

## Keys

- The **private key** is the secret `BCL_UPDATE_KEY` of the GitHub
  environment `release`. The firmware workflow
  (`.github/workflows/firmware-release.yml`) signs with it on a published
  release, after the maintainer's approval in that environment, and checks
  its own signature before it uploads anything. It is never in the
  repository, a log or a release.
- The **public key** is in two places: the card package
  (`buddycam/update.pub`, made by the workflow) and `extension/module.yaml`
  (default of the option `update_public_key`, committed, since the
  marketplace builds the extension from the commit). The workflow refuses to
  sign when the two differ.
- Making a key: `firmware/scripts/make-update.sh keygen private.pem update.pub`
  (OpenSSL, P-384; refuses to overwrite). Put it into the secret, keep a copy in a password
  manager, delete the file.
- A new key means a new `update.pub` on every card, by hand: an update
  cannot change the key the camera checks against.

## In Connect Local

The extension needs a data folder (`needs.data`) for packages and the
public key (option `update_public_key`; the project's key is the default). The
person who paired a camera can upload a `.bclup` for it on the page. The
module checks it as the camera would (signature, SHA-256, file list,
version) and offers it to that camera; anyone signed in sees the offer and
the last result. The offer can be withdrawn until the camera reports.

The camera finds the offer in the answer to its `state` request, fetches the
package in 64 KiB parts (`POST /device/v1/update/chunk`) and reports the
outcome (`POST /device/v1/update/result`). The offer goes away with the
report, success or not. Packages no camera is offered any more are deleted.

## On the camera

1. camd downloads the package into memory, checks size, SHA-256, signature
   (with `buddycam/update.pub`) and the file list, and accepts only a
   version newer than its own. A development build (`dev`) accepts none.
2. camd writes the files to `buddycam/update/` with `READY` last and exits
   with code 5.
3. `lp_app.sh` keeps the running files as `camd.prev`, `VERSION.prev` and
   `lp_app.sh.prev`, moves the new ones in and writes `buddycam/update/TRIAL`.
   If `lp_app.sh` was replaced, the camera restarts.
4. The new camd confirms the update with its first accepted `state` request
   and reports it. `TRIAL` is removed.
5. If the new camd does not reach Connect Local within 180 s it exits with
   code 6; if it is started more than three times while on trial (for
   example because it crashes), the start script gives up as well. Either
   way the start script puts the `.prev` files back and writes
   `buddycam/update/FAILED` with the reason; the old camd reports it and
   removes the file.

What the fallback does not catch: a power cut while files are being moved,
or a new `lp_app.sh` that breaks before it reaches its update block. Then
copy the card package of a working release onto the card again (keep
`camera.conf`, `buddycam/pcl-id` and `buddycam/remote.conf`, so the camera
stays paired with its settings).

## Release

1. Set the version in `VERSION`, `extension/module.yaml`,
   `extension/main.go`, `extension/ui/package.json` and the changelog.
2. Push, then set the tag on the checked commit and push it
   (`git tag v<version> <commit>`, `git push origin v<version>`), then
   publish the GitHub release with `gh release create v<version> --verify-tag`.
   A tag made by `--target main` can land on an older commit if the push has
   not arrived yet; the workflows then refuse the version.
3. Approve both jobs in the environment `release`:
   - `firmware-release.yml` builds and tests, signs, checks and attaches
     `pcl-buddycamlocal-<version>-sdcard.zip`,
     `pcl-buddycamlocal-<version>.bclup`, `buddycamlocal-<version>.tar.gz`
     (the extension, for installs by hand) and `SHA256SUMS`;
   - `release.yml` hands the commit to the Prusa Plugin Marketplace's
     builder (a pre-release goes to the channel `beta`).

## Testing

`firmware/tests/update-e2e.sh` runs the whole path against a test Connect
Local on one machine: a foreign key on the card (refused and reported), an
update with a new start script (staged, swapped, confirmed, reported) and a
new version that does not reach the server (exit 6, rollback, reported by
the old version).
