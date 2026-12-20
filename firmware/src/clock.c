/* Clock check and SNTP client (see clock.h).
 *
 * Unauthenticated like ntpd's default: a device on the network path could
 * set a wrong time. The clock is only set while it is clearly unset (before
 * 2025), only from ntp_server in camera.conf, and only from an answer that
 * echoes a random origin timestamp. camd's TLS with pcl_pin does not depend
 * on the time; with pcl-ca.pem it does, as with ntpd. */
#define _GNU_SOURCE
#include "clock.h"

#include <dirent.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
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
#define RETRY_S         60
#endif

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

int sntp_answer(const uint8_t *pkt, size_t len, uint64_t origin, time_t *out, const char **why)
{
	uint64_t tx;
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
	tx = get64(pkt + 40) >> 32;
	if (tx < NTP_UNIX_OFFSET + CLOCK_VALID_FROM) {
		*why = "time from the server out of range";
		return -1;
	}
	*out = (time_t)(tx - NTP_UNIX_OFFSET);
	return 0;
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

int clock_ask(const char *server, time_t *when, const char **why)
{
	struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM }, *ai = NULL;
	struct timeval tv = { .tv_sec = 3 };
	uint8_t pkt[48], in[68];
	uint64_t origin = random64();
	ssize_t n;
	int fd, rc = -1;

	if (getaddrinfo(server, "123", &hints, &ai) || !ai) {
		*why = "name not resolved";
		return -1;
	}
	fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		*why = "no socket";
		freeaddrinfo(ai);
		return -1;
	}
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	sntp_request(pkt, origin);
	if (connect(fd, ai->ai_addr, ai->ai_addrlen) || send(fd, pkt, sizeof(pkt), 0) != (ssize_t)sizeof(pkt)) {
		*why = "could not send";
	} else if ((n = recv(fd, in, sizeof(in), 0)) < 0) {
		*why = "no answer within 3 s (UDP 123 blocked?)";
	} else {
		rc = sntp_answer(in, (size_t)n, origin, when, why);
	}
	close(fd);
	freeaddrinfo(ai);
	return rc;
}

/* Is a process called ntpd running? For the log only. */
static int ntpd_running(void)
{
	DIR *d = opendir("/proc");
	struct dirent *e;
	int found = 0;

	if (!d)
		return -1;
	while (!found && (e = readdir(d))) {
		char path[64], comm[32] = "";
		FILE *f;
		if (e->d_name[0] < '1' || e->d_name[0] > '9')
			continue;
		snprintf(path, sizeof(path), "/proc/%.20s/comm", e->d_name);
		if (!(f = fopen(path, "r")))
			continue;
		if (fgets(comm, sizeof(comm), f) && !strncmp(comm, "ntpd", 4))
			found = 1;
		fclose(f);
	}
	closedir(d);
	return found;
}

static void stamp(time_t t, char *out, size_t cap)
{
	struct tm tm;
	gmtime_r(&t, &tm);
	strftime(out, cap, "%Y-%m-%d %H:%M:%S UTC", &tm);
}

static void *loop(void *arg)
{
	char when[32];
	int tries = 0;

	(void)arg;
	sleep(FIRST_CHECK_S);
	if (time(NULL) >= CLOCK_VALID_FROM) {
		stamp(time(NULL), when, sizeof(when));
		LOG("clock: %s (set by ntpd)", when);
		return NULL;
	}
	LOG("clock: still unset after %d s; ntpd %s; asking %s myself", FIRST_CHECK_S,
	    ntpd_running() > 0 ? "runs but has not set it" : "does not run", cfg.ntp_server);
	for (;;) {
		const char *why = "";
		time_t t;

		if (time(NULL) >= CLOCK_VALID_FROM) {
			stamp(time(NULL), when, sizeof(when));
			LOG("clock: %s (set meanwhile by ntpd)", when);
			return NULL;
		}
		if (!clock_ask(cfg.ntp_server, &t, &why)) {
			struct timeval tv = { .tv_sec = t };
			stamp(t, when, sizeof(when));
			if (settimeofday(&tv, NULL))
				ERR("clock: %s from %s, but setting the clock failed", when, cfg.ntp_server);
			else
				LOG("clock: set to %s from %s", when, cfg.ntp_server);
			return NULL;
		}
		if (tries++ % 10 == 0)
			LOG("clock: %s: %s; trying again every %d s", cfg.ntp_server, why, RETRY_S);
		sleep(RETRY_S);
	}
}

void clock_start(void)
{
	pthread_t t;
	pthread_attr_t attr;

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
