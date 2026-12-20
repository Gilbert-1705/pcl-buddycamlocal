/* Updates of camd and the boot script, offered by Connect Local
 * (docs/updates.md).
 *
 * camd fetches a package, checks its signature against buddycam/update.pub
 * and its SHA-256, writes the files to buddycam/update/ and exits with
 * UPDATE_EXIT; the boot script swaps them in, keeping the old ones as .prev,
 * and starts the new camd on trial. The new camd confirms once it reached
 * Connect Local; otherwise the boot script puts the old files back. */
#ifndef BCL_UPDATE_H
#define BCL_UPDATE_H

#include <stddef.h>

#define UPDATE_EXIT 5        /* files are in buddycam/update/, swap them in */
#define UPDATE_TRIAL_EXIT 6  /* the new camd did not reach Connect Local: roll back */
#define UPDATE_MAX (2 << 20) /* largest payload */
#ifndef UPDATE_TRIAL_S
#define UPDATE_TRIAL_S 180 /* time the new camd has to reach Connect Local */
#endif

/* ---- pure parts, tested on the host ---- */

/* 1 if version a (x.y.z) is newer than b, 0 if not, -1 if either is not a
 * version. */
int update_newer(const char *a, const char *b);

/* Walk a payload: "<name> <size>\n<bytes>" for each file. Known names only
 * (camd, lp_app.sh, VERSION), each once, camd required, each file starting
 * as it must, VERSION equal to version. For each file fn is called (fn may
 * be NULL). Returns 0, or -1 with why set. */
int update_walk(const unsigned char *p, size_t len, const char *version,
		int (*fn)(const char *name, const unsigned char *data, size_t n, void *arg), void *arg,
		const char **why);

/* The text the signature covers. */
int update_message(char *out, size_t cap, const char *version, long size, const char *sha256);

/* ---- with Mbed TLS ---- */

/* Check an ECDSA P-384 signature (base64 DER) over update_message with the
 * public key in pubfile (PEM). Returns 0, or -1 with why set. */
int update_verify(const char *pubfile, const char *version, long size, const char *sha256, const char *sig_b64,
		  const char **why);

/* SHA-256 of data as 64 lower-case hex digits. */
void update_sha256(const unsigned char *data, size_t len, char out[65]);

#endif
