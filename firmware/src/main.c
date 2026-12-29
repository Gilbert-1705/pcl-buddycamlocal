/* camd - camera daemon of pcl-buddycamlocal for the Buddy3D camera (RV1103).
 *
 * JPEG pictures on request over HTTP with Basic auth, for programs on the
 * local network (timelapse, bed check), H.264 video over RTSP (off by
 * default), and, with pcl_url set, reports to
 * the BuddyCam Local extension in Prusa Connect Local (pcl.c). */
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <libgen.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "board.h"
#include "camera.h"
#include "clock.h"
#include "config.h"
#include "log.h"
#include "pcl.h"
#include "rtsp_server.h"
#include "update.h"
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
	fprintf(stderr, "usage: %s [-c camera.conf] [-d DIR] [-t]\n"
			"  -c FILE  settings file\n"
			"  -d DIR   folder for remote.conf, pcl-id, pcl-ca.pem and logs\n"
			"           (default: buddycam next to the settings file)\n"
			"  -t       check the settings file and exit\n", argv0);
}

int main(int argc, char **argv)
{
	const char *conf = NULL, *dir = NULL, *problem;
	int c, check_only = 0, serving = 0, streaming = 0, rc = 1;

	config_defaults(&cfg);

	while ((c = getopt(argc, argv, "c:d:th")) != -1) {
		switch (c) {
		case 'c':
			conf = optarg;
			break;
		case 'd':
			dir = optarg;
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
	if (check_only) {
		problem = config_check(&cfg);
		if (problem)
			ERR("%s", problem);
		return problem || refused ? 1 : 0;
	}

	LOG("pcl-buddycamlocal %s starting", BCL_VERSION);
	if (dir) {
		pcl_set_dir(dir);
	} else if (conf) {
		char copy[256], d[300];
		snprintf(copy, sizeof(copy), "%s", conf);
		snprintf(d, sizeof(d), "%s/buddycam", dirname(copy));
		pcl_set_dir(d);
	}
	pcl_load_remote(&cfg);
	problem = config_check(&cfg);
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
	if (!problem && cfg.rtsp)
		streaming = !rtsp_server_start();
	/* LED on = pictures or video are served */
	if (cfg.led && (serving || streaming))
		board_status_led(1);

	pcl_start();
	clock_start();

	rc = 0;
	while (!atomic_load(&quit) && !pcl_exit_code())
		usleep(200 * 1000);
	rc = pcl_exit_code();
	LOG("stopping%s", rc == PCL_EXIT_REBOOT    ? " for a restart of the camera"
			  : rc == UPDATE_EXIT       ? " to apply an update"
			  : rc == UPDATE_TRIAL_EXIT ? " to go back to the previous version"
			  : rc                      ? " for a restart"
						    : "");
	pcl_stop();
out:
	if (serving)
		server_stop();
	if (streaming)
		rtsp_server_stop();
	camera_stop();
	board_status_led(0);
	return rc;
}
