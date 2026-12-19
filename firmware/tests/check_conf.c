/* check_conf FILE: reads a camera.conf with camd's own parser and fails on
 * any refused line or a setting that keeps pictures off. CI runs it on the
 * file the Connect Local page generates (extension/ui/src/conf.test.ts). */
#include <stdio.h>

#include "config.h"

const char *log_clock(void) { return "--:--:--"; }

int main(int argc, char **argv)
{
	struct config c;
	const char *problem;
	int refused;

	if (argc != 2) {
		fprintf(stderr, "usage: check_conf <camera.conf>\n");
		return 2;
	}
	config_defaults(&c);
	refused = config_load(&c, argv[1]);
	problem = config_check(&c);
	if (problem)
		fprintf(stderr, "%s\n", problem);
	if (refused || problem)
		return 1;
	printf("ok: %s accepted\n", argv[1]);
	return 0;
}
