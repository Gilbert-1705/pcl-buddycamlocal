/* Host tests for the parts of camd that need no camera. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "http.h"
#include "picture.h"

const char *log_clock(void) { return "00:00:00"; }

static int failures, checks;

#define CHECK(cond)                                                              \
	do {                                                                     \
		checks++;                                                        \
		if (!(cond)) {                                                   \
			failures++;                                              \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		}                                                                \
	} while (0)

static int line(struct config *c, const char *text)
{
	char buf[256];
	const char *why;

	snprintf(buf, sizeof(buf), "%s", text);
	return config_line(c, buf, &why);
}

static void test_config(void)
{
	struct config c;

	config_defaults(&c);
	CHECK(c.still_port == 80 && c.still_quality == 80 && c.width == 1920);
	CHECK(config_check(&c) != NULL); /* no password yet */

	CHECK(line(&c, "") == 1);
	CHECK(line(&c, "   # comment") == 1);
	CHECK(line(&c, "wifi_psk=\"whatever it is\"") == 1); /* boot script's */
	CHECK(line(&c, "hostname=cam-1") == 1);

	CHECK(line(&c, "still_quality=90") == 0 && c.still_quality == 90);
	CHECK(line(&c, "still_quality = \"70\"") == 0 && c.still_quality == 70);
	CHECK(line(&c, "still_quality=100") == -1 && c.still_quality == 70);
	CHECK(line(&c, "still_quality=7x") == -1);
	CHECK(line(&c, "still_quality=") == -1);
	CHECK(line(&c, "still_port=99999") == -1);
	CHECK(line(&c, "still_port=0") == 0 && c.still_port == 0);
	CHECK(line(&c, "unknown=1") == -1);
	CHECK(line(&c, "no equals sign") == -1);

	CHECK(line(&c, "still_password=short") == -1 && !c.still_password[0]);
	CHECK(line(&c, "still_password=\"correct horse battery\"") == 0);
	CHECK(!strcmp(c.still_password, "correct horse battery"));
	CHECK(line(&c, "still_password=bad\x01value-long-enough") == -1);
	CHECK(!strcmp(c.still_password, "correct horse battery"));

	CHECK(line(&c, "still_user=timelapse") == 0 && !strcmp(c.still_user, "timelapse"));
	CHECK(line(&c, "still_user=a:b") == -1);
	CHECK(line(&c, "still_user=\"a b\"") == -1);

	CHECK(line(&c, "iq_dir=/etc/iqfiles") == 0);
	CHECK(line(&c, "iq_dir=/etc/../tmp") == -1);
	CHECK(line(&c, "iq_dir=relative") == -1);
	CHECK(line(&c, "iq_dir=/etc/$(reboot)") == -1);

	CHECK(line(&c, "width=1280") == 0);
	CHECK(line(&c, "height=720") == 0);
	c.still_port = 80;
	CHECK(config_check(&c) == NULL);
	CHECK(line(&c, "width=1000") == 0);
	CHECK(config_check(&c) != NULL); /* not a multiple of 16 */
}

static void test_http(void)
{
	struct http_request r;
	const char *ok = "GET /still?x=1 HTTP/1.1\r\nHost: cam\r\nauthorization: Basic dGVzdDpwYXNz\r\n\r\n";
	const char *head = "HEAD /still HTTP/1.0\n\n";
	char big[3000];

	CHECK(http_header_end(ok, strlen(ok)) == strlen(ok));
	CHECK(http_header_end("GET / HTTP/1.1\r\n", 16) == 0);
	CHECK(http_parse(ok, strlen(ok), &r) == 0);
	CHECK(r.method == HTTP_GET && !strcmp(r.path, "/still"));
	CHECK(!strcmp(r.authorization, "Basic dGVzdDpwYXNz"));
	CHECK(http_parse(head, strlen(head), &r) == 0 && r.method == HTTP_HEAD && !r.authorization[0]);

	CHECK(http_parse("POST /still HTTP/1.1\r\n\r\n", 24, &r) == 0 && r.method == HTTP_OTHER);
	CHECK(http_parse("GET still HTTP/1.1\r\n\r\n", 22, &r) == -1);
	CHECK(http_parse("GET /still\r\n\r\n", 14, &r) == -1);
	CHECK(http_parse("GET /still FTP/1.0\r\n\r\n", 22, &r) == -1);
	CHECK(http_parse("GET /still HTTP/1.1\r\nbroken header\r\n\r\n", 38, &r) == -1);

	/* overlong path and header line are refused, not truncated */
	memset(big, 'a', sizeof(big));
	memcpy(big, "GET /", 5);
	CHECK(http_parse(big, 200, &r) == -1);
	CHECK(http_parse(big, sizeof(big), &r) == -1);
}

static void test_auth(void)
{
	unsigned char out[64];

	CHECK(base64_decode("dGVzdDpwYXNz", out, sizeof(out)) == 9 && !memcmp(out, "test:pass", 9));
	CHECK(base64_decode("YQ==", out, sizeof(out)) == 1 && out[0] == 'a');
	CHECK(base64_decode("YWI=", out, sizeof(out)) == 2);
	CHECK(base64_decode("YQ=", out, sizeof(out)) == -1);
	CHECK(base64_decode("Y=Q=", out, sizeof(out)) == -1);
	CHECK(base64_decode("****", out, sizeof(out)) == -1);
	CHECK(base64_decode("dGVzdDpwYXNz", out, 4) == -1);

	/* camera:correct horse battery */
	const char *good = "Basic Y2FtZXJhOmNvcnJlY3QgaG9yc2UgYmF0dGVyeQ==";
	CHECK(http_basic_auth_ok(good, "camera", "correct horse battery"));
	CHECK(http_basic_auth_ok("basic Y2FtZXJhOmNvcnJlY3QgaG9yc2UgYmF0dGVyeQ==", "camera", "correct horse battery"));
	CHECK(!http_basic_auth_ok(good, "camera", "correct horse batter"));
	CHECK(!http_basic_auth_ok(good, "camera", "correct horse battery!"));
	CHECK(!http_basic_auth_ok(good, "Camera", "correct horse battery"));
	CHECK(!http_basic_auth_ok("Bearer Y2FtZXJh", "camera", "correct horse battery"));
	CHECK(!http_basic_auth_ok("", "camera", "correct horse battery"));
	CHECK(!http_basic_auth_ok("Basic Og==", "", "")); /* empty password never passes */
}

static atomic_int encodes;
static atomic_int fail_next;

static struct picture *fake_encode(void)
{
	struct picture *p;

	usleep(30 * 1000);
	atomic_fetch_add(&encodes, 1);
	if (atomic_exchange(&fail_next, 0))
		return NULL;
	if ((p = picture_alloc(4)))
		memcpy(p->data, "JPEG", 4);
	return p;
}

static void *asker(void *arg)
{
	struct picture *p = picture_get();

	(void)arg;
	if (p) {
		CHECK(p->len == 4 && !memcmp(p->data, "JPEG", 4));
		picture_put(p);
	}
	return (void *)(intptr_t)(p != NULL);
}

static void test_picture(void)
{
	pthread_t t[8];
	struct picture *a, *b;
	int got = 0;

	picture_setup(fake_encode, 150);

	/* eight at once: one or two encodes, everyone gets a picture */
	for (int i = 0; i < 8; i++)
		pthread_create(&t[i], NULL, asker, NULL);
	for (int i = 0; i < 8; i++) {
		void *r;
		pthread_join(t[i], &r);
		got += (int)(intptr_t)r;
	}
	CHECK(got == 8);
	CHECK(atomic_load(&encodes) >= 1 && atomic_load(&encodes) <= 2);

	/* within the interval the same picture comes back */
	a = picture_get();
	b = picture_get();
	CHECK(a && a == b);
	picture_put(a);
	picture_put(b);

	/* after the interval a new one is made */
	usleep(200 * 1000);
	atomic_store(&encodes, 0);
	a = picture_get();
	CHECK(a && atomic_load(&encodes) == 1);
	picture_put(a);

	/* a failed encode returns NULL and does not keep the others waiting */
	usleep(200 * 1000);
	atomic_store(&fail_next, 1);
	CHECK(picture_get() == NULL);
	a = picture_get();
	CHECK(a != NULL);
	picture_put(a);

	picture_setup(NULL, 0);
	picture_reset();
}

/* every line of the shipped example must be accepted */
static void test_example(void)
{
	char buf[512];
	struct config c;
	FILE *f = fopen("sdcard/camera.conf.example", "r");

	CHECK(f != NULL);
	if (!f)
		return;
	config_defaults(&c);
	while (fgets(buf, sizeof(buf), f)) {
		const char *why;
		char copy[512];
		snprintf(copy, sizeof(copy), "%s", buf);
		if (config_line(&c, buf, &why) < 0) {
			fprintf(stderr, "example line refused (%s): %s", why, copy);
			CHECK(0);
		}
	}
	fclose(f);
	CHECK(config_check(&c) != NULL); /* the example has no password */
}

/* a line longer than the buffer is skipped whole */
static void test_long_line(void)
{
	char path[] = "/tmp/bcl-test-XXXXXX";
	int fd = mkstemp(path);
	FILE *f = fdopen(fd, "w");
	struct config c;

	fputs("still_quality=55\nstill_password=", f);
	for (int i = 0; i < 700; i++)
		fputc('x', f);
	fputs("still_quality=33\nstill_port=81\n", f);
	fclose(f);
	config_defaults(&c);
	CHECK(config_load(&c, path) == 1);
	CHECK(c.still_quality == 55 && c.still_port == 81 && !c.still_password[0]);
	unlink(path);
}

int main(void)
{
	test_long_line();
	test_config();
	test_example();
	test_http();
	test_auth();
	test_picture();
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
