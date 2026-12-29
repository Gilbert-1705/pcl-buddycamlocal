/* Settings of the camera daemon, read from camera.conf on the SD card.
 *
 * The file is plain KEY=VALUE text. It is parsed here and never executed as a
 * shell script. Every key has a type and an allowed range; a value outside it
 * is rejected and the default stays. */
#ifndef BCL_CONFIG_H
#define BCL_CONFIG_H

#include <stddef.h>

#define CFG_STR_MAX 128

struct config {
	int width;               /* image width, pixels */
	int height;              /* image height, pixels */
	int flip;                /* 0 none, 1 mirror, 2 flip, 3 rotate 180 */
	char iq_dir[CFG_STR_MAX];

	int still_port;          /* HTTP port for /still, 0 = off */
	int still_quality;       /* JPEG quality 1..99 */
	int still_min_interval;  /* ms; requests within this share one picture */
	int still_max_clients;   /* concurrent HTTP connections */
	char still_user[CFG_STR_MAX];
	char still_password[CFG_STR_MAX];

	/* Video over RTSP, with still_user and still_password. */
	int rtsp;                /* 1 = on */
	int rtsp_port;
	int rtsp_fps;            /* frames per second */
	int rtsp_kbps;           /* average bit rate, kbit/s */

	int ircut;               /* 1 = put the IR-cut filter in front at start */
	int led;                 /* 1 = green LED on while camd runs */

	/* Connect Local (docs/device-api.md). Empty pcl_url: camd never calls out. */
	char pcl_url[CFG_STR_MAX];   /* https://host[:port], no path */
	char pcl_token[CFG_STR_MAX]; /* PCL API token, scope operate */
	char pcl_pin[CFG_STR_MAX];   /* SHA-256 of the server certificate, 64 hex */

	/* Read by the boot script; camd uses it only to check the clock (clock.c). */
	char ntp_server[CFG_STR_MAX];
};

extern struct config cfg;

void config_defaults(struct config *c);

/* Parse one "KEY=VALUE" line. Returns 0 if applied, 1 if the line is empty, a
 * comment or a key that belongs to the boot script, -1 if invalid (unknown key
 * or value out of range). On -1, *why points to a short reason. */
int config_line(struct config *c, char *line, const char **why);

/* Read a whole file. Invalid lines are logged (key only, never the value) and
 * skipped. Returns the number of skipped lines, or -1 if the file cannot be
 * opened. */
int config_load(struct config *c, const char *path);

/* Problems that keep the daemon from serving pictures safely; NULL if none. */
const char *config_check(const struct config *c);

#endif
