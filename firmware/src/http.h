/* Small, strict HTTP/1.x request parsing for the picture server. Pure
 * functions without I/O, so they run in the host tests. */
#ifndef BCL_HTTP_H
#define BCL_HTTP_H

#include <stddef.h>

#define HTTP_MAX_REQUEST 2048

enum http_method { HTTP_OTHER = 0, HTTP_GET, HTTP_HEAD };

struct http_request {
	enum http_method method;
	char path[64];            /* without query string */
	char authorization[160];  /* value of the Authorization header, or "" */
};

/* Parse a request whose header block (up to and including the empty line) is
 * in buf[0..len). Returns 0 on success, -1 if the request is malformed or too
 * long (path, header line). */
int http_parse(const char *buf, size_t len, struct http_request *req);

/* Index just past the end of the header block ("\r\n\r\n" or "\n\n"), or 0 if
 * it has not arrived yet. */
size_t http_header_end(const char *buf, size_t len);

/* 1 if the Authorization value carries HTTP Basic credentials equal to
 * user:password. The comparison takes the same time whatever the input. */
int http_basic_auth_ok(const char *authorization, const char *user, const char *password);

/* Standard base64 (RFC 4648) with padding. Returns the decoded length or -1.
 * out must hold at least 3 * strlen(in) / 4 bytes. */
int base64_decode(const char *in, unsigned char *out, size_t out_size);

#endif
