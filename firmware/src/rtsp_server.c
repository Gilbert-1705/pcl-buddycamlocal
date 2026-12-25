/* RTSP server: one stream, /video.
 *
 * Everything but OPTIONS needs a Digest answer with cfg.still_user and
 * cfg.still_password; the password itself is never sent. Video goes only
 * through the RTSP connection (interleaved, TCP): there are no UDP ports, and
 * the camera cannot be made to send packets to somebody else. Every
 * connection has its own small thread, which both answers requests and sends
 * video. Connections that do not get to PLAY in time are closed, so strangers
 * cannot keep the places for viewers. */
#include "rtsp_server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <unistd.h>

#include "config.h"
#include "http.h" /* http_header_end */
#include "log.h"
#include "picture.h" /* now_us */
#include "rtsp.h"
#include "video.h"

enum {
	CONNECTIONS_MAX = 6,
	THREAD_STACK = 64 * 1024,
	SEND_TIMEOUT_S = 5,
	SETUP_TIME_MS = 15000, /* from connect to PLAY */
	START_WAIT_MS = 4000,  /* encoder start to first key frame */
	STALL_MS = 10000,      /* no frame from the encoder: give up */
	AUTH_DELAY_MS = 300,
	AUTH_TRIES = 3,
};

static int listen_fd = -1;
static pthread_t acceptor;
static int acceptor_running;
static atomic_int connections;
static atomic_bool stopping;

struct conn {
	int fd;
	char buf[RTSP_MAX_REQUEST];
	size_t len;
	size_t skip;           /* bytes of interleaved data still to throw away */
	char nonce[RTSP_NONCE_LEN + 1];
	char session[17];
	char base[64];         /* rtsp://address:port/video/ */
	int authorized, bad_tries;
	int watching, setup, playing;
	uint64_t play_us;      /* when it began to play */
	const char *why;       /* what ended it, for the log */
	struct video_viewer viewer;
	struct rtp_state rtp;
	uint32_t ts_offset;
};

static int random_bytes(void *to, size_t n)
{
	FILE *f = fopen("/dev/urandom", "re");
	size_t got;

	if (!f)
		return -1;
	setvbuf(f, NULL, _IONBF, 0);
	got = fread(to, 1, n, f);
	fclose(f);
	return got == n ? 0 : -1;
}

static void hex(char *out, const uint8_t *in, size_t n)
{
	for (size_t i = 0; i < n; i++)
		snprintf(out + 2 * i, 3, "%02x", in[i]);
}

static int send_iov(int fd, struct iovec *iov, int count, int flags)
{
	while (count) {
		struct msghdr m = { .msg_iov = iov, .msg_iovlen = (size_t)count };
		ssize_t n = sendmsg(fd, &m, MSG_NOSIGNAL | flags);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return -1;
		while (count && (size_t)n >= iov->iov_len) {
			n -= (ssize_t)iov->iov_len;
			iov++;
			count--;
		}
		if (count) {
			iov->iov_base = (char *)iov->iov_base + n;
			iov->iov_len -= (size_t)n;
		}
	}
	return 0;
}

/* An answer; fmt gives further header lines, each ending in \r\n. */
static int reply(struct conn *c, unsigned long cseq, const char *status, const char *body, const char *fmt, ...)
{
	char h[512];
	va_list ap;
	int n = snprintf(h, sizeof(h), "RTSP/1.0 %s\r\nCSeq: %lu\r\n", status, cseq), m;

	va_start(ap, fmt);
	m = vsnprintf(h + n, sizeof(h) - (size_t)n, fmt, ap);
	va_end(ap);
	if (m < 0 || (n += m) >= (int)sizeof(h))
		return -1;
	if (body)
		n += snprintf(h + n, sizeof(h) - (size_t)n, "Content-Length: %zu\r\n", strlen(body));
	if (n + 2 >= (int)sizeof(h))
		return -1;
	memcpy(h + n, "\r\n", 2);
	struct iovec iov[2] = { { h, (size_t)n + 2 }, { (void *)(uintptr_t)body, body ? strlen(body) : 0 } };
	return send_iov(c->fd, iov, body ? 2 : 1, 0);
}

static int describe(struct conn *c, unsigned long cseq)
{
	uint8_t sps[VIDEO_PARAM_MAX], pps[VIDEO_PARAM_MAX];
	size_t spslen, ppslen;
	char s64[VIDEO_PARAM_MAX * 4 / 3 + 8], p64[VIDEO_PARAM_MAX * 4 / 3 + 8], sdp[768];

	if (!c->watching) {
		if (video_join(&c->viewer))
			return reply(c, cseq, "453 Not Enough Bandwidth", NULL, "%s", "");
		c->watching = 1;
	}
	if (video_params(sps, &spslen, pps, &ppslen, START_WAIT_MS)) {
		ERR("rtsp: no video from the encoder");
		reply(c, cseq, "503 Service Unavailable", NULL, "%s", "");
		return -1;
	}
	if (base64_encode(sps, spslen, s64, sizeof(s64)) < 0 || base64_encode(pps, ppslen, p64, sizeof(p64)) < 0)
		return -1;
	snprintf(sdp, sizeof(sdp),
		 "v=0\r\no=- 1 1 IN IP4 0.0.0.0\r\ns=BuddyCam Local\r\nc=IN IP4 0.0.0.0\r\nt=0 0\r\n"
		 "a=control:*\r\na=range:npt=0-\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\n"
		 "a=fmtp:96 packetization-mode=1;profile-level-id=%02X%02X%02X;sprop-parameter-sets=%s,%s\r\n"
		 "a=framerate:%d\r\na=control:trackID=0\r\n",
		 sps[1], sps[2], sps[3], s64, p64, cfg.rtsp_fps);
	return reply(c, cseq, "200 OK", sdp, "Content-Type: application/sdp\r\nContent-Base: %s\r\n", c->base);
}

static int path_is(const char *path, const char *want)
{
	size_t n = strlen(want);

	return !strncmp(path, want, n) && (!path[n] || !strcmp(path + n, "/"));
}

/* 0 to go on, -1 to close the connection. */
static int answer(struct conn *c, const struct rtsp_request *req)
{
	int ch;

	if (req->method == RTSP_OPTIONS)
		return reply(c, req->cseq, "200 OK", NULL, "%s",
			     "Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN, GET_PARAMETER\r\n");
	/* once per connection: a request later on the same TCP connection comes
	 * from the same player */
	if (!c->authorized) {
		if (!rtsp_digest_ok(req, c->nonce, cfg.still_user, cfg.still_password)) {
			if (req->authorization[0]) {
				usleep(AUTH_DELAY_MS * 1000);
				c->bad_tries++;
			}
			reply(c, req->cseq, "401 Unauthorized", NULL,
			      "WWW-Authenticate: Digest realm=\"" RTSP_REALM "\", nonce=\"%s\"\r\n", c->nonce);
			return c->bad_tries >= AUTH_TRIES ? -1 : 0;
		}
		c->authorized = 1;
	}
	if (!path_is(req->path, "/video") && !path_is(req->path, "/video/trackID=0") &&
	    !(strcmp(req->path, "*") == 0 && req->method >= RTSP_TEARDOWN))
		return reply(c, req->cseq, "404 Not Found", NULL, "%s", "");

	switch (req->method) {
	case RTSP_DESCRIBE:
		if (c->playing)
			break;
		return describe(c, req->cseq);
	case RTSP_SETUP:
		if (c->playing)
			break;
		if ((ch = rtsp_interleaved(req->transport)) < 0)
			return reply(c, req->cseq, "461 Unsupported Transport", NULL, "%s", "");
		if (!c->watching) {
			if (video_join(&c->viewer))
				return reply(c, req->cseq, "453 Not Enough Bandwidth", NULL, "%s", "");
			c->watching = 1;
		}
		c->rtp.channel = (uint8_t)ch;
		c->setup = 1;
		return reply(c, req->cseq, "200 OK", NULL,
			     "Transport: RTP/AVP/TCP;unicast;interleaved=%d-%d;ssrc=%08X\r\nSession: %s;timeout=60\r\n",
			     ch, ch + 1, (unsigned)c->rtp.ssrc, c->session);
	case RTSP_PLAY:
		if (!c->setup)
			break;
		if (reply(c, req->cseq, "200 OK", NULL, "Range: npt=0-\r\nSession: %s\r\n", c->session))
			return -1;
		if (!c->playing) {
			LOG("rtsp: playing, %d watching", video_viewers());
			c->play_us = now_us();
		}
		c->playing = 1;
		return 0;
	case RTSP_TEARDOWN:
		c->why = "ended by the player";
		reply(c, req->cseq, "200 OK", NULL, "Session: %s\r\n", c->session);
		return -1;
	case RTSP_GET_PARAMETER: /* keeps the session alive */
		return reply(c, req->cseq, "200 OK", NULL, "Session: %s\r\n", c->session);
	default:
		return reply(c, req->cseq, "405 Method Not Allowed", NULL, "%s",
			     "Allow: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN, GET_PARAMETER\r\n");
	}
	return reply(c, req->cseq, "455 Method Not Valid in This State", NULL, "%s", "");
}

static void consume(struct conn *c, size_t n)
{
	c->len -= n;
	memmove(c->buf, c->buf + n, c->len);
}

/* What a socket error says about the end of a connection, for the log. */
static const char *why_errno(int e)
{
	if (e == EAGAIN || e == EWOULDBLOCK) /* SEND_TIMEOUT_S */
		return "the player took no data for 5 s";
	if (e == ECONNRESET || e == EPIPE)
		return "connection closed by the player";
	return e == ETIMEDOUT ? "the player is gone from the network" : "network error";
}

/* Read what is there and answer whole requests. -1 to close. */
static int input(struct conn *c)
{
	ssize_t n = recv(c->fd, c->buf + c->len, sizeof(c->buf) - c->len, MSG_DONTWAIT);

	if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
		return 0;
	if (n <= 0) {
		c->why = n ? why_errno(errno) : "connection closed by the player";
		return -1;
	}
	c->len += (size_t)n;
	while (c->len) {
		struct rtsp_request req;
		size_t end;

		if (c->skip) { /* receiver reports: read, not used */
			size_t k = c->skip < c->len ? c->skip : c->len;
			consume(c, k);
			c->skip -= k;
			continue;
		}
		if (c->buf[0] == '$') {
			if (!c->setup)
				return -1;
			if (c->len < 4)
				return 0;
			c->skip = 4 + ((size_t)(uint8_t)c->buf[2] << 8 | (uint8_t)c->buf[3]);
			continue;
		}
		if (c->buf[0] == '\r' || c->buf[0] == '\n') {
			consume(c, 1);
			continue;
		}
		if (!(end = http_header_end(c->buf, c->len)))
			return c->len < sizeof(c->buf) ? 0 : -1;
		if (rtsp_parse(c->buf, end, &req)) {
			c->why = "bad request";
			reply(c, 0, "400 Bad Request", NULL, "%s", "");
			return -1;
		}
		consume(c, end);
		c->skip = req.body;
		if (answer(c, &req))
			return -1;
	}
	return 0;
}

static int emit(void *ctx, const uint8_t *head, size_t headlen, const uint8_t *body, size_t bodylen)
{
	const struct conn *c = ctx;
	struct iovec iov[2] = { { (void *)(uintptr_t)head, headlen }, { (void *)(uintptr_t)body, bodylen } };

	/* the marker bit ends the frame: only then the last segment goes out */
	return send_iov(c->fd, iov, 2, head[5] & 0x80 ? 0 : MSG_MORE);
}

static int send_frame(struct conn *c, const struct video_frame *f)
{
	size_t pos = 0, n = 0, nextlen = 0;
	const uint8_t *nal = video_nal(f->data, f->len, &pos, &n), *next;

	c->rtp.timestamp = c->ts_offset + (uint32_t)(f->taken_us * 9 / 100); /* 90 kHz */
	for (; nal; nal = next, n = nextlen) {
		next = video_nal(f->data, f->len, &pos, &nextlen);
		if (rtp_send_nal(&c->rtp, nal, n, !next, emit, c))
			return -1;
	}
	return 0;
}

static void serve(struct conn *c)
{
	uint64_t since = now_us(), last_frame = 0;

	while (!atomic_load(&stopping)) {
		struct pollfd p = { .fd = c->fd, .events = POLLIN };
		int ready = poll(&p, 1, c->playing ? 0 : 200);

		if (ready < 0 && errno != EINTR)
			return;
		if (ready > 0 && input(c))
			return;
		if (!c->playing) {
			if (now_us() - since > SETUP_TIME_MS * 1000ull)
				return;
			continue;
		}
		if (!last_frame)
			last_frame = now_us();
		struct video_frame *f = video_next(&c->viewer, 200);
		if (f) {
			int bad = send_frame(c, f);
			if (bad)
				c->why = why_errno(errno);
			video_put(f);
			if (bad)
				return;
			last_frame = now_us();
		} else if (now_us() - last_frame > STALL_MS * 1000ull) {
			ERR("rtsp: no video for %d s, closing", STALL_MS / 1000);
			c->why = "no video";
			return;
		}
	}
}

static int conn_init(struct conn *c, int fd)
{
	uint8_t r[16 + 8 + 4 + 4 + 2];
	struct sockaddr_in a;
	socklen_t alen = sizeof(a);
	char ip[INET_ADDRSTRLEN];

	memset(c, 0, sizeof(*c));
	c->fd = fd;
	if (random_bytes(r, sizeof(r)) || getsockname(fd, (struct sockaddr *)&a, &alen) ||
	    !inet_ntop(AF_INET, &a.sin_addr, ip, sizeof(ip)))
		return -1;
	hex(c->nonce, r, 16);
	hex(c->session, r + 16, 8);
	memcpy(&c->rtp.ssrc, r + 24, 4);
	memcpy(&c->ts_offset, r + 28, 4);
	memcpy(&c->rtp.seq, r + 32, 2);
	snprintf(c->base, sizeof(c->base), "rtsp://%s:%u/video/", ip, (unsigned)ntohs(a.sin_port));
	return 0;
}

static void *client_thread(void *arg)
{
	int fd = (int)(intptr_t)arg;
	struct conn c;

	if (!conn_init(&c, fd))
		serve(&c);
	if (c.watching)
		video_leave(&c.viewer);
	if (c.playing)
		LOG("rtsp: a viewer left after %llu s (%s), %d watching",
		    (unsigned long long)((now_us() - c.play_us) / 1000000u), c.why ? c.why : "refused or stopped",
		    video_viewers());
	shutdown(fd, SHUT_RDWR);
	close(fd);
	atomic_fetch_sub(&connections, 1);
	return NULL;
}

static void *accept_loop(void *arg)
{
	pthread_attr_t attr;

	(void)arg;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, THREAD_STACK);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	while (!atomic_load(&stopping)) {
		struct pollfd p = { .fd = listen_fd, .events = POLLIN };
		struct timeval tv = { .tv_sec = SEND_TIMEOUT_S };
		int one = 1, fd;
		pthread_t t;

		if (poll(&p, 1, 500) <= 0 || (fd = accept(listen_fd, NULL, NULL)) < 0)
			continue;
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
		setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
		if (atomic_fetch_add(&connections, 1) >= CONNECTIONS_MAX ||
		    pthread_create(&t, &attr, client_thread, (void *)(intptr_t)fd)) {
			atomic_fetch_sub(&connections, 1);
			close(fd);
		}
	}
	pthread_attr_destroy(&attr);
	return NULL;
}

int rtsp_server_start(void)
{
	struct sockaddr_in a;
	int one = 1;

	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons((unsigned short)cfg.rtsp_port);
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	if ((listen_fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0) {
		ERR("rtsp: socket: %s", strerror(errno));
		return -1;
	}
	setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(listen_fd, (struct sockaddr *)&a, sizeof(a)) || listen(listen_fd, 4)) {
		ERR("rtsp: port %d: %s", cfg.rtsp_port, strerror(errno));
		close(listen_fd);
		listen_fd = -1;
		return -1;
	}
	atomic_store(&stopping, false);
	acceptor_running = !pthread_create(&acceptor, NULL, accept_loop, NULL);
	if (!acceptor_running) {
		close(listen_fd);
		listen_fd = -1;
		return -1;
	}
	LOG("rtsp: /video on port %d, %d viewers at most, %d frames/s, %d kbit/s, Digest auth as '%s'",
	    cfg.rtsp_port, VIDEO_VIEWERS_MAX, cfg.rtsp_fps, cfg.rtsp_kbps, cfg.still_user);
	return 0;
}

void rtsp_server_stop(void)
{
	atomic_store(&stopping, true);
	if (acceptor_running)
		pthread_join(acceptor, NULL);
	acceptor_running = 0;
	if (listen_fd >= 0)
		close(listen_fd);
	listen_fd = -1;
	for (int i = 0; i < (SEND_TIMEOUT_S + 3) * 20 && atomic_load(&connections) > 0; i++)
		usleep(50 * 1000);
}
