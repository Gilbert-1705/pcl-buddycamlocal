/* RTSP 1.0 and RTP for H.264, the parts without I/O (RFC 2326, 2617, 6184), so
 * they run in the host tests. */
#ifndef BCL_RTSP_H
#define BCL_RTSP_H

#include <stddef.h>
#include <stdint.h>

#define RTSP_MAX_REQUEST 2048
#define RTSP_REALM "camera"
#define RTSP_NONCE_LEN 32 /* hex digits */

enum rtsp_method {
	RTSP_OTHER = 0, RTSP_OPTIONS, RTSP_DESCRIBE, RTSP_SETUP, RTSP_PLAY, RTSP_TEARDOWN, RTSP_GET_PARAMETER,
	RTSP_SET_PARAMETER,
};

struct rtsp_request {
	enum rtsp_method method;
	char method_name[16];     /* as sent, for the digest */
	char path[64];            /* of the URL, without query */
	unsigned long cseq;
	size_t body;              /* Content-Length */
	char authorization[512];
	char transport[160];
};

/* Parse a request whose header block (up to and including the empty line) is
 * in buf[0..len). 0, or -1 if it is malformed or too long. */
int rtsp_parse(const char *buf, size_t len, struct rtsp_request *req);

/* 1 if the Authorization value is a Digest (MD5, without qop) answer to nonce
 * for user and password. An empty password never matches. */
int rtsp_digest_ok(const struct rtsp_request *req, const char *nonce, const char *user, const char *password);

/* The RTP channel pair of an interleaved Transport header (RTP/AVP/TCP), 0 to
 * 254; -1 if the client asks for something else, UDP for example. */
int rtsp_interleaved(const char *transport);

/* Standard base64 with padding; returns the length or -1 if out is too small. */
int base64_encode(const uint8_t *in, size_t len, char *out, size_t cap);

/* One NAL unit as interleaved RTP packets. For every packet emit gets the
 * header (framing, RTP and FU header) and the payload; a value other than 0
 * from emit ends it and is returned. */
#define RTP_PAYLOAD_MAX 1400
struct rtp_state {
	uint8_t channel;
	uint16_t seq;
	uint32_t ssrc;
	uint32_t timestamp;
};
typedef int (*rtp_emit_fn)(void *ctx, const uint8_t *head, size_t headlen, const uint8_t *body, size_t bodylen);
int rtp_send_nal(struct rtp_state *st, const uint8_t *nal, size_t len, int last, rtp_emit_fn emit, void *ctx);

#endif
