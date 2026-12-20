/* Clock check: if the camera's clock is still unset some time after start
 * (ntpd did not set it), camd asks ntp_server once a minute itself (SNTP,
 * RFC 4330) and sets the clock. It logs what it found either way. */
#ifndef BCL_CLOCK_H
#define BCL_CLOCK_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* Seconds since 1970 below this mean "never set" (2025-01-01). */
#ifndef CLOCK_VALID_FROM
#define CLOCK_VALID_FROM 1735689600
#endif

/* Start the check in its own thread; does nothing without ntp_server. */
void clock_start(void);

/* Fill a 48-byte SNTP request; origin is what the answer must echo. */
void sntp_request(uint8_t pkt[48], uint64_t origin);

/* Check a server's answer to that request. Returns 0 and the time in *out,
 * or -1 and a reason (no secrets, safe to log). */
int sntp_answer(const uint8_t *pkt, size_t len, uint64_t origin, time_t *out, const char **why);

/* One SNTP question to server (UDP 123, 3 s). 0 and the time in *when,
 * or -1 and a reason. Not in host tests. */
int clock_ask(const char *server, time_t *when, const char **why);

/* RSSI from the level column of /proc/net/wireless. Negative values are dBm
 * already; this driver reports 0..100 without the dBm flag, which Realtek
 * drivers derive as dBm + 100. 0 = unknown. */
long wifi_dbm(double level);

#endif
