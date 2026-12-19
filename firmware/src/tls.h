/* One TLS 1.2 connection to Connect Local (Mbed TLS).
 *
 * Trust is either a pinned SHA-256 of the server's certificate (pcl_pin)
 * or a CA file with the host name checked. There is no unchecked mode: a
 * connection whose server is not trusted is closed before anything is
 * sent, and the fingerprint seen is logged so it can be put on the card. */
#ifndef BCL_TLS_H
#define BCL_TLS_H

#include <stddef.h>

struct tls;

/* pin: 64 hex digits or "" (then ca_file must be readable). Returns NULL on
 * failure; the reason is logged. */
struct tls *tls_open(const char *host, const char *port, const char *pin, const char *ca_file, int timeout_ms);
int tls_write(struct tls *t, const void *buf, size_t len);      /* 0 or -1 */
long tls_read(struct tls *t, void *buf, size_t len);            /* bytes, 0 at end, -1 */
void tls_close(struct tls *t);

/* SHA-256 of a DER certificate as 64 lower-case hex digits (out[65]). */
void tls_fingerprint(const unsigned char *der, size_t len, char out[65]);
/* Constant-time comparison of two pins, case-insensitive. */
int tls_pin_equal(const char *a, const char *b);

#endif
