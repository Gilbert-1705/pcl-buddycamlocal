/* Runs the real HTTP server (server.c) with a fake encoder on the host, for
 * tests/server.sh. Usage: server_main <port> */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "config.h"
#include "picture.h"
#include "server.h"

const char *log_clock(void) { return "00:00:00"; }

static struct picture *fake_encode(void)
{
	struct picture *p = picture_alloc(4);

	usleep(50 * 1000);
	if (p)
		memcpy(p->data, "JPEG", 4);
	return p;
}

static volatile sig_atomic_t quit;
static void on_term(int sig) { (void)sig; quit = 1; }

int main(int argc, char **argv)
{
	config_defaults(&cfg);
	cfg.still_port = argc > 1 ? atoi(argv[1]) : 18080;
	snprintf(cfg.still_password, sizeof(cfg.still_password), "%s", "test-password-123");
	picture_setup(fake_encode, 150);
	signal(SIGTERM, on_term);
	signal(SIGPIPE, SIG_IGN);
	if (server_start())
		return 1;
	while (!quit)
		usleep(100 * 1000);
	server_stop();
	picture_reset();
	return 0;
}
