/* The Connect Local client of camd on the host, for tests/pcl-e2e.sh: no
 * camera, a counter for frames and pictures, and the pairing code written
 * to stdout instead of into a picture.
 *
 * usage: pcl_main camera.conf DIR SECONDS */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "camera.h"
#include "config.h"
#include "log.h"
#include "pcl.h"
#include "server.h"

const char *log_clock(void) { return "--:--:--"; }

unsigned long long camera_frames(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (unsigned long long)t.tv_sec * 30; /* 30 frames a second */
}

void camera_set_overlay(const char *text)
{
	printf("overlay: %s\n", text && text[0] ? text : "(none)");
	fflush(stdout);
}

unsigned long long server_pictures(void) { return 42; }

int main(int argc, char **argv)
{
	if (argc != 4)
		return 2;
	config_defaults(&cfg);
	if (config_load(&cfg, argv[1]))
		return 2;
	pcl_set_dir(argv[2]);
	pcl_load_remote(&cfg);
	printf("still_quality=%d still_password=%s\n", cfg.still_quality, cfg.still_password[0] ? "set" : "unset");
	fflush(stdout);
	if (pcl_start())
		return 1;
	for (int i = 0; i < atoi(argv[3]) * 5 && !pcl_exit_code(); i++)
		usleep(200 * 1000);
	pcl_stop();
	printf("exit: %d\n", pcl_exit_code());
	return 0;
}
