#include "rtsp.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <mbedtls/md5.h>

/* Copy one line (without CR/LF) into out. Returns the index of the next line,
 * or 0 if the line does not fit or holds control characters. */
static size_t next_line(const char *buf, size_t pos, size_t len, char *out, size_t cap)
{
	size_t n = 0;

	for (; pos < len && buf[pos] != '\n'; pos++) {
		unsigned char c = (unsigned char)buf[pos];
		if (c == '\r')
			continue;
		if (n + 1 >= cap || (c < 0x20 && c != '\t') || c == 0x7f)
			return 0;
		out[n++] = (char)c;
	}
	out[n] = '\0';
	return pos < len ? pos + 1 : len;
}

/* A whole decimal number up to max, or -1. */
static long number(const char *s, long max)
{
	long v = 0;

	if (!*s)
		return -1;
	for (; isdigit((unsigned char)*s); s++) {
		v = v * 10 + (*s - '0');
		if (v > max)
			return -1;
	}
	while (*s == ' ' || *s == '\t')
		s++;
	return *s ? -1 : v;
}

static int copy(char *to, size_t cap, const char *from)
{
	size_t n = strlen(from);

	if (n >= cap)
		return -1;
	memcpy(to, from, n + 1);
	return 0;
}

int rtsp_parse(const char *buf, size_t len, struct rtsp_request *req)
{
	static const struct { const char *name; enum rtsp_method m; } methods[] = {
		{ "OPTIONS", RTSP_OPTIONS }, { "DESCRIBE", RTSP_DESCRIBE }, { "SETUP", RTSP_SETUP },
		{ "PLAY", RTSP_PLAY }, { "TEARDOWN", RTSP_TEARDOWN }, { "GET_PARAMETER", RTSP_GET_PARAMETER },
		{ "SET_PARAMETER", RTSP_SET_PARAMETER },
	};
	char line[640], *url, *ver, *p;
	size_t pos;
	int have_cseq = 0;

	memset(req, 0, sizeof(*req));
	if (len > RTSP_MAX_REQUEST || !(pos = next_line(buf, 0, len, line, sizeof(line))))
		return -1;
	if (!(url = strchr(line, ' ')) || !(ver = strchr(url + 1, ' ')))
		return -1;
	*url++ = '\0';
	*ver++ = '\0';
	if (strcmp(ver, "RTSP/1.0") || copy(req->method_name, sizeof(req->method_name), line))
		return -1;
	for (size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); i++)
		if (!strcmp(line, methods[i].name))
			req->method = methods[i].m;

	/* rtsp://host[:port]/path, or * for OPTIONS */
	if (!strncasecmp(url, "rtsp://", 7)) {
		if ((p = strchr(url, '?')))
			*p = '\0';
		p = strchr(url + 7, '/');
		if (copy(req->path, sizeof(req->path), p ? p : "/"))
			return -1;
	} else if (strcmp(url, "*") || copy(req->path, sizeof(req->path), "*")) {
		return -1;
	}

	while (pos < len) {
		char *v;
		size_t next = next_line(buf, pos, len, line, sizeof(line));
		long n;

		if (!next)
			return -1;
		pos = next;
		if (!line[0])
			break;
		if (!(v = strchr(line, ':')))
			return -1;
		*v++ = '\0';
		while (*v == ' ' || *v == '\t')
			v++;
		if (!strcasecmp(line, "CSeq")) {
			if ((n = number(v, 0x7fffffff)) < 0)
				return -1;
			req->cseq = (unsigned long)n;
			have_cseq = 1;
		} else if (!strcasecmp(line, "Content-Length")) {
			if ((n = number(v, RTSP_MAX_REQUEST)) < 0)
				return -1;
			req->body = (size_t)n;
		} else if (!strcasecmp(line, "Authorization")) {
			if (copy(req->authorization, sizeof(req->authorization), v))
				return -1;
		} else if (!strcasecmp(line, "Transport")) {
			if (copy(req->transport, sizeof(req->transport), v))
				return -1;
		}
	}
	return have_cseq ? 0 : -1;
}

/* The value of name in a Digest header: name=value or name="value". */
static int digest_param(const char *h, const char *name, char *out, size_t cap)
{
	size_t want = strlen(name);

	while (*h) {
		const char *key, *val;
		size_t keylen, vallen;

		while (*h == ' ' || *h == '\t' || *h == ',')
			h++;
		key = h;
		while (*h && *h != '=' && *h != ',')
			h++;
		if (*h != '=')
			return -1;
		keylen = (size_t)(h - key);
		h++;
		if (*h == '"') {
			val = ++h;
			while (*h && *h != '"')
				h++;
			if (!*h)
				return -1;
			vallen = (size_t)(h - val);
			h++;
		} else {
			val = h;
			while (*h && *h != ',' && *h != ' ')
				h++;
			vallen = (size_t)(h - val);
		}
		if (keylen == want && !strncasecmp(key, name, want)) {
			if (vallen >= cap)
				return -1;
			memcpy(out, val, vallen);
			out[vallen] = '\0';
			return 0;
		}
	}
	return -1;
}

/* MD5 of a:b[:c] as hex. MD5 is what RTSP players speak in Digest; it only
 * answers a random nonce here and protects nothing at rest. */
static int md5_hex(char out[33], const char *a, const char *b, const char *c)
{
	mbedtls_md5_context m;
	unsigned char d[16];
	int bad;

	mbedtls_md5_init(&m);
	bad = mbedtls_md5_starts(&m) || mbedtls_md5_update(&m, (const unsigned char *)a, strlen(a)) ||
	      mbedtls_md5_update(&m, (const unsigned char *)":", 1) ||
	      mbedtls_md5_update(&m, (const unsigned char *)b, strlen(b));
	if (!bad && c)
		bad = mbedtls_md5_update(&m, (const unsigned char *)":", 1) ||
		      mbedtls_md5_update(&m, (const unsigned char *)c, strlen(c));
	bad = bad || mbedtls_md5_finish(&m, d);
	mbedtls_md5_free(&m);
	for (int i = 0; i < 16; i++)
		snprintf(out + 2 * i, 3, "%02x", d[i]);
	return bad ? -1 : 0;
}

int rtsp_digest_ok(const struct rtsp_request *req, const char *nonce, const char *user, const char *password)
{
	const char *h = req->authorization;
	char name[64], got_nonce[RTSP_NONCE_LEN + 1], uri[256], response[33], ha1[33], ha2[33], want[33];
	unsigned diff;

	if (!password[0] || strncasecmp(h, "Digest ", 7))
		return 0;
	h += 7;
	if (digest_param(h, "username", name, sizeof(name)) || digest_param(h, "nonce", got_nonce, sizeof(got_nonce)) ||
	    digest_param(h, "uri", uri, sizeof(uri)) || digest_param(h, "response", response, sizeof(response)))
		return 0;
	if (strlen(response) != 32 || md5_hex(ha1, user, RTSP_REALM, password) ||
	    md5_hex(ha2, req->method_name, uri, NULL) || md5_hex(want, ha1, nonce, ha2))
		return 0;
	/* the nonce is new for every connection, so an answer cannot be used on
	 * another one; every byte is compared, whatever was sent */
	diff = (strcmp(name, user) != 0) | (strcmp(got_nonce, nonce) != 0);
	for (int i = 0; i < 32; i++)
		diff |= (unsigned)(want[i] ^ tolower((unsigned char)response[i]));
	return diff == 0;
}

int rtsp_interleaved(const char *transport)
{
	char spec[160], *save = NULL;

	if (copy(spec, sizeof(spec), transport))
		return -1;
	/* several choices are separated by commas; the first over TCP counts */
	for (char *one = strtok_r(spec, ",", &save); one; one = strtok_r(NULL, ",", &save)) {
		char *save2 = NULL, *part = strtok_r(one, "; ", &save2);
		int ch = 0;

		if (!part || strcasecmp(part, "RTP/AVP/TCP"))
			continue;
		while ((part = strtok_r(NULL, "; ", &save2))) {
			if (strncasecmp(part, "interleaved=", 12))
				continue;
			char *dash = strchr(part + 12, '-');
			if (dash)
				*dash = '\0';
			ch = (int)number(part + 12, 254);
		}
		return ch;
	}
	return -1;
}

int base64_encode(const uint8_t *in, size_t len, char *out, size_t cap)
{
	static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t o = 0;

	if (cap < (len + 2) / 3 * 4 + 1)
		return -1;
	for (size_t i = 0; i < len; i += 3) {
		unsigned long w = (unsigned long)in[i] << 16;
		if (i + 1 < len)
			w |= (unsigned long)in[i + 1] << 8;
		if (i + 2 < len)
			w |= in[i + 2];
		out[o++] = abc[w >> 18 & 63];
		out[o++] = abc[w >> 12 & 63];
		out[o++] = i + 1 < len ? abc[w >> 6 & 63] : '=';
		out[o++] = i + 2 < len ? abc[w & 63] : '=';
	}
	out[o] = '\0';
	return (int)o;
}

/* '$', channel, length, then the RTP header; returns 16. */
static size_t rtp_head(struct rtp_state *st, uint8_t *h, size_t payload, int marker)
{
	size_t n = 12 + payload;

	h[0] = '$';
	h[1] = st->channel;
	h[2] = (uint8_t)(n >> 8);
	h[3] = (uint8_t)n;
	h[4] = 0x80;
	h[5] = (uint8_t)(96 | (marker ? 0x80 : 0));
	h[6] = (uint8_t)(st->seq >> 8);
	h[7] = (uint8_t)st->seq;
	st->seq++;
	for (int i = 0; i < 4; i++) {
		h[8 + i] = (uint8_t)(st->timestamp >> (24 - 8 * i));
		h[12 + i] = (uint8_t)(st->ssrc >> (24 - 8 * i));
	}
	return 16;
}

int rtp_send_nal(struct rtp_state *st, const uint8_t *nal, size_t len, int last, rtp_emit_fn emit, void *ctx)
{
	uint8_t h[18];
	size_t pos = 1;

	if (!len)
		return 0;
	if (len <= RTP_PAYLOAD_MAX) {
		size_t n = rtp_head(st, h, len, last);
		return emit(ctx, h, n, nal, len);
	}
	/* FU-A: the NAL header moves into two bytes of every part */
	while (pos < len) {
		size_t part = len - pos > RTP_PAYLOAD_MAX - 2 ? RTP_PAYLOAD_MAX - 2 : len - pos;
		int end = pos + part == len, ret;
		size_t n = rtp_head(st, h, part + 2, last && end);

		h[n++] = (uint8_t)((nal[0] & 0xe0) | 28);
		h[n++] = (uint8_t)((pos == 1 ? 0x80 : 0) | (end ? 0x40 : 0) | (nal[0] & 0x1f));
		if ((ret = emit(ctx, h, n, nal + pos, part)))
			return ret;
		pos += part;
	}
	return 0;
}
