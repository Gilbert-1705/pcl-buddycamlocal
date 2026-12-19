#include "http.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

size_t http_header_end(const char *buf, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		if (i + 3 < len && !memcmp(buf + i, "\r\n\r\n", 4))
			return i + 4;
		if (i + 1 < len && buf[i] == '\n' && buf[i + 1] == '\n')
			return i + 2;
	}
	return 0;
}

/* Copy one line (without CR/LF) into out. Returns the index of the next line,
 * or 0 if the line does not fit. */
static size_t next_line(const char *buf, size_t pos, size_t len, char *out, size_t out_size)
{
	size_t n = 0;

	while (pos < len && buf[pos] != '\n') {
		if (buf[pos] != '\r') {
			if (n + 1 >= out_size)
				return 0;
			out[n++] = buf[pos];
		}
		pos++;
	}
	out[n] = '\0';
	return pos < len ? pos + 1 : len;
}

int http_parse(const char *buf, size_t len, struct http_request *req)
{
	char line[256], *sp1, *sp2, *q;
	size_t pos;

	memset(req, 0, sizeof(*req));
	if (len > HTTP_MAX_REQUEST)
		return -1;
	if (!(pos = next_line(buf, 0, len, line, sizeof(line))))
		return -1;

	/* request line: METHOD SP target SP HTTP/x.y */
	if (!(sp1 = strchr(line, ' ')) || !(sp2 = strchr(sp1 + 1, ' ')))
		return -1;
	*sp1 = '\0';
	*sp2 = '\0';
	if (strncmp(sp2 + 1, "HTTP/1.", 7))
		return -1;
	if (!strcmp(line, "GET"))
		req->method = HTTP_GET;
	else if (!strcmp(line, "HEAD"))
		req->method = HTTP_HEAD;
	else
		req->method = HTTP_OTHER;
	if ((q = strchr(sp1 + 1, '?')))
		*q = '\0';
	size_t plen = strlen(sp1 + 1);
	if (sp1[1] != '/' || plen >= sizeof(req->path))
		return -1;
	memcpy(req->path, sp1 + 1, plen + 1);

	/* header lines until the empty line */
	while (pos < len) {
		char *colon, *v;
		size_t next = next_line(buf, pos, len, line, sizeof(line));

		if (!next)
			return -1;
		pos = next;
		if (!line[0])
			break;
		if (!(colon = strchr(line, ':')))
			return -1;
		*colon = '\0';
		v = colon + 1;
		while (*v == ' ' || *v == '\t')
			v++;
		if (!strcasecmp(line, "Authorization")) {
			size_t vlen = strlen(v);
			if (vlen >= sizeof(req->authorization))
				return -1;
			memcpy(req->authorization, v, vlen + 1);
		}
	}
	return 0;
}

static int b64_value(unsigned char c)
{
	if (c >= 'A' && c <= 'Z')
		return c - 'A';
	if (c >= 'a' && c <= 'z')
		return c - 'a' + 26;
	if (c >= '0' && c <= '9')
		return c - '0' + 52;
	if (c == '+')
		return 62;
	if (c == '/')
		return 63;
	return -1;
}

int base64_decode(const char *in, unsigned char *out, size_t out_size)
{
	size_t len = strlen(in), o = 0;

	if (len % 4)
		return -1;
	for (size_t i = 0; i < len; i += 4) {
		int v[4], pad = 0;
		for (int j = 0; j < 4; j++) {
			unsigned char c = (unsigned char)in[i + j];
			if (c == '=' && i + 4 == len && j >= 2) {
				v[j] = 0;
				pad++;
				continue;
			}
			if (pad || (v[j] = b64_value(c)) < 0)
				return -1;
		}
		unsigned long w = (unsigned long)v[0] << 18 | v[1] << 12 | v[2] << 6 | v[3];
		unsigned char b[3] = { (unsigned char)(w >> 16), (unsigned char)(w >> 8), (unsigned char)w };
		for (int j = 0; j < 3 - pad; j++) {
			if (o >= out_size)
				return -1;
			out[o++] = b[j];
		}
	}
	return (int)o;
}

int http_basic_auth_ok(const char *authorization, const char *user, const char *password)
{
	unsigned char got[128];
	char want[128];
	int n, wn;
	unsigned diff = 0;

	if (!password[0] || strncasecmp(authorization, "Basic ", 6))
		return 0;
	n = base64_decode(authorization + 6, got, sizeof(got));
	wn = snprintf(want, sizeof(want), "%s:%s", user, password);
	if (n < 0 || wn < 0 || wn >= (int)sizeof(want))
		return 0;
	/* compare every byte of the expected value, whatever was sent */
	diff = (unsigned)(n ^ wn);
	for (int i = 0; i < wn; i++)
		diff |= (unsigned)(want[i] ^ (i < n ? got[i] : 0));
	return diff == 0;
}
