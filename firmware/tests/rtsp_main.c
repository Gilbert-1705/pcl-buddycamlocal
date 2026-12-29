/* Runs the real RTSP server (rtsp_server.c, video.c) with frames from an
 * H.264 file in place of the encoder, for tests/rtsp.sh.
 * Usage: rtsp_main <port> <file.h264> (one access unit starts with an AUD) */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "config.h"
#include "picture.h"
#include "rtsp_server.h"
#include "video.h"

const char *log_clock(void) { return "00:00:00"; }

static volatile sig_atomic_t quit;
static void on_term(int sig) { (void)sig; quit = 1; }

static size_t next_aud(const uint8_t *b, size_t len, size_t from)
{
	for (size_t i = from; i + 5 <= len; i++)
		if (!memcmp(b + i, "\0\0\0\1\x09", 5))
			return i;
	return len;
}

int main(int argc, char **argv)
{
	static uint8_t buf[8 << 20];
	size_t len, at = 0;
	int running = 0;
	FILE *f;

	if (argc != 3 || !(f = fopen(argv[2], "rb")))
		return 2;
	len = fread(buf, 1, sizeof(buf), f);
	fclose(f);
	config_defaults(&cfg);
	cfg.rtsp = 1;
	cfg.rtsp_port = atoi(argv[1]);
	snprintf(cfg.still_password, sizeof(cfg.still_password), "%s", "test-password-123");
	signal(SIGTERM, on_term);
	signal(SIGPIPE, SIG_IGN);
	if (rtsp_server_start())
		return 1;
	while (!quit) {
		usleep(1000000 / 30);
		if (!video_wanted()) {
			if (running)
				printf("encoder off\n");
			fflush(stdout);
			running = 0;
			continue;
		}
		if (!running)
			printf("encoder on\n");
		fflush(stdout);
		running = 1;
		if (video_take_key_request())
			at = 0; /* the file starts with a key frame */
		if (at >= len)
			at = 0;
		size_t end = next_aud(buf, len, at + 5);
		video_publish(buf + at, end - at, now_us());
		at = end;
	}
	rtsp_server_stop();
	/* forget the ring, so that the leak check sees only real leaks */
	for (int i = 0; i < 60 && video_wanted(); i++)
		usleep(100 * 1000);
	return 0;
}
