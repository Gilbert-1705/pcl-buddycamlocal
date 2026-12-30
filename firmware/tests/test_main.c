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
#include "json.h"
#include "overlay.h"
#include "pcl.h"
#include "update.h"
#include "rtsp.h"
#include "video.h"
#include "clock.h"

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

	CHECK(c.rtsp == 0 && line(&c, "rtsp=1") == 0 && c.rtsp == 1);
	c.still_port = 0;
	CHECK(config_check(&c) && strstr(config_check(&c), "rtsp")); /* video needs the password too */
	c.still_port = 80;
	CHECK(line(&c, "rtsp=0") == 0 && line(&c, "rtsp=2") == -1);
	CHECK(line(&c, "rtsp_fps=31") == -1 && line(&c, "rtsp_kbps=100") == -1 && line(&c, "rtsp_port=0") == -1);
	CHECK(line(&c, "still_quality=90") == 0 && c.still_quality == 90);
	CHECK(line(&c, "still_quality = \"70\"") == 0 && c.still_quality == 70);
	CHECK(line(&c, "still_quality=100") == -1 && c.still_quality == 70);
	CHECK(line(&c, "still_quality=7x") == -1);
	CHECK(line(&c, "still_quality=") == -1);
	CHECK(line(&c, "still_port=99999") == -1);
	CHECK(line(&c, "still_port=0") == 0 && c.still_port == 0);
	CHECK(line(&c, "unknown=1") == -1);
	CHECK(line(&c, "no equals sign") == -1);

	/* Connect Local: https only, no path or user, token pcl_ + base62, pin 64 hex. */
	CHECK(line(&c, "pcl_url=\"https://pcl.example:8443\"") == 0 && !strcmp(c.pcl_url, "https://pcl.example:8443"));
	CHECK(line(&c, "pcl_url=https://192.0.2.10/") == 0);
	CHECK(line(&c, "pcl_url=https://[2001:db8::1]:8443") == 0);
	CHECK(line(&c, "pcl_url=http://pcl.example") == -1);
	CHECK(line(&c, "pcl_url=https://user@pcl.example") == -1);
	CHECK(line(&c, "pcl_url=https://pcl.example/api") == -1);
	CHECK(line(&c, "pcl_url=https://pcl.example:0") == -1);
	CHECK(line(&c, "pcl_url=https://pcl.example:123456") == -1);
	CHECK(line(&c, "pcl_url=https://:8443") == -1);
	CHECK(line(&c, "pcl_url=") == 0 && !c.pcl_url[0]);
	CHECK(line(&c, "pcl_token=pcl_EXAMPLEnotAREALtoken_000") == 0);
	CHECK(line(&c, "pcl_token=EXAMPLEnotAREALtoken_00000") == -1);
	CHECK(line(&c, "pcl_token=pcl_EXAMPLE not a token") == -1);
	CHECK(line(&c, "pcl_pin=00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF") == 0);
	CHECK(line(&c, "pcl_pin=00:11") == -1);
	CHECK(line(&c, "pcl_pin=0011223344556677") == -1);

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

static void test_json(void)
{
	char buf[256], small[8], out[64];
	struct jw w;
	struct jr r;
	jr_token tok[JR_MAX_TOKENS];
	long long n;

	jw_init(&w, buf, sizeof(buf));
	jw_open(&w);
	jw_str(&w, "a", "q\"\\\n\x01");
	jw_int(&w, "n", -42);
	jw_key(&w, "o");
	jw_open(&w);
	jw_num1(&w, "f", 29.96);
	jw_close(&w);
	jw_close(&w);
	CHECK(jw_ok(&w));
	CHECK(!strcmp(buf, "{\"a\":\"q\\\"\\\\\\n\\u0001\",\"n\":-42,\"o\":{\"f\":30.0}}"));

	jw_init(&w, small, sizeof(small));
	jw_open(&w);
	jw_str(&w, "long", "value");
	CHECK(!jw_ok(&w) && strlen(small) < sizeof(small));

	CHECK(jr_parse(&r, tok, buf, strlen(buf)) == 0);
	CHECK(jr_string(&r, jr_find(&r, "a"), out, sizeof(out)) == 0 && !strcmp(out, "q\"\\\n\x01"));
	CHECK(jr_long(&r, jr_find(&r, "n"), &n) == 0 && n == -42);
	CHECK(jr_find(&r, "f") < 0); /* not at the top */
	CHECK(jr_enter(&r, "o") == 0 && jr_find(&r, "f") >= 0);

	const char *nested = "{\"x\":{\"a\":[1,{\"b\":2}],\"c\":3},\"settings_rev\":7,\"t\":true}";
	CHECK(jr_parse(&r, tok, nested, strlen(nested)) == 0);
	CHECK(jr_long(&r, jr_find(&r, "settings_rev"), &n) == 0 && n == 7);
	CHECK(jr_true(&r, jr_find(&r, "t")));
	CHECK(jr_find(&r, "c") < 0 && jr_find(&r, "b") < 0);

	CHECK(jr_parse(&r, tok, "[1,2]", 5) < 0);
	CHECK(jr_parse(&r, tok, "{\"a\":", 5) < 0);
	CHECK(jr_parse(&r, tok, "{\"a\":\"\\u0000\"}", 14) == 0 && jr_string(&r, jr_find(&r, "a"), out, sizeof(out)) < 0);
	CHECK(jr_parse(&r, tok, "{\"a\":\"abcdefgh\"}", 16) == 0 && jr_string(&r, jr_find(&r, "a"), small, sizeof(small)) < 0);
	CHECK(jr_parse(&r, tok, "{\"a\":1.5}", 9) == 0 && jr_long(&r, jr_find(&r, "a"), &n) < 0);
	CHECK(jr_parse(&r, tok, "{\"a\":99999999999999999999}", 26) == 0 && jr_long(&r, jr_find(&r, "a"), &n) < 0);
}

static void test_overlay(void)
{
	enum { W = 640, H = 360, S = 704 };
	static uint8_t frame[S * H * 3 / 2];
	uint8_t *uv = frame + S * H;
	int bright = 0, outside = 0;

	memset(frame, 100, sizeof(frame));
	overlay_text(frame, uv, W, H, S, "482913");
	for (int y = 0; y < H; y++)
		for (int x = 0; x < S; x++) {
			if (frame[y * S + x] == 235)
				bright++;
			if ((x >= W || y >= 80) && frame[y * S + x] != 100)
				outside++;
		}
	CHECK(bright > 100);
	CHECK(outside == 0);
	CHECK(frame[8 * S + 8] == 16 && uv[4 * S + 8] == 128);
	CHECK(uv[100 * S + 300] == 100);
	/* too small or nonsense: nothing drawn, nothing broken */
	overlay_text(frame, NULL, 32, 32, 32, "1");
	overlay_text(NULL, NULL, W, H, S, "1");
	overlay_text(frame, NULL, W, H, S, "12345678901234567890");
}

static void test_pcl(void)
{
	char host[64], port[8], buf[512], *body, text[1024], refused[128];
	size_t len;
	struct config card;
	struct jr r;
	jr_token tok[JR_MAX_TOKENS];

	CHECK(pcl_split_url("https://pcl.example:8443", host, sizeof(host), port, sizeof(port)) == 0 &&
	      !strcmp(host, "pcl.example") && !strcmp(port, "8443"));
	CHECK(pcl_split_url("https://192.0.2.1/", host, sizeof(host), port, sizeof(port)) == 0 && !strcmp(port, "443"));
	CHECK(pcl_split_url("https://[2001:db8::1]:9", host, sizeof(host), port, sizeof(port)) == 0 &&
	      !strcmp(host, "2001:db8::1") && !strcmp(port, "9"));
	CHECK(pcl_split_url("https://pcl.example/x", host, sizeof(host), port, sizeof(port)) < 0);
	CHECK(pcl_split_url("http://pcl.example", host, sizeof(host), port, sizeof(port)) < 0);

	snprintf(buf, sizeof(buf), "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 9\r\n\r\n{\"a\":12}xx");
	CHECK(pcl_parse_response(buf, strlen(buf), &body, &len) == 200 && len == 9 && !strcmp(body, "{\"a\":12}x"));
	snprintf(buf, sizeof(buf), "HTTP/1.1 403 Forbidden\r\ntransfer-encoding: chunked\r\n\r\n4\r\n{\"a\"\r\n3\r\n:1}\r\n0\r\n\r\n");
	CHECK(pcl_parse_response(buf, strlen(buf), &body, &len) == 403 && !strcmp(body, "{\"a\":1}"));
	snprintf(buf, sizeof(buf), "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nff\r\nshort");
	CHECK(pcl_parse_response(buf, strlen(buf), &body, &len) < 0);
	snprintf(buf, sizeof(buf), "HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\nshort");
	CHECK(pcl_parse_response(buf, strlen(buf), &body, &len) < 0);
	snprintf(buf, sizeof(buf), "SSH-2.0\r\n\r\n");
	CHECK(pcl_parse_response(buf, strlen(buf), &body, &len) < 0);

	CHECK(pcl_remote_key("still_quality") && pcl_remote_key("still_password"));
	CHECK(!pcl_remote_key("wifi_psk") && !pcl_remote_key("pcl_url") && !pcl_remote_key("still_port"));

	config_defaults(&card);
	snprintf(card.still_password, sizeof(card.still_password), "%s", "card password 1");
	const char *ans = "{\"settings_rev\":5,\"settings\":{\"still_quality\":85,\"flip\":2,\"still_user\":\"cam\","
			  "\"wifi_psk\":\"x\",\"led\":7,\"width\":1280,\"height\":720,\"still_password\":\"new password 12\"}}";
	CHECK(jr_parse(&r, tok, ans, strlen(ans)) == 0);
	CHECK(pcl_settings_text(&r, 5, &card, "", text, sizeof(text), refused, sizeof(refused)) == 0);
	CHECK(strstr(text, "settings_rev=5\n") && strstr(text, "still_quality=85\n") && strstr(text, "flip=2\n"));
	CHECK(strstr(text, "still_user=\"cam\"\n") && strstr(text, "still_password=\"new password 12\"\n"));
	CHECK(!strstr(text, "wifi_psk=") && !strstr(text, "\nled="));
	CHECK(!strcmp(refused, "wifi_psk,led") && strstr(text, "refused=wifi_psk,led\n"));

	/* no password in the answer: the one from the page stays */
	ans = "{\"settings_rev\":6,\"settings\":{\"still_quality\":70}}";
	CHECK(jr_parse(&r, tok, ans, strlen(ans)) == 0);
	CHECK(pcl_settings_text(&r, 6, &card, "new password 12", text, sizeof(text), refused, sizeof(refused)) == 0);
	CHECK(strstr(text, "still_password=\"new password 12\"\n") && !refused[0]);

	/* no settings at all: back to the card */
	ans = "{\"settings_rev\":7}";
	CHECK(jr_parse(&r, tok, ans, strlen(ans)) == 0);
	CHECK(pcl_settings_text(&r, 7, &card, "", text, sizeof(text), refused, sizeof(refused)) == 0);
	CHECK(!strstr(text, "still_") && strstr(text, "settings_rev=7\n"));

	/* a size the encoder cannot take refuses the lot */
	ans = "{\"settings_rev\":8,\"settings\":{\"width\":1000,\"height\":720}}";
	CHECK(jr_parse(&r, tok, ans, strlen(ans)) == 0);
	CHECK(pcl_settings_text(&r, 8, &card, "", text, sizeof(text), refused, sizeof(refused)) == 0);
	CHECK(!strstr(text, "width=") && strstr(text, "refused=width,height"));

	/* a value with a line break cannot sneak a key into remote.conf */
	ans = "{\"settings_rev\":9,\"settings\":{\"still_user\":\"a\\nled=0\"}}";
	CHECK(jr_parse(&r, tok, ans, strlen(ans)) == 0);
	CHECK(pcl_settings_text(&r, 9, &card, "", text, sizeof(text), refused, sizeof(refused)) == 0);
	CHECK(!strstr(text, "\nled=") && !strcmp(refused, "still_user"));
}

static int count_files(const char *name, const unsigned char *data, size_t n, void *arg)
{
	(void)name; (void)data; (void)n;
	(*(int *)arg)++;
	return 0;
}

static void test_update(void)
{
	const char *why = NULL;
	char msg[200];
	int files = 0;

	CHECK(update_newer("0.3.0", "0.2.2") == 1);
	CHECK(update_newer("0.10.0", "0.9.9") == 1);
	CHECK(update_newer("1.0.0", "0.99.99") == 1);
	CHECK(update_newer("0.2.2", "0.2.2") == 0);
	CHECK(update_newer("0.2.1", "0.2.2") == 0);
	CHECK(update_newer("0.3", "0.2.2") == -1);
	CHECK(update_newer("0.3.0-rc1", "0.2.2") == -1);
	CHECK(update_newer("12345.0.0", "0.2.2") == -1);
	CHECK(update_newer("", "0.2.2") == -1);

	static const unsigned char good[] = "camd 8\n\x7f" "ELF\x01\x01zz" "lp_app.sh 14\n#!/bin/sh\necho" "VERSION 6\n0.3.0\n";
	CHECK(update_walk(good, sizeof(good) - 1, "0.3.0", count_files, &files, &why) == 0 && files == 3);
	CHECK(update_walk(good, sizeof(good) - 1, "0.3.1", NULL, NULL, &why) == -1); /* VERSION differs */

	static const unsigned char nocamd[] = "VERSION 6\n0.3.0\n";
	CHECK(update_walk(nocamd, sizeof(nocamd) - 1, "0.3.0", NULL, NULL, &why) == -1);
	static const unsigned char foreign[] = "camd 6\n\x7f" "ELF\x01\x01" "camera.conf 3\nx=1";
	CHECK(update_walk(foreign, sizeof(foreign) - 1, "0.3.0", NULL, NULL, &why) == -1);
	static const unsigned char path[] = "camd 6\n\x7f" "ELF\x01\x01" "../camd 6\n\x7f" "ELF\x01\x01";
	CHECK(update_walk(path, sizeof(path) - 1, "0.3.0", NULL, NULL, &why) == -1);
	static const unsigned char twice[] = "camd 6\n\x7f" "ELF\x01\x01" "camd 6\n\x7f" "ELF\x01\x01";
	CHECK(update_walk(twice, sizeof(twice) - 1, "0.3.0", NULL, NULL, &why) == -1);
	static const unsigned char notelf[] = "camd 6\n#!/bin/";
	CHECK(update_walk(notelf, sizeof(notelf) - 1, "0.3.0", NULL, NULL, &why) == -1);
	static const unsigned char notsh[] = "camd 6\n\x7f" "ELF\x01\x01" "lp_app.sh 5\necho\n";
	CHECK(update_walk(notsh, sizeof(notsh) - 1, "0.3.0", NULL, NULL, &why) == -1);
	static const unsigned char toolong[] = "camd 999\n\x7f" "ELF\x01\x01";
	CHECK(update_walk(toolong, sizeof(toolong) - 1, "0.3.0", NULL, NULL, &why) == -1);
	static const unsigned char negative[] = "camd -1\n";
	CHECK(update_walk(negative, sizeof(negative) - 1, "0.3.0", NULL, NULL, &why) == -1);
	static const unsigned char noheader[] = "camd";
	CHECK(update_walk(noheader, sizeof(noheader) - 1, "0.3.0", NULL, NULL, &why) == -1);

	CHECK(update_message(msg, sizeof(msg), "0.3.0", 12, "ab") > 0 &&
	      !strcmp(msg, "pcl-buddycamlocal update v1\nversion=0.3.0\nsize=12\nsha256=ab\n"));
}

static void test_clock(void)
{
	uint8_t req[48], ans[48];
	const uint64_t origin = 0x0123456789abcdefULL;
	const char *why = "";
	int64_t t = 0;
	struct config c;
	char line[300];

	sntp_request(req, origin);
	CHECK(req[0] == 0x23 && req[40] == 0x01 && req[47] == 0xef);

	/* 2026-12-20 08:00:00 UTC = 1797753600 + 2208988800 since 1900 */
	const uint64_t secs = 1797753600ULL + 2208988800ULL;
	memset(ans, 0, sizeof(ans));
	ans[0] = 0x24; /* version 4, server */
	ans[1] = 2;
	memcpy(ans + 24, req + 40, 8);
	for (int i = 0; i < 4; i++)
		ans[40 + i] = (uint8_t)(secs >> (24 - 8 * i));
	CHECK(sntp_answer(ans, 48, origin, &t, &why) == 0 && t == 1797753600000LL);
	ans[44] = 0x80; /* half a second */
	CHECK(sntp_answer(ans, 48, origin, &t, &why) == 0 && t == 1797753600500LL);
	ans[44] = 0;
	CHECK(clock_offset(1000, 6050, 1100) == 5000); /* sent at 1000, back at 1100, server 6050 */
	CHECK(clock_offset(10000, 9050, 10100) == -1000);
	CHECK(sntp_answer(ans, 47, origin, &t, &why) == -1);
	CHECK(sntp_answer(ans, 48, origin + 1, &t, &why) == -1); /* not our request */
	ans[1] = 0;
	CHECK(sntp_answer(ans, 48, origin, &t, &why) == -1); /* kiss of death / unsynchronised */
	ans[1] = 2;
	ans[0] = 0xe4; /* leap 3: not synchronised */
	CHECK(sntp_answer(ans, 48, origin, &t, &why) == -1);
	ans[0] = 0x23; /* client mode */
	CHECK(sntp_answer(ans, 48, origin, &t, &why) == -1);
	ans[0] = 0x24;
	memset(ans + 40, 0, 8); /* 1900 */
	CHECK(sntp_answer(ans, 48, origin, &t, &why) == -1);

	CHECK(wifi_dbm(43) == -57);
	CHECK(wifi_dbm(-61) == -61);
	CHECK(wifi_dbm(0) == 0);
	CHECK(wifi_dbm(180) == 0);

	config_defaults(&c);
	snprintf(line, sizeof(line), "ntp_server=\"pool.ntp.org\"");
	CHECK(config_line(&c, line, &why) == 1 && !strcmp(c.ntp_server, "pool.ntp.org"));
	config_defaults(&c);
	snprintf(line, sizeof(line), "ntp_server=-x");
	CHECK(config_line(&c, line, &why) == 1 && !c.ntp_server[0]);
	snprintf(line, sizeof(line), "ntp_server=a;reboot");
	CHECK(config_line(&c, line, &why) == 1 && !c.ntp_server[0]);
	snprintf(line, sizeof(line), "ntp_server=%0200d", 1);
	CHECK(config_line(&c, line, &why) == 1 && !c.ntp_server[0]);
}

/* ---- video ring and RTSP ---- */

static const uint8_t key_frame[] = { 0, 0, 0, 1, 0x67, 0x4d, 0x00, 0x28, 0xaa, 0, 0, 0, 1, 0x68, 0xee, 0x3c,
				     0, 0, 1, 0x65, 1, 2, 3 };
static const uint8_t p_frame[] = { 0, 0, 0, 1, 0x41, 9, 8 };

static void test_video(void)
{
	struct video_viewer a, b, more;
	struct video_frame *f;
	uint8_t s[VIDEO_PARAM_MAX], p[VIDEO_PARAM_MAX];
	size_t sl, pl, pos = 0, n;
	const uint8_t *nal;

	nal = video_nal(key_frame, sizeof(key_frame), &pos, &n);
	CHECK(nal && n == 5 && nal[0] == 0x67);
	nal = video_nal(key_frame, sizeof(key_frame), &pos, &n);
	CHECK(nal && n == 3 && nal[0] == 0x68);
	nal = video_nal(key_frame, sizeof(key_frame), &pos, &n);
	CHECK(nal && n == 4 && nal[0] == 0x65);
	CHECK(!video_nal(key_frame, sizeof(key_frame), &pos, &n));
	pos = 0;
	CHECK(!video_nal(key_frame, 3, &pos, &n));

	CHECK(!video_wanted());
	CHECK(video_params(s, &sl, p, &pl, 10) == -1);
	CHECK(video_join(&a) == 0 && video_wanted() && video_take_key_request() && !video_take_key_request());
	CHECK(video_next(&a, 10) == NULL);
	video_publish(p_frame, sizeof(p_frame), 1); /* no key frame yet: not for a */
	CHECK(video_next(&a, 10) == NULL);
	video_publish(key_frame, sizeof(key_frame), 2);
	video_publish(p_frame, sizeof(p_frame), 3);
	CHECK(video_params(s, &sl, p, &pl, 10) == 0 && sl == 5 && pl == 3 && s[0] == 0x67 && p[0] == 0x68);
	CHECK((f = video_next(&a, 10)) && f->key && f->taken_us == 2);
	video_put(f);
	CHECK((f = video_next(&a, 10)) && !f->key && f->taken_us == 3);
	video_put(f);

	CHECK(video_join(&b) == 0 && video_join(&more) == -1 && video_viewers() == 2);
	video_take_key_request();
	/* a slow viewer: more frames than the ring holds, then a key frame */
	for (int i = 0; i < 100; i++)
		video_publish(p_frame, sizeof(p_frame), 10);
	CHECK(video_next(&a, 10) == NULL && video_take_key_request());
	video_publish(key_frame, sizeof(key_frame), 11);
	CHECK((f = video_next(&a, 10)) && f->key && f->taken_us == 11);
	/* held by a viewer while the ring moves on */
	uint8_t *big = calloc(1, 200 * 1024);
	for (int i = 0; i < 8; i++)
		video_publish(big, 200 * 1024, 12);
	CHECK(f->taken_us == 11 && f->data[4] == 0x67);
	video_put(f);
	video_take_key_request();
	video_publish(big, 0, 13); /* empty: refused, asks for a key frame */
	CHECK(video_take_key_request());
	free(big);
	video_leave(&a);
	video_leave(&b);
	CHECK(video_viewers() == 0 && video_wanted()); /* a few seconds longer */
}

static int parse_rtsp(struct rtsp_request *r, const char *s) { return rtsp_parse(s, strlen(s), r); }

struct packets { int n, marks, ok; size_t payload; uint8_t joined[8000]; };

static int collect(void *ctx, const uint8_t *h, size_t hl, const uint8_t *b, size_t bl)
{
	struct packets *p = ctx;

	p->ok = p->ok && h[0] == '$' && ((size_t)h[2] << 8 | h[3]) == hl - 4 + bl && bl <= RTP_PAYLOAD_MAX;
	p->marks += h[5] >> 7;
	memcpy(p->joined + p->payload, b, bl);
	p->payload += bl;
	p->n++;
	return 0;
}

static void test_rtsp(void)
{
	struct rtsp_request r;
	char big[RTSP_MAX_REQUEST + 100], out[16];
	struct rtp_state st = { .channel = 2, .seq = 65535 };
	struct packets p = { .ok = 1 };
	uint8_t nal[3000];

	CHECK(pcl_remote_key("rtsp") && pcl_remote_key("rtsp_kbps") && !pcl_remote_key("rtsp_port"));
	CHECK(parse_rtsp(&r, "DESCRIBE rtsp://cam:554/video RTSP/1.0\r\nCSeq: 7\r\n\r\n") == 0);
	CHECK(r.method == RTSP_DESCRIBE && r.cseq == 7 && !strcmp(r.path, "/video"));
	CHECK(parse_rtsp(&r, "OPTIONS * RTSP/1.0\r\nCSeq: 1\r\n\r\n") == 0 && r.method == RTSP_OPTIONS);
	CHECK(parse_rtsp(&r, "OPTIONS rtsp://cam RTSP/1.0\r\nCSeq: 1\r\n\r\n") == 0 && !strcmp(r.path, "/"));
	CHECK(parse_rtsp(&r, "PAUSE rtsp://c/video RTSP/1.0\r\nCSeq: 1\r\n\r\n") == 0 && r.method == RTSP_OTHER);
	CHECK(parse_rtsp(&r, "GET / HTTP/1.1\r\n\r\n") == -1);
	CHECK(parse_rtsp(&r, "PLAY rtsp://c/video RTSP/1.0\r\n\r\n") == -1); /* no CSeq */
	CHECK(parse_rtsp(&r, "PLAY rtsp://c/video RTSP/1.0\r\nCSeq: 1x\r\n\r\n") == -1);
	CHECK(parse_rtsp(&r, "PLAY rtsp://c/video RTSP/1.0\r\nCSeq: 99999999999\r\n\r\n") == -1);
	CHECK(parse_rtsp(&r, "PLAY rtsp://c/video RTSP/1.0\r\nCSeq: 1\r\nContent-Length: -5\r\n\r\n") == -1);
	CHECK(parse_rtsp(&r, "PLAY rtsp://c/video RTSP/1.0\r\nCSeq: 1\r\nContent-Length: 99999\r\n\r\n") == -1);
	CHECK(parse_rtsp(&r, "PLAY rtsp://c/vi\x01""deo RTSP/1.0\r\nCSeq: 1\r\n\r\n") == -1);
	CHECK(parse_rtsp(&r, "PLAY ftp://c/video RTSP/1.0\r\nCSeq: 1\r\n\r\n") == -1);
	CHECK(parse_rtsp(&r, "PLAY\r\n\r\n") == -1 && parse_rtsp(&r, "\r\n\r\n") == -1);
	snprintf(big, sizeof(big), "PLAY rtsp://c/%0100d RTSP/1.0\r\nCSeq: 1\r\n\r\n", 1);
	CHECK(parse_rtsp(&r, big) == -1);
	snprintf(big, sizeof(big), "PLAY rtsp://c/video RTSP/1.0\r\nCSeq: 1\r\nAuthorization: %0600d\r\n\r\n", 1);
	CHECK(parse_rtsp(&r, big) == -1);

	/* the answer worked out with md5sum: camera:camera:test-password-123,
	 * DESCRIBE:rtsp://cam/video */
	const char *nonce = "00112233445566778899aabbccddeeff";
	snprintf(big, sizeof(big), "DESCRIBE rtsp://cam/video RTSP/1.0\r\nCSeq: 1\r\nAuthorization: Digest "
		 "username=\"camera\", realm=\"camera\", nonce=\"%s\", uri=\"rtsp://cam/video\", response=\"%s\"\r\n\r\n",
		 nonce, "d3710315eb2ac03869edf196f7a82b0f");
	CHECK(parse_rtsp(&r, big) == 0);
	CHECK(rtsp_digest_ok(&r, nonce, "camera", "test-password-123"));
	CHECK(!rtsp_digest_ok(&r, nonce, "camera", "test-password-124"));
	CHECK(!rtsp_digest_ok(&r, nonce, "other", "test-password-123"));
	CHECK(!rtsp_digest_ok(&r, "ff112233445566778899aabbccddeeff", "camera", "test-password-123"));
	CHECK(!rtsp_digest_ok(&r, nonce, "camera", ""));
	snprintf(r.method_name, sizeof(r.method_name), "SETUP"); /* an answer for another method */
	CHECK(!rtsp_digest_ok(&r, nonce, "camera", "test-password-123"));
	static const char *const bad[] = { "Digest ", "Digest username", "Digest username=\"camera", "Digest ,,,=", "Basic x",
					   "Digest response=\"\", nonce=\"\", uri=\"\", username=\"\"" };
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		snprintf(r.authorization, sizeof(r.authorization), "%s", bad[i]);
		CHECK(!rtsp_digest_ok(&r, nonce, "camera", "test-password-123"));
	}

	CHECK(rtsp_interleaved("RTP/AVP/TCP;unicast;interleaved=2-3") == 2);
	CHECK(rtsp_interleaved("RTP/AVP;unicast;client_port=5000-5001, RTP/AVP/TCP;interleaved=0-1") == 0);
	CHECK(rtsp_interleaved("RTP/AVP/TCP;unicast") == 0);
	CHECK(rtsp_interleaved("RTP/AVP;unicast;client_port=5000-5001") == -1);
	CHECK(rtsp_interleaved("RTP/AVP/TCP;interleaved=255-256") == -1 && rtsp_interleaved("") == -1);

	CHECK(base64_encode((const uint8_t *)"fo", 2, out, sizeof(out)) == 4 && !strcmp(out, "Zm8="));
	CHECK(base64_encode((const uint8_t *)"foobar", 6, out, sizeof(out)) == 8 && !strcmp(out, "Zm9vYmFy"));
	CHECK(base64_encode(nal, 13, out, sizeof(out)) == -1);

	for (size_t i = 0; i < sizeof(nal); i++)
		nal[i] = (uint8_t)i;
	nal[0] = 0x65;
	CHECK(rtp_send_nal(&st, nal, sizeof(nal), 1, collect, &p) == 0);
	CHECK(p.n == 3 && p.marks == 1 && p.ok && st.seq == 2); /* seq wraps */
	CHECK(p.payload == sizeof(nal) - 1 && !memcmp(p.joined, nal + 1, p.payload));
	memset(&p, 0, sizeof(p));
	p.ok = 1;
	CHECK(rtp_send_nal(&st, nal, RTP_PAYLOAD_MAX, 0, collect, &p) == 0 && p.n == 1 && !p.marks && p.ok);
}

int main(void)
{
	test_long_line();
	test_config();
	test_example();
	test_http();
	test_auth();
	test_picture();
	test_json();
	test_overlay();
	test_pcl();
	test_update();
	test_clock();
	test_video();
	test_rtsp();
	printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
