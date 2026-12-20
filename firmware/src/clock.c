/* Clock check and SNTP client (see clock.h).
 *
 * Unauthenticated like ntpd's default: a device on the network path could
 * set a wrong time. Only ntp_server from camera.conf is asked, only an answer
 * that echoes a random origin timestamp counts, and once the clock is set
 * camd corrects it by at most CORRECT_MAX_S per check. camd's TLS with pcl_pin does not depend
 * on the time; with pcl-ca.pem it does, as with ntpd. */
#define _GNU_SOURCE
#include "clock.h"

#include <dirent.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "config.h"
#include "log.h"

#define NTP_UNIX_OFFSET 2208988800ULL /* 1900 to 1970 */
#ifndef FIRST_CHECK_S
#define FIRST_CHECK_S   90 /* give ntpd its chance first */
#endif
#ifndef RETRY_S
#define RETRY_S         60 /* while the clock is unset */
#endif
#ifndef CHECK_S
#define CHECK_S         (6 * 3600) /* once it is set */
#endif
#define CORRECT_FROM_MS 1000 /* smaller offsets are left to ntpd, if any */
#define CORRECT_MAX_S   3600 /* larger ones look wrong once the clock is set */

static uint64_t get64(const uint8_t *p)
{
	uint64_t v = 0;
	for (int i = 0; i < 8; i++)
		v = v << 8 | p[i];
	return v;
}

void sntp_request(uint8_t pkt[48], uint64_t origin)
{
	memset(pkt, 0, 48);
	pkt[0] = 0x23; /* LI 0, version 4, mode 3 (client) */
	for (int i = 0; i < 8; i++)
		pkt[40 + i] = (uint8_t)(origin >> (56 - 8 * i)); /* transmit timestamp */
}

int sntp_answer(const uint8_t *pkt, size_t len, uint64_t origin, int64_t *ms, const char **why)
{
	uint64_t tx, secs, frac;
	int mode, version, stratum, leap;

	if (len < 48) {
		*why = "short answer";
		return -1;
	}
	leap = pkt[0] >> 6;
	version = pkt[0] >> 3 & 7;
	mode = pkt[0] & 7;
	stratum = pkt[1];
	if (mode != 4 || version < 3 || version > 4) {
		*why = "not a server answer";
		return -1;
	}
	if (get64(pkt + 24) != origin) {
		*why = "answer to another request";
		return -1;
	}
	if (stratum == 0 || stratum > 15 || leap == 3) {
		*why = "server not synchronised";
		return -1;
	}
	tx = get64(pkt + 40);
	secs = tx >> 32;
	frac = tx & 0xffffffffULL;
	if (secs < NTP_UNIX_OFFSET + CLOCK_VALID_FROM) {
		*why = "time from the server out of range";
		return -1;
	}
	*ms = (int64_t)(secs - NTP_UNIX_OFFSET) * 1000 + (int64_t)(frac * 1000 >> 32);
	return 0;
}

int64_t clock_offset(int64_t t1, int64_t server, int64_t t4)
{
	return server - (t1 + (t4 - t1) / 2);
}

long wifi_dbm(double level)
{
	if (level < 0)
		return (long)level;
	if (level > 0 && level <= 100)
		return (long)level - 100;
	return 0;
}

#ifndef PCL_HOST_TEST

static uint64_t random64(void)
{
	uint64_t v = 0;
	FILE *f = fopen("/dev/urandom", "rb");

	if (f) {
		if (fread(&v, sizeof(v), 1, f) != 1)
			v = 0;
		fclose(f);
	}
	if (!v) {
		struct timespec t;
		clock_gettime(CLOCK_MONOTONIC, &t);
		v = (uint64_t)t.tv_sec << 32 ^ (uint64_t)t.tv_nsec ^ (uint64_t)getpid() << 16;
	}
	return v;
}

static int64_t now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_REALTIME, &t);
	return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int ask_one(const struct addrinfo *ai, int64_t *offset_ms, const char **why)
{
	struct timeval tv = { .tv_sec = 3 };
	uint8_t pkt[48], in[68];
	uint64_t origin = random64();
	int64_t t1, t4, server;
	ssize_t n;
	int fd, rc = -1;

	fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		*why = "no socket";
		return -1;
	}
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	sntp_request(pkt, origin);
	t1 = now_ms();
	if (connect(fd, ai->ai_addr, ai->ai_addrlen) || send(fd, pkt, sizeof(pkt), 0) != (ssize_t)sizeof(pkt)) {
		*why = "could not send";
	} else if ((n = recv(fd, in, sizeof(in), 0)) < 0) {
		*why = "no answer within 3 s";
	} else {
		t4 = now_ms();
		rc = sntp_answer(in, (size_t)n, origin, &server, why);
		if (!rc)
			*offset_ms = clock_offset(t1, server, t4);
	}
	close(fd);
	return rc;
}

int clock_ask(const char *server, int64_t *offset_ms, const char **why)
{
	struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM }, *ai = NULL, *a;
	int tried = 0, rc = -1;

	if (getaddrinfo(server, "123", &hints, &ai) || !ai) {
		*why = "name not resolved";
		return -1;
	}
	/* A pool name has several addresses; one of them may be silent. */
	for (a = ai; a && tried < 3 && rc; a = a->ai_next, tried++)
		rc = ask_one(a, offset_ms, why);
	freeaddrinfo(ai);
	return rc;
}

/* Which ntpd runs, if any: its command line, for the log only. */
static void ntpd_line(char *out, size_t cap)
{
	DIR *d = opendir("/proc");
	struct dirent *e;

	snprintf(out, cap, "does not run");
	if (!d)
		return;
	while ((e = readdir(d))) {
		char path[64], comm[32] = "";
		FILE *f;
		size_t n;

		if (e->d_name[0] < '1' || e->d_name[0] > '9')
			continue;
		snprintf(path, sizeof(path), "/proc/%.20s/comm", e->d_name);
		if (!(f = fopen(path, "r")))
			continue;
		if (!fgets(comm, sizeof(comm), f) || strncmp(comm, "ntpd", 4)) {
			fclose(f);
			continue;
		}
		fclose(f);
		snprintf(out, cap, "runs");
		snprintf(path, sizeof(path), "/proc/%.20s/cmdline", e->d_name);
		if ((f = fopen(path, "r"))) {
			char line[160];
			n = fread(line, 1, sizeof(line) - 1, f);
			fclose(f);
			for (size_t i = 0; i < n; i++)
				if (line[i] == '\0')
					line[i] = ' ';
				else if (line[i] < 0x20 || line[i] == 0x7f)
					line[i] = '?';
			while (n && line[n - 1] == ' ')
				n--;
			line[n] = '\0';
			snprintf(out, cap, "runs as '%s'", line);
		}
		break;
	}
	closedir(d);
}

static void stamp(time_t t, char *out, size_t cap)
{
	struct tm tm;
	gmtime_r(&t, &tm);
	strftime(out, cap, "%Y-%m-%d %H:%M:%S UTC", &tm);
}

static int step(int64_t offset_ms)
{
	int64_t t = now_ms() + offset_ms;
	struct timeval tv = { .tv_sec = (time_t)(t / 1000), .tv_usec = (suseconds_t)(t % 1000 * 1000) };
	return settimeofday(&tv, NULL);
}

/* Until the clock is set: ask every RETRY_S and set it. */
static void set_once(void)
{
	char when[32], ntpd[200];
	int tries = 0;

	ntpd_line(ntpd, sizeof(ntpd));
	if (time(NULL) >= CLOCK_VALID_FROM) {
		stamp(time(NULL), when, sizeof(when));
		LOG("clock: %s, already set (by ntpd or an earlier camd); ntpd %s", when, ntpd);
		return;
	}
	LOG("clock: still unset after %d s; ntpd %s; asking %s myself", FIRST_CHECK_S, ntpd, cfg.ntp_server);
	for (;;) {
		const char *why = "";
		int64_t off;

		if (time(NULL) >= CLOCK_VALID_FROM) {
			stamp(time(NULL), when, sizeof(when));
			LOG("clock: %s, set meanwhile (by ntpd)", when);
			return;
		}
		if (!clock_ask(cfg.ntp_server, &off, &why)) {
			if (step(off)) {
				ERR("clock: answer from %s, but setting the clock failed", cfg.ntp_server);
			} else {
				stamp(time(NULL), when, sizeof(when));
				LOG("clock: set to %s from %s", when, cfg.ntp_server);
				return;
			}
		} else if (tries % 10 == 0) {
			LOG("clock: %s: %s; trying again every %d s", cfg.ntp_server, why, RETRY_S);
		}
		tries++;
		sleep(RETRY_S);
	}
}

/* Once set: every CHECK_S, correct an offset of a second or more. */
static void keep(void)
{
	int fails = 0;

	for (;;) {
		const char *why = "";
		int64_t off;

		sleep(CHECK_S);
		if (clock_ask(cfg.ntp_server, &off, &why)) {
			if (fails++ % 4 == 0)
				LOG("clock: check with %s failed: %s", cfg.ntp_server, why);
			continue;
		}
		fails = 0;
		if (off > -CORRECT_FROM_MS && off < CORRECT_FROM_MS)
			continue;
		if (off <= -CORRECT_MAX_S * 1000LL || off >= CORRECT_MAX_S * 1000LL) {
			LOG("clock: %s says the clock is %lld s off; more than %d s, not corrected", cfg.ntp_server,
			    (long long)(off / 1000), CORRECT_MAX_S);
			continue;
		}
		if (step(off))
			ERR("clock: %.1f s off, setting the clock failed", (double)off / 1000);
		else
			LOG("clock: was %.1f s off, corrected from %s", (double)off / 1000, cfg.ntp_server);
	}
}

static void *loop(void *arg)
{
	(void)arg;
	sleep(FIRST_CHECK_S);
	set_once();
	keep();
	return NULL;
}

void clock_start(void)
{
	pthread_t t;
	pthread_attr_t attr;
	const char *tz = getenv("TZ");

	tzset();
	LOG("clock: time zone %s (timezone in camera.conf)", tz && *tz ? tz : "UTC");
	if (!cfg.ntp_server[0])
		return;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, 64 * 1024);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	if (pthread_create(&t, &attr, loop, NULL))
		ERR("clock: check not started");
	pthread_attr_destroy(&attr);
}

#endif
