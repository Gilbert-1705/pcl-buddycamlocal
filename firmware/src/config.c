#include "config.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"

struct config cfg;

void config_defaults(struct config *c)
{
	memset(c, 0, sizeof(*c));
	c->width = 1920;
	c->height = 1080;
	c->flip = 0;
	snprintf(c->iq_dir, sizeof(c->iq_dir), "%s", "/etc/iqfiles");
	c->still_port = 80;
	c->still_quality = 80;
	c->still_min_interval = 150;
	c->still_max_clients = 4;
	snprintf(c->still_user, sizeof(c->still_user), "%s", "camera");
	c->still_password[0] = '\0';
	c->rtsp = 0;
	c->rtsp_port = 554;
	c->rtsp_fps = 15;
	c->rtsp_kbps = 2000;
	c->ircut = 1;
	c->led = 1;
}

enum kind { K_INT, K_STR };

struct key {
	const char *name;
	enum kind kind;
	size_t off;
	long min, max;                 /* K_INT: range; K_STR: length */
	int (*valid)(const char *s);   /* K_STR: extra check, may be NULL */
	int empty_ok;                  /* K_STR: "" means not set */
};

static int valid_user(const char *s)
{
	for (; *s; s++)
		if (!isalnum((unsigned char)*s) && *s != '.' && *s != '_' && *s != '-')
			return 0;
	return 1;
}

static int valid_path(const char *s)
{
	if (s[0] != '/' || strstr(s, ".."))
		return 0;
	for (; *s; s++)
		if (!isalnum((unsigned char)*s) && !strchr("/._-", *s))
			return 0;
	return 1;
}

/* https://host[:port] with an optional trailing slash; host is a name, IPv4 or
 * [IPv6]. No user, path, query or fragment. */
static int valid_url(const char *s)
{
	const char *p;
	size_t host = 0;

	if (strncmp(s, "https://", 8))
		return 0;
	p = s + 8;
	if (*p == '[') {
		for (p++; *p && *p != ']'; p++, host++)
			if (!isxdigit((unsigned char)*p) && *p != ':' && *p != '.')
				return 0;
		if (*p++ != ']')
			return 0;
	} else {
		for (; *p && *p != ':' && *p != '/'; p++, host++)
			if (!isalnum((unsigned char)*p) && *p != '.' && *p != '-')
				return 0;
	}
	if (!host)
		return 0;
	if (*p == ':') {
		long port = 0;
		size_t d = 0;
		for (p++; isdigit((unsigned char)*p) && d < 6; p++, d++)
			port = port * 10 + (*p - '0');
		if (!d || port < 1 || port > 65535)
			return 0;
	}
	if (*p == '/')
		p++;
	return *p == '\0';
}

/* pcl_ + base62, as Connect Local mints its API tokens. */
static int valid_token(const char *s)
{
	if (strncmp(s, "pcl_", 4))
		return 0;
	for (s += 4; *s; s++)
		if (!isalnum((unsigned char)*s) && *s != '_')
			return 0;
	return 1;
}

static int valid_pin(const char *s)
{
	for (; *s; s++)
		if (!isxdigit((unsigned char)*s))
			return 0;
	return 1;
}

#define OFF(f) offsetof(struct config, f)
static const struct key keys[] = {
	{ "width", K_INT, OFF(width), 320, 1920, NULL, 0 },
	{ "height", K_INT, OFF(height), 240, 1080, NULL, 0 },
	{ "flip", K_INT, OFF(flip), 0, 3, NULL, 0 },
	{ "iq_dir", K_STR, OFF(iq_dir), 1, CFG_STR_MAX - 1, valid_path, 0 },
	{ "still_port", K_INT, OFF(still_port), 0, 65535, NULL, 0 },
	{ "still_quality", K_INT, OFF(still_quality), 1, 99, NULL, 0 },
	{ "still_min_interval_ms", K_INT, OFF(still_min_interval), 0, 10000, NULL, 0 },
	{ "still_max_clients", K_INT, OFF(still_max_clients), 1, 8, NULL, 0 },
	{ "still_user", K_STR, OFF(still_user), 1, 32, valid_user, 0 },
	{ "still_password", K_STR, OFF(still_password), 12, 64, NULL, 1 },
	{ "rtsp", K_INT, OFF(rtsp), 0, 1, NULL, 0 },
	{ "rtsp_port", K_INT, OFF(rtsp_port), 1, 65535, NULL, 0 },
	{ "rtsp_fps", K_INT, OFF(rtsp_fps), 5, 30, NULL, 0 },
	{ "rtsp_kbps", K_INT, OFF(rtsp_kbps), 250, 6000, NULL, 0 },
	{ "ircut", K_INT, OFF(ircut), 0, 1, NULL, 0 },
	{ "led", K_INT, OFF(led), 0, 1, NULL, 0 },
	{ "pcl_url", K_STR, OFF(pcl_url), 12, CFG_STR_MAX - 1, valid_url, 1 },
	{ "pcl_token", K_STR, OFF(pcl_token), 20, CFG_STR_MAX - 1, valid_token, 1 },
	{ "pcl_pin", K_STR, OFF(pcl_pin), 64, 64, valid_pin, 1 },
};

/* Keys read by the boot script (lp_app.sh), not by the daemon. */
static const char *const boot_keys[] = {
	"hostname", "wifi_ssid", "wifi_psk", "ip_mode", "static_ip", "static_netmask",
	"static_gateway", "static_dns", "ntp_server", "timezone", "lan_only",
};

static char *trim(char *s)
{
	char *e;

	while (isspace((unsigned char)*s))
		s++;
	e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = '\0';
	return s;
}

/* Printable ASCII and UTF-8 bytes only; no control characters. */
static int printable(const char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20 || *s == 0x7f)
			return 0;
	return 1;
}

int config_line(struct config *c, char *line, const char **why)
{
	char *s = trim(line), *eq, *key, *val;
	size_t n;

	*why = "";
	if (!*s || *s == '#')
		return 1;
	eq = strchr(s, '=');
	if (!eq) {
		*why = "no '='";
		return -1;
	}
	*eq = '\0';
	key = trim(s);
	val = trim(eq + 1);
	n = strlen(val);
	if (n >= 2 && (val[0] == '"' || val[0] == '\'') && val[n - 1] == val[0]) {
		val[n - 1] = '\0';
		val++;
		n -= 2;
	}

	/* The boot script checks ntp_server (is_server_name); camd keeps a copy
	 * for its clock check if it fits, and stays quiet otherwise. */
	if (!strcmp(key, "ntp_server")) {
		const char *p = val;
		if (n < CFG_STR_MAX && *val != '-')
			for (; *p && (isalnum((unsigned char)*p) || *p == '.' || *p == '-'); p++)
				;
		if (n < CFG_STR_MAX && *val != '-' && !*p)
			memcpy(c->ntp_server, val, n + 1);
		return 1;
	}
	for (size_t i = 0; i < sizeof(boot_keys) / sizeof(boot_keys[0]); i++)
		if (!strcmp(key, boot_keys[i]))
			return 1;

	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		const struct key *k = &keys[i];
		if (strcmp(key, k->name))
			continue;
		if (k->kind == K_INT) {
			char *end;
			long v;
			errno = 0;
			v = strtol(val, &end, 10);
			if (!*val || *end || errno) {
				*why = "not a whole number";
				return -1;
			}
			if (v < k->min || v > k->max) {
				*why = "out of range";
				return -1;
			}
			*(int *)((char *)c + k->off) = (int)v;
			return 0;
		}
		if (!(n == 0 && k->empty_ok) && ((long)n < k->min || (long)n > k->max)) {
			*why = "wrong length";
			return -1;
		}
		if (n && (!printable(val) || (k->valid && !k->valid(val)))) {
			*why = "characters not allowed";
			return -1;
		}
		memcpy((char *)c + k->off, val, n + 1);
		return 0;
	}
	*why = "unknown key";
	return -1;
}

int config_load(struct config *c, const char *path)
{
	char line[512];
	int lineno = 0, refused = 0;
	FILE *f = fopen(path, "r");

	if (!f) {
		ERR("config: cannot open %s", path);
		return -1;
	}
	while (fgets(line, sizeof(line), f)) {
		const char *why;
		char key[40];
		size_t len = strcspn(line, "=");

		lineno++;
		if (!strchr(line, '\n') && !feof(f)) {
			int ch;
			/* skip the rest; never parse (or log) a fragment of a value */
			while ((ch = fgetc(f)) != EOF && ch != '\n')
				;
			ERR("config: line %d is too long, ignored", lineno);
			refused++;
			continue;
		}
		/* remember the key for the message; the value may be a secret */
		snprintf(key, sizeof(key), "%.*s", (int)(len < sizeof(key) - 1 ? len : sizeof(key) - 1), line);
		if (config_line(c, line, &why) < 0) {
			ERR("config: line %d (%s): %s, ignored", lineno, trim(key), why);
			refused++;
		}
	}
	fclose(f);
	return refused;
}

const char *config_check(const struct config *c)
{
	if (c->still_port > 0 && !c->still_password[0])
		return "still_password is not set (12 to 64 characters); /still stays off";
	if (c->rtsp && !c->still_password[0])
		return "rtsp needs still_password (12 to 64 characters); pictures and video stay off";
	if (c->rtsp && c->rtsp_port == c->still_port)
		return "rtsp_port and still_port must differ";
	if (c->width % 16 || c->height % 2)
		return "width must be a multiple of 16 and height even";
	return NULL;
}
