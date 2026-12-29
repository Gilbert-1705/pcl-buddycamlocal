/* Connect Local client: identity, pairing code, status, settings, logs.
 * The protocol is docs/device-api.md; the module half is extension/internal/cam. */
#include "pcl.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "json.h"
#include "log.h"

#ifndef PCL_HOST_TEST
#include "camera.h"
#include "clock.h"
#include "server.h"
#include "tls.h"
#include "update.h"
#endif

#ifndef BCL_VERSION
#define BCL_VERSION "dev"
#endif

/* The module's address: the host derives it from where it was installed
 * from (github.com/gilbert-1705/pcl-buddycamlocal). */
#define NAMESPACE "com.github.aux.gilbert-1705.pcl-buddycamlocal"
#define API "/api/v1/modules/" NAMESPACE "/device/v1/"

#define REPORT_EVERY_S 10
#define TIMEOUT_MS 10000
#define ANSWER_MAX (32 * 1024)
#define LOG_TAIL (32 * 1024)

static char dir[128] = "/mnt/sdcard/buddycam";
static struct config card;          /* camera.conf alone */
static int settings_rev;            /* of the remote.conf in use */
static char settings_error[200];    /* keys refused in it */
static char remote_password[CFG_STR_MAX];

static const char *const remote_keys[] = {
	"width", "height", "flip", "still_quality", "still_min_interval_ms", "still_max_clients",
	"still_user", "still_password", "ircut", "led", "rtsp", "rtsp_fps", "rtsp_kbps",
};

void pcl_set_dir(const char *d)
{
	snprintf(dir, sizeof(dir), "%s", d);
}

int pcl_remote_key(const char *key)
{
	for (size_t i = 0; i < sizeof(remote_keys) / sizeof(remote_keys[0]); i++)
		if (!strcmp(key, remote_keys[i]))
			return 1;
	return 0;
}

static void path(char *out, size_t cap, const char *name)
{
	snprintf(out, cap, "%s/%s", dir, name);
}

static void split_key(char *line, char **key, char **val)
{
	char *eq = strchr(line, '=');

	*key = line;
	*val = NULL;
	if (!eq)
		return;
	*eq = '\0';
	*val = eq + 1;
	while (isspace((unsigned char)**key))
		(*key)++;
	for (char *e = *key + strlen(*key); e > *key && isspace((unsigned char)e[-1]);)
		*--e = '\0';
	while (isspace((unsigned char)**val))
		(*val)++;
	for (char *e = *val + strlen(*val); e > *val && isspace((unsigned char)e[-1]);)
		*--e = '\0';
}

int pcl_load_remote(struct config *c)
{
	char p[192], line[CFG_STR_MAX * 2];
	FILE *f;
	int refused = 0;
	struct config before;

	card = *c;
	if (!c->pcl_url[0])
		return 0;
	path(p, sizeof(p), "remote.conf");
	if (!(f = fopen(p, "r")))
		return 0;
	before = *c;
	while (fgets(line, sizeof(line), f)) {
		char copy[sizeof(line)], *key, *val;
		const char *why = NULL;
		size_t n = strlen(line);

		if (n && line[n - 1] != '\n' && !feof(f)) { /* over-long line */
			int ch;
			while ((ch = fgetc(f)) != EOF && ch != '\n')
				;
			refused++;
			continue;
		}
		memcpy(copy, line, n + 1);
		split_key(copy, &key, &val);
		if (!val || key[0] == '#' || !key[0])
			continue;
		if (!strcmp(key, "settings_rev")) {
			settings_rev = atoi(val);
			continue;
		}
		if (!strcmp(key, "refused")) {
			snprintf(settings_error, sizeof(settings_error), "%s", val);
			continue;
		}
		if (!pcl_remote_key(key) || config_line(c, line, &why) != 0) {
			ERR("remote.conf: %s refused", key);
			refused++;
		}
	}
	fclose(f);
	if (config_check(c)) {
		ERR("remote.conf: %s; using camera.conf alone", config_check(c));
		*c = before;
		snprintf(settings_error, sizeof(settings_error), "%s", "remote.conf");
		return refused + 1;
	}
	if (c->still_password[0] && strcmp(c->still_password, before.still_password))
		snprintf(remote_password, sizeof(remote_password), "%s", c->still_password);
	LOG("pcl: settings %d from Connect Local in use%s%s", settings_rev, settings_error[0] ? ", refused: " : "",
	    settings_error);
	return refused;
}

int pcl_split_url(const char *url, char *host, size_t hostcap, char *port, size_t portcap)
{
	const char *p, *end;
	size_t n;

	if (strncmp(url, "https://", 8))
		return -1;
	p = url + 8;
	if (*p == '[') {
		if (!(end = strchr(p, ']')))
			return -1;
		n = (size_t)(end - p - 1);
		if (n == 0 || n >= hostcap)
			return -1;
		memcpy(host, p + 1, n);
		host[n] = '\0';
		p = end + 1;
	} else {
		n = strcspn(p, ":/");
		if (n == 0 || n >= hostcap)
			return -1;
		memcpy(host, p, n);
		host[n] = '\0';
		p += n;
	}
	if (*p == ':') {
		n = strcspn(p + 1, "/");
		if (n == 0 || n >= portcap)
			return -1;
		memcpy(port, p + 1, n);
		port[n] = '\0';
		p += 1 + n;
	} else {
		if (portcap < 4)
			return -1;
		strcpy(port, "443");
	}
	if (*p == '/')
		p++;
	return *p ? -1 : 0;
}

static int header_is(const char *line, size_t n, const char *name, const char **value)
{
	size_t k = strlen(name);

	if (n <= k || strncasecmp(line, name, k) || line[k] != ':')
		return 0;
	*value = line + k + 1;
	while (**value == ' ' || **value == '\t')
		(*value)++;
	return 1;
}

int pcl_parse_response(char *buf, size_t len, char **body, size_t *bodylen)
{
	char *end = NULL, *line, *out;
	int status, chunked = 0;
	long clen = -1;

	for (size_t i = 0; i + 3 < len; i++)
		if (!memcmp(buf + i, "\r\n\r\n", 4)) {
			end = buf + i;
			break;
		}
	if (!end || len < 12 || strncmp(buf, "HTTP/1.", 7) || buf[8] != ' ' || !isdigit((unsigned char)buf[9]) ||
	    !isdigit((unsigned char)buf[10]) || !isdigit((unsigned char)buf[11]))
		return -1;
	status = (buf[9] - '0') * 100 + (buf[10] - '0') * 10 + (buf[11] - '0');

	line = strstr(buf, "\r\n") + 2;
	while (line < end) {
		char *next = line;
		const char *v;
		while (next < end && !(next[0] == '\r' && next[1] == '\n'))
			next++;
		size_t n = (size_t)(next - line);
		if (header_is(line, n, "Transfer-Encoding", &v) && !strncasecmp(v, "chunked", 7))
			chunked = 1;
		else if (header_is(line, n, "Content-Length", &v))
			clen = strtol(v, NULL, 10);
		line = next + 2;
	}

	char *in = end + 4, *stop = buf + len;
	out = buf;
	if (chunked) {
		for (;;) {
			char *e;
			long size = strtol(in, &e, 16);
			if (e == in || size < 0)
				return -1;
			char *crlf = NULL;
			for (char *q = e; q + 1 < stop; q++)
				if (q[0] == '\r' && q[1] == '\n') {
					crlf = q;
					break;
				}
			if (!crlf)
				return -1;
			in = crlf + 2;
			if (size == 0)
				break;
			if (size > stop - in)
				return -1;
			memmove(out, in, (size_t)size);
			out += size;
			in += size;
			if (stop - in < 2 || in[0] != '\r' || in[1] != '\n')
				return -1;
			in += 2;
		}
	} else {
		size_t n = (size_t)(stop - in);
		if (clen >= 0 && (size_t)clen < n)
			n = (size_t)clen;
		if (clen >= 0 && (size_t)clen > n)
			return -1; /* cut short */
		memmove(out, in, n);
		out += n;
	}
	*out = '\0';
	*body = buf;
	*bodylen = (size_t)(out - buf);
	return status;
}

/* ------------------------------------------------------------ settings */

struct collect {
	const struct jr *r;
	struct config scratch;
	char *out;
	size_t cap, len;
	char *refused;
	size_t refcap;
	int has_password, overflow;
};

static void add_text(struct collect *c, const char *s)
{
	size_t n = strlen(s);

	if (c->len + n + 1 > c->cap) {
		c->overflow = 1;
		return;
	}
	memcpy(c->out + c->len, s, n + 1);
	c->len += n;
}

static void refuse(struct collect *c, const char *key)
{
	size_t used = strlen(c->refused);

	if (used + strlen(key) + 2 > c->refcap)
		return;
	snprintf(c->refused + used, c->refcap - used, "%s%s", used ? "," : "", key);
}

static void take(struct collect *c, const char *key, const char *value, int quoted)
{
	char line[CFG_STR_MAX + 64], probe[sizeof(line)];
	const char *why = NULL;

	snprintf(line, sizeof(line), quoted ? "%s=\"%s\"" : "%s=%s", key, value);
	memcpy(probe, line, sizeof(line));
	if (config_line(&c->scratch, probe, &why) != 0) {
		refuse(c, key);
		return;
	}
	add_text(c, line);
	add_text(c, "\n");
}

static int member(const struct jr *r, const char *k, size_t n, int value, void *arg)
{
	struct collect *c = arg;
	char key[40], val[CFG_STR_MAX];
	long long num;

	if (n == 0 || n >= sizeof(key))
		return 0;
	memcpy(key, k, n);
	key[n] = '\0';
	if (!pcl_remote_key(key)) {
		refuse(c, key);
		return 0;
	}
	if (jr_string(r, value, val, sizeof(val)) == 0) {
		if (!strcmp(key, "still_password"))
			c->has_password = 1;
		take(c, key, val, 1);
	} else if (jr_long(r, value, &num) == 0) {
		snprintf(val, sizeof(val), "%lld", num);
		take(c, key, val, 0);
	} else {
		refuse(c, key);
	}
	return 0;
}

int pcl_settings_text(const struct jr *answer, int rev, const struct config *base, const char *keep_password,
		      char *out, size_t cap, char *refused, size_t refcap)
{
	struct jr r = *answer;
	struct collect c = { .out = out, .cap = cap, .refused = refused, .refcap = refcap };
	char head[96];

	c.scratch = *base;
	c.r = &r;
	out[0] = '\0';
	refused[0] = '\0';
	snprintf(head, sizeof(head), "# From Connect Local, written by camd. Do not edit.\nsettings_rev=%d\n", rev);
	add_text(&c, head);
	if (jr_enter(&r, "settings") == 0)
		jr_each(&r, member, &c);
	if (!c.has_password && keep_password && keep_password[0])
		take(&c, "still_password", keep_password, 1);
	if (config_check(&c.scratch)) {
		/* nothing of it is used: say which keys came */
		c.len = 0;
		add_text(&c, head);
		snprintf(refused, refcap, "%s", "width,height");
	}
	if (refused[0]) {
		add_text(&c, "refused=");
		add_text(&c, refused);
		add_text(&c, "\n");
	}
	return c.overflow ? -1 : 0;
}

#ifndef PCL_HOST_TEST
/* ------------------------------------------------------------ the client */

/* Write a small file so that a power cut leaves the old or the new one. */
static int write_bytes(const char *name, const void *data, size_t len)
{
	char p[192], tmp[200];
	int fd, ok;

	path(p, sizeof(p), name);
	snprintf(tmp, sizeof(tmp), "%s.new", p);
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0)
		return -1;
	ok = write(fd, data, len) == (ssize_t)len && fsync(fd) == 0;
	close(fd);
	if (!ok || rename(tmp, p)) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

static int write_file(const char *name, const char *text)
{
	return write_bytes(name, text, strlen(text));
}

static pthread_t thread;
static int running;
static atomic_bool stopping;
static atomic_int exit_code;

static struct {
	char camera[17]; /* cam_ and 12 hex */
	char key[65];
	int paired;
} id;
static char code[7];
static char host[96], port[8], authority[112];
static unsigned long long last_frames;
static struct timespec last_at;

int pcl_exit_code(void) { return atomic_load(&exit_code); }

static int random_bytes(void *buf, size_t n)
{
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	ssize_t got;

	if (fd < 0)
		return -1;
	got = read(fd, buf, n);
	close(fd);
	return got == (ssize_t)n ? 0 : -1;
}

static int random_hex(char *out, size_t digits)
{
	static const char hex[] = "0123456789abcdef";
	unsigned char b[32];

	if (digits > 2 * sizeof(b) || random_bytes(b, (digits + 1) / 2))
		return -1;
	for (size_t i = 0; i < digits; i++)
		out[i] = hex[(b[i / 2] >> (i % 2 ? 0 : 4)) & 15];
	out[digits] = '\0';
	return 0;
}

/* A new pairing code. It goes into the pictures once the module says the
 * camera is not paired; a paired camera sends one too, in case the module
 * forgot the pairing. */
static void new_code(void)
{
	uint32_t v;

	do {
		if (random_bytes(&v, sizeof(v)))
			return;
	} while (v >= 4294000000u); /* 4294000000 is a multiple of 10^6 */
	snprintf(code, sizeof(code), "%06u", (unsigned)(v % 1000000u));
}

static int save_id(void)
{
	char text[160];

	snprintf(text, sizeof(text), "camera=%s\nkey=%s\npaired=%d\n", id.camera, id.key, id.paired);
	return write_file("pcl-id", text);
}

static int valid_hex(const char *s, size_t n)
{
	if (strlen(s) != n)
		return 0;
	for (; *s; s++)
		if (!isdigit((unsigned char)*s) && !(*s >= 'a' && *s <= 'f'))
			return 0;
	return 1;
}

/* The camera's id and key: made once, kept on the card. */
static int load_id(void)
{
	char p[192], line[128];
	FILE *f;

	path(p, sizeof(p), "pcl-id");
	if ((f = fopen(p, "r"))) {
		while (fgets(line, sizeof(line), f)) {
			char *key, *val;
			split_key(line, &key, &val);
			if (!val)
				continue;
			if (!strcmp(key, "camera"))
				snprintf(id.camera, sizeof(id.camera), "%s", val);
			else if (!strcmp(key, "key"))
				snprintf(id.key, sizeof(id.key), "%s", val);
			else if (!strcmp(key, "paired"))
				id.paired = atoi(val) == 1;
		}
		fclose(f);
	}
	int fresh = 0;
	if (strncmp(id.camera, "cam_", 4) || !valid_hex(id.camera + 4, 12)) {
		memcpy(id.camera, "cam_", 4);
		if (random_hex(id.camera + 4, 12))
			return -1;
		id.paired = 0;
		fresh = 1;
	}
	if (!valid_hex(id.key, 64)) {
		if (random_hex(id.key, 64))
			return -1;
		id.paired = 0;
		fresh = 1;
	}
	if (fresh && save_id()) {
		ERR("pcl: cannot write %s", p);
		return -1;
	}
	return 0;
}

static void new_key(void)
{
	if (random_hex(id.key, 64))
		return;
	id.paired = 0;
	if (save_id())
		ERR("pcl: cannot write the new key");
}

/* One request on a fresh connection; the answer into ans (NUL-terminated).
 * Returns the HTTP status, or -1. */
static int call(const char *what, const char *body, size_t bodylen, char *ans, size_t anscap, char **abody,
		size_t *alen)
{
	char head[512], ca[192];
	struct tls *t;
	size_t got = 0;
	int n, status;

	path(ca, sizeof(ca), "pcl-ca.pem");
	t = tls_open(host, port, cfg.pcl_pin, ca, TIMEOUT_MS);
	if (!t)
		return -1;
	n = snprintf(head, sizeof(head),
		     "POST " API "%s HTTP/1.1\r\nHost: %s\r\n"
		     "Content-Type: application/json\r\nContent-Length: %zu\r\nConnection: close\r\n"
		     "User-Agent: pcl-buddycamlocal/" BCL_VERSION "\r\n\r\n",
		     what, authority, bodylen);
	if (n <= 0 || n >= (int)sizeof(head) || tls_write(t, head, (size_t)n) || tls_write(t, body, bodylen)) {
		tls_close(t);
		return -1;
	}
	for (;;) {
		long r;
		if (got + 1 >= anscap) {
			ERR("pcl: answer to %s too long", what);
			tls_close(t);
			return -1;
		}
		r = tls_read(t, ans + got, anscap - 1 - got);
		if (r < 0) {
			tls_close(t);
			return -1;
		}
		if (r == 0)
			break;
		got += (size_t)r;
	}
	tls_close(t);
	ans[got] = '\0';
	status = pcl_parse_response(ans, got, abody, alen);
	if (status < 0)
		ERR("pcl: answer to %s is not HTTP", what);
	return status;
}

/* The problem code of an error answer ("camera/..."), "" if none. */
static void problem_code(const char *body, size_t len, char *out, size_t cap, int *new_code)
{
	static jr_token tokens[JR_MAX_TOKENS];
	struct jr r;

	out[0] = '\0';
	*new_code = 0;
	if (jr_parse(&r, tokens, body, len))
		return;
	jr_string(&r, jr_find(&r, "code"), out, cap);
	if (jr_enter(&r, "params") == 0)
		*new_code = jr_true(&r, jr_find(&r, "new_code"));
}

/* The camera's IPv4 address on wlan0 into ip ("" without one). Returns 1
 * with an address, 0 while wlan0 has none yet, -1 if there is no wlan0 (on a
 * test machine): then nothing waits for it. */
static int own_ip(char *ip, size_t cap)
{
	int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0), rc = 0;

	ip[0] = '\0';
	if (s < 0)
		return 0;
	struct ifreq ifr;
	memset(&ifr, 0, sizeof(ifr));
	snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", "wlan0");
	if (ioctl(s, SIOCGIFADDR, &ifr) == 0) {
		inet_ntop(AF_INET, &((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr, ip, (socklen_t)cap);
		rc = 1;
	} else if (errno == ENODEV) {
		rc = -1;
	}
	close(s);
	return rc;
}

static void read_status(struct jw *w)
{
	char line[256];
	FILE *f;
	double up = 0;
	long mem = -1, rssi = 0;
	char ip[INET_ADDRSTRLEN] = "";
	struct timespec now;
	double fps = 0;

	if ((f = fopen("/proc/uptime", "r"))) {
		if (fscanf(f, "%lf", &up) != 1)
			up = 0;
		fclose(f);
	}
	if ((f = fopen("/proc/meminfo", "r"))) {
		while (fgets(line, sizeof(line), f))
			if (sscanf(line, "MemAvailable: %ld kB", &mem) == 1)
				break;
		fclose(f);
	}
	if ((f = fopen("/proc/net/wireless", "r"))) {
		static int said_wireless;
		while (fgets(line, sizeof(line), f)) {
			char *p = strstr(line, "wlan0:");
			double link, level;
			if (p && sscanf(p + 6, " %*s %lf %lf", &link, &level) == 2)
				rssi = wifi_dbm(level);
			if (p && !said_wireless) {
				/* once, to learn how this driver reports the signal */
				line[strcspn(line, "\n")] = '\0';
				LOG("wifi: /proc/net/wireless: %s", p);
				said_wireless = 1;
			}
		}
		fclose(f);
	}
	own_ip(ip, sizeof(ip));
	clock_gettime(CLOCK_MONOTONIC, &now);
	unsigned long long frames = camera_frames();
	double dt = (double)(now.tv_sec - last_at.tv_sec) + (double)(now.tv_nsec - last_at.tv_nsec) / 1e9;
	if (last_at.tv_sec && dt > 0.5)
		fps = (double)(frames - last_frames) / dt;
	last_frames = frames;
	last_at = now;

	jw_key(w, "status");
	jw_open(w);
	jw_str(w, "firmware", BCL_VERSION);
	jw_int(w, "uptime_s", (long long)up);
	jw_num1(w, "fps", fps);
	jw_int(w, "mem_available_kb", mem);
	jw_int(w, "rssi_dbm", rssi);
	jw_str(w, "ip", ip);
	jw_int(w, "pictures", (long long)server_pictures());
	jw_int(w, "width", cfg.width);
	jw_int(w, "height", cfg.height);
	jw_str(w, "settings_error", settings_error);
	jw_close(w);
}

/* New settings from the page: remote.conf, then camd starts again with them. */
static void apply(const struct jr *answer, int rev)
{
	char text[2048], refused[200];

	if (pcl_settings_text(answer, rev, &card, remote_password, text, sizeof(text), refused, sizeof(refused))) {
		ERR("pcl: settings %d too long, not taken", rev);
		return;
	}
	if (write_file("remote.conf", text)) {
		ERR("pcl: cannot write remote.conf");
		return;
	}
	memset(text, 0, sizeof(text)); /* may hold the picture password */
	LOG("pcl: settings %d from Connect Local saved%s%s; restarting camd", rev, refused[0] ? ", refused: " : "",
	    refused);
	atomic_store(&exit_code, PCL_EXIT_RESTART);
}

/* The last LOG_TAIL bytes of a log, from the start of a line. */
static size_t tail(const char *name, char *out, size_t cap)
{
	char p[192];
	FILE *f;
	long size;
	size_t n;

	path(p, sizeof(p), name);
	if (!(f = fopen(p, "r")))
		return 0;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	if (size > (long)cap)
		fseek(f, size - (long)cap, SEEK_SET);
	else
		rewind(f);
	n = fread(out, 1, cap, f);
	fclose(f);
	if (size > (long)cap) {
		char *nl = memchr(out, '\n', n);
		if (nl) {
			size_t skip = (size_t)(nl + 1 - out);
			memmove(out, nl + 1, n - skip);
			n -= skip;
		}
	}
	/* control characters out, so escaping at most doubles the size */
	for (size_t i = 0; i < n; i++)
		if (((unsigned char)out[i] < 0x20 && out[i] != '\n' && out[i] != '\t') || out[i] == 0x7f)
			out[i] = '?';
	return n;
}

static void upload_log(const char *request, char *ans, size_t anscap)
{
	char *boot = malloc(LOG_TAIL), *camd = malloc(LOG_TAIL), *body = NULL;
	size_t nb, nc, cap = 2 * 2 * LOG_TAIL + 1024, alen;
	char *abody;
	struct jw w;
	int status;

	if (!boot || !camd || !(body = malloc(cap)))
		goto out;
	nb = tail("logs/boot.log", boot, LOG_TAIL);
	nc = tail("logs/camd.log", camd, LOG_TAIL);
	jw_init(&w, body, cap);
	jw_open(&w);
	jw_str(&w, "camera", id.camera);
	jw_str(&w, "key", id.key);
	jw_str(&w, "request", request);
	jw_strn(&w, "boot", boot, nb);
	jw_strn(&w, "camd", camd, nc);
	jw_close(&w);
	if (!jw_ok(&w))
		goto out;
	status = call("log", body, w.len, ans, anscap, &abody, &alen);
	if (status == 204 || status == 200)
		LOG("pcl: logs sent");
	else
		ERR("pcl: logs not taken (%d)", status);
out:
	free(boot);
	free(camd);
	free(body);
}

/* ------------------------------------------------------------ updates */

static int trial;               /* this camd runs on trial after an update */
static struct timespec trial_from;
static char failed_ver[24], failed_why[128]; /* a rolled-back update to report */
static char refused_sha[65];    /* an offer already refused: not again */

static void read_update_state(void)
{
	char p[192], line[200];
	FILE *f;

	path(p, sizeof(p), "update/TRIAL");
	if ((f = fopen(p, "r"))) {
		char ver[24] = "";
		if (fgets(line, sizeof(line), f) && sscanf(line, "%23s", ver) == 1 && !strcmp(ver, BCL_VERSION)) {
			trial = 1;
			clock_gettime(CLOCK_MONOTONIC, &trial_from);
			LOG("pcl: update to %s on trial: it must reach Connect Local within %d s", ver, UPDATE_TRIAL_S);
		}
		fclose(f);
	}
	path(p, sizeof(p), "update/FAILED");
	if ((f = fopen(p, "r"))) {
		if (fgets(line, sizeof(line), f)) {
			line[strcspn(line, "\n")] = '\0';
			char *sp = strchr(line, ' ');
			if (sp) {
				*sp = '\0';
				snprintf(failed_ver, sizeof(failed_ver), "%.23s", line);
				snprintf(failed_why, sizeof(failed_why), "%.127s", sp + 1);
			}
		}
		fclose(f);
	}
}

static int report_update(const char *version, int ok, const char *why, char *ans, size_t anscap)
{
	char body[512], *abody;
	size_t alen;
	struct jw w;
	int status;

	jw_init(&w, body, sizeof(body));
	jw_open(&w);
	jw_str(&w, "camera", id.camera);
	jw_str(&w, "key", id.key);
	jw_str(&w, "version", version);
	jw_key(&w, "ok");
	if (w.len + 6 < w.cap) { /* a bare true/false */
		strcpy(w.buf + w.len, ok ? "true" : "false");
		w.len += ok ? 4 : 5;
	}
	if (why && why[0])
		jw_str(&w, "reason", why);
	jw_close(&w);
	status = jw_ok(&w) ? call("update/result", body, w.len, ans, anscap, &abody, &alen) : -1;
	memset(body, 0, sizeof(body));
	return status == 200 ? 0 : -1;
}

/* After a 200 from Connect Local: confirm a trial, report a rollback. */
static void settle_update(char *ans, size_t anscap)
{
	char p[192];

	if (trial && report_update(BCL_VERSION, 1, NULL, ans, anscap) == 0) {
		path(p, sizeof(p), "update/TRIAL");
		unlink(p);
		trial = 0;
		LOG("pcl: update to %s confirmed", BCL_VERSION);
	}
	if (failed_ver[0] && report_update(failed_ver, 0, failed_why, ans, anscap) == 0) {
		path(p, sizeof(p), "update/FAILED");
		unlink(p);
		failed_ver[0] = '\0';
	}
}

/* The new camd had its time and did not reach Connect Local: give up. */
static int trial_over(void)
{
	struct timespec now;

	if (!trial)
		return 0;
	clock_gettime(CLOCK_MONOTONIC, &now);
	if (now.tv_sec - trial_from.tv_sec <= UPDATE_TRIAL_S)
		return 0;
	ERR("pcl: the update did not reach Connect Local within %d s; back to the old version", UPDATE_TRIAL_S);
	atomic_store(&exit_code, UPDATE_TRIAL_EXIT);
	return 1;
}

struct offer {
	char version[24], sha256[65], signature[200];
	long long size;
};

static int keep_file(const char *name, const unsigned char *data, size_t n, void *arg)
{
	char rel[64];

	(void)arg;
	snprintf(rel, sizeof(rel), "update/%s", name);
	return write_bytes(rel, data, n);
}

/* Fetch, check and stage an offered update; on success camd exits for the
 * boot script to swap the files in. */
static void take_update(const struct offer *o)
{
	char pub[192], sum[65], body[512], *abody;
	const char *why = NULL;
	unsigned char *pkg = NULL;
	char *ans = NULL;
	size_t alen;
	long long got = 0;

	if (!strcmp(refused_sha, o->sha256))
		return;
	snprintf(refused_sha, sizeof(refused_sha), "%s", o->sha256); /* unless it works out */
	LOG("pcl: update to %s offered (%lld bytes)", o->version, o->size);

	if (update_newer(o->version, BCL_VERSION) != 1) {
		why = "not newer than the running version";
		goto refuse;
	}
	if (o->size < 1 || o->size > UPDATE_MAX) {
		why = "the package size is out of range";
		goto refuse;
	}
	path(pub, sizeof(pub), "update.pub");
	if (update_verify(pub, o->version, (long)o->size, o->sha256, o->signature, &why))
		goto refuse;

	pkg = malloc((size_t)o->size);
	ans = malloc(ANSWER_MAX + (64 << 10));
	if (!pkg || !ans) {
		why = "not enough memory";
		goto refuse;
	}
	while (got < o->size) {
		struct jw w;
		int status;

		jw_init(&w, body, sizeof(body));
		jw_open(&w);
		jw_str(&w, "camera", id.camera);
		jw_str(&w, "key", id.key);
		jw_str(&w, "sha256", o->sha256);
		jw_int(&w, "offset", got);
		jw_close(&w);
		status = jw_ok(&w) ? call("update/chunk", body, w.len, ans, ANSWER_MAX + (64 << 10), &abody, &alen) : -1;
		memset(body, 0, sizeof(body));
		if (status != 200 || alen == 0 || (long long)alen > o->size - got) {
			why = "the download broke off";
			goto refuse;
		}
		memcpy(pkg + got, abody, alen);
		got += (long long)alen;
	}
	update_sha256(pkg, (size_t)o->size, sum);
	if (strcmp(sum, o->sha256)) {
		why = "the package does not match its SHA-256";
		goto refuse;
	}
	{
		char p[192];
		path(p, sizeof(p), "update");
		mkdir(p, 0700);
	}
	if (update_walk(pkg, (size_t)o->size, o->version, keep_file, NULL, &why))
		goto refuse;
	if (write_file("update/READY", o->version)) {
		why = "the card could not be written";
		goto refuse;
	}
	refused_sha[0] = '\0';
	LOG("pcl: update to %s checked and on the card; restarting to apply it", o->version);
	free(pkg);
	free(ans);
	atomic_store(&exit_code, UPDATE_EXIT);
	return;
refuse:
	ERR("pcl: update to %s refused: %s", o->version, why);
	{
		char small[4096];
		report_update(o->version, 0, why, ans ? ans : small, ans ? ANSWER_MAX + (64 << 10) : sizeof(small));
	}
	free(pkg);
	free(ans);
}

/* hello until paired, then state every 10 s */
static void *loop(void *arg)
{
	static jr_token tokens[JR_MAX_TOKENS];
	char body[1024], *ans = malloc(ANSWER_MAX), *abody, pcode[48], sent_log[48] = "";
	int hello_done = 0, wait = REPORT_EVERY_S, said_waiting = 0, said_refused = 0;
	size_t alen;

	(void)arg;
	if (!ans)
		return NULL;
	while (!atomic_load(&stopping) && !atomic_load(&exit_code)) {
		struct jw w;
		int status, fresh_code;
		char ip[INET_ADDRSTRLEN];

		if (trial_over())
			break;

		/* nothing to try before the network is up */
		if (own_ip(ip, sizeof(ip)) == 0) {
			usleep(1000 * 1000);
			continue;
		}

		jw_init(&w, body, sizeof(body));
		jw_open(&w);
		jw_str(&w, "camera", id.camera);
		jw_str(&w, "key", id.key);
		jw_int(&w, "settings_rev", settings_rev);
		if (!hello_done) {
			if (!code[0])
				new_code();
			if (code[0])
				jw_str(&w, "pair_code", code);
			jw_str(&w, "firmware", BCL_VERSION);
			jw_str(&w, "ip", ip);
		} else {
			read_status(&w);
		}
		jw_close(&w);
		wait = REPORT_EVERY_S;

		status = jw_ok(&w) ? call(hello_done ? "state" : "hello", body, w.len, ans, ANSWER_MAX, &abody, &alen) : -1;
		memset(body, 0, sizeof(body)); /* held the key */
		if (status == 200) {
			struct jr r;
			long long rev;
			char what[16], request[48];

			if (!hello_done) {
				hello_done = 1;
				said_refused = 0;
				if (!id.paired) {
					id.paired = 1;
					if (save_id())
						ERR("pcl: cannot write pcl-id");
					LOG("pcl: paired");
				}
				code[0] = '\0';
				camera_set_overlay(NULL);
				LOG("pcl: connected to Connect Local as %s", id.camera);
				wait = 0; /* status at once, so the page shows it online */
			}
			if (jr_parse(&r, tokens, abody, alen)) {
				ERR("pcl: answer is not JSON");
			} else {
				if (jr_long(&r, jr_find(&r, "settings_rev"), &rev) == 0 && rev != settings_rev && rev >= 0 &&
				    rev < 1000000000)
					apply(&r, (int)rev);
				/* read everything before the log upload reuses the buffer */
				int want_log = jr_string(&r, jr_find(&r, "log"), request, sizeof(request)) == 0 &&
					       strcmp(request, sent_log);
				if (!atomic_load(&exit_code) && jr_string(&r, jr_find(&r, "restart"), what, sizeof(what)) == 0) {
					if (!strcmp(what, "camera")) {
						LOG("pcl: restart of the camera asked for");
						atomic_store(&exit_code, PCL_EXIT_REBOOT);
					} else if (!strcmp(what, "camd")) {
						LOG("pcl: restart of camd asked for");
						atomic_store(&exit_code, PCL_EXIT_RESTART);
					}
				}
				struct offer up = { "", "", "", 0 };
				struct jr u = r;
				int has_update = jr_enter(&u, "update") == 0 &&
						 jr_string(&u, jr_find(&u, "version"), up.version, sizeof(up.version)) == 0 &&
						 jr_string(&u, jr_find(&u, "sha256"), up.sha256, sizeof(up.sha256)) == 0 &&
						 jr_string(&u, jr_find(&u, "signature"), up.signature, sizeof(up.signature)) == 0 &&
						 jr_long(&u, jr_find(&u, "size"), &up.size) == 0;
				if (want_log) {
					upload_log(request, ans, ANSWER_MAX);
					snprintf(sent_log, sizeof(sent_log), "%s", request);
				}
				if (hello_done && (trial || failed_ver[0]))
					settle_update(ans, ANSWER_MAX);
				if (has_update && !trial && !atomic_load(&exit_code))
					take_update(&up);
			}
		} else if (status == 403) {
			problem_code(abody, alen, pcode, sizeof(pcode), &fresh_code);
			if (!strcmp(pcode, "camera/PAIRING_REQUIRED")) {
				if (id.paired) {
					LOG("pcl: not paired any more; new key, pairing code in the picture");
					new_key();
					new_code();
				} else if (fresh_code) {
					new_code();
				}
				camera_set_overlay(code);
				if (!said_waiting) {
					LOG("pcl: waiting to be paired: the code is in the picture (/still)");
					said_waiting = 1;
				}
				hello_done = 0;
			} else if (!strcmp(pcode, "camera/KEY_REFUSED")) {
				if (!said_refused)
					ERR("pcl: paired with another key; unpair the camera on the page");
				said_refused = 1;
				hello_done = 0;
				wait = 60;
			} else {
				ERR("pcl: refused (403 %s)", pcode);
				wait = 60;
			}
		} else if (status == 401 || status == 404) {
			/* the module is missing, or its device routes are not approved as public */
			ERR("pcl: %d from Connect Local: is BuddyCam Local 0.2.1 or later installed, with its public routes approved?",
			    status);
			wait = 60;
		} else if (status > 0) {
			problem_code(abody, alen, pcode, sizeof(pcode), &fresh_code);
			ERR("pcl: answer %d %s", status, pcode);
			wait = 30;
		} else {
			wait = 30;
		}
		for (int i = 0; i < wait * 5 && !atomic_load(&stopping) && !atomic_load(&exit_code) && !trial_over(); i++)
			usleep(200 * 1000);
	}
	free(ans);
	return NULL;
}

int pcl_start(void)
{
	pthread_attr_t attr;

	if (!cfg.pcl_url[0])
		return 0;
	if (cfg.pcl_token[0])
		LOG("pcl: pcl_token is not used any more (the pairing is enough); you can remove it and revoke the token");
	if (pcl_split_url(cfg.pcl_url, host, sizeof(host), port, sizeof(port))) {
		ERR("pcl: pcl_url not usable");
		return -1;
	}
	{
		const char *a = cfg.pcl_url + 8;
		size_t n = strcspn(a, "/");
		if (n >= sizeof(authority))
			return -1;
		memcpy(authority, a, n);
		authority[n] = '\0';
	}
	if (!cfg.pcl_pin[0]) {
		char ca[192];
		path(ca, sizeof(ca), "pcl-ca.pem");
		if (access(ca, R_OK)) {
			ERR("pcl: neither pcl_pin in camera.conf nor buddycam/pcl-ca.pem on the card: "
			    "the camera trusts no server and does not report");
			return -1;
		}
	}
	if (load_id())
		return -1;
	read_update_state();
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, 256 * 1024);
	if (pthread_create(&thread, &attr, loop, NULL)) {
		pthread_attr_destroy(&attr);
		ERR("pcl: no thread");
		return -1;
	}
	pthread_attr_destroy(&attr);
	running = 1;
	LOG("pcl: reporting to %s as %s (%s)", authority, id.camera, cfg.pcl_pin[0] ? "pinned certificate" : "pcl-ca.pem");
	return 0;
}

void pcl_stop(void)
{
	if (!running)
		return;
	atomic_store(&stopping, true);
	pthread_join(thread, NULL);
	running = 0;
}
#endif
