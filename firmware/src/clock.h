/* Clock check. If the camera's clock is still unset some time after start
 * (ntpd did not set it), camd asks ntp_server itself (SNTP, RFC 4330) and
 * sets the clock. After that it checks every few hours and corrects the
 * clock when it is a second or more off, for the case that ntpd keeps
 * doing nothing. It logs the time zone, what ntpd is and what it found. */
#ifndef BCL_CLOCK_H
#define BCL_CLOCK_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* Seconds since 1970 below this mean "never set" (2025-01-01). */
#ifndef CLOCK_VALID_FROM
#define CLOCK_VALID_FROM 1735689600
#endif

/* Start the check in its own thread; only the time zone is logged without
 * ntp_server. */
void clock_start(void);

/* Fill a 48-byte SNTP request; origin is what the answer must echo. */
void sntp_request(uint8_t pkt[48], uint64_t origin);

/* Check a server's answer to that request. Returns 0 and the server's
 * transmit time in ms since 1970 in *ms, or -1 and a reason (safe to log). */
int sntp_answer(const uint8_t *pkt, size_t len, uint64_t origin, int64_t *ms, const char **why);

/* How far the local clock is behind the server, in ms: the server sent its
 * time at about the middle between our send (t1) and receive (t4). */
int64_t clock_offset(int64_t t1, int64_t server, int64_t t4);

/* Ask server (UDP 123, 3 s per address, up to 3 addresses of the name).
 * 0 and the offset in *offset_ms, or -1 and a reason. Not in host tests. */
int clock_ask(const char *server, int64_t *offset_ms, const char **why);

/* RSSI from the level column of /proc/net/wireless. Negative values are dBm
 * already; this driver reports 0..100 without the dBm flag, which Realtek
 * drivers derive as dBm + 100. 0 = unknown. */
long wifi_dbm(double level);

#endif
