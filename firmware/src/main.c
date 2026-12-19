/* camd - camera daemon of pcl-buddycamlocal for the Buddy3D camera (RV1103).
 *
 * Phase 1: JPEG pictures on request over HTTP with Basic auth, for programs
 * on the local network (timelapse, bed check). Pairing with Connect Local,
 * settings and updates follow. */
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "board.h"
#include "camera.h"
#include "config.h"
#include "log.h"
#include "server.h"

#ifndef BCL_VERSION
#define BCL_VERSION "dev"
#endif

static atomic_bool quit;

const char *log_clock(void)
{
	static __thread char buf[16];
	time_t t = time(NULL);
	struct tm tm;

	localtime_r(&t, &tm);
	strftime(buf, sizeof(buf), "%H:%M:%S", &tm);
	return buf;
}

static void on_signal(int sig)
{
	(void)sig;
	atomic_store(&quit, true);
	alarm(15); /* if teardown hangs in a vendor call, SIGALRM ends us */
}

static void usage(const char *argv0)
{
	fprintf(stderr, "usage: %s [-c camera.conf] [-t]\n"
			"  -c FILE  settings file\n"
			"  -t       check the settings file and exit\n", argv0);
}

int main(int argc, char **argv)
{
	const char *conf = NULL, *problem;
	int c, check_only = 0, serving = 0, rc = 1;

	setvbuf(stdout, NULL, _IOLBF, 0);
	setvbuf(stderr, NULL, _IOLBF, 0);
	config_defaults(&cfg);

	while ((c = getopt(argc, argv, "c:th")) != -1) {
		switch (c) {
		case 'c':
			conf = optarg;
			break;
		case 't':
			check_only = 1;
			break;
		default:
			usage(argv[0]);
			return 2;
		}
	}
	int refused = conf ? config_load(&cfg, conf) : 0;
	if (refused < 0)
		return 1;
	problem = config_check(&cfg);
	if (check_only) {
		if (problem)
			ERR("%s", problem);
		return problem || refused ? 1 : 0;
	}

	LOG("pcl-buddycamlocal %s starting", BCL_VERSION);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGPIPE, SIG_IGN);

	board_ir_leds(0);
	if (cfg.ircut)
		board_ircut_day();

	if (camera_start())
		goto out;
	if (problem)
		ERR("%s", problem);
	else if (cfg.still_port > 0)
		serving = !server_start();
	/* LED on = pictures are served */
	if (cfg.led && serving)
		board_status_led(1);

	rc = 0;
	while (!atomic_load(&quit))
		usleep(200 * 1000);
	LOG("stopping");
out:
	if (serving)
		server_stop();
	camera_stop();
	board_status_led(0);
	return rc;
}
