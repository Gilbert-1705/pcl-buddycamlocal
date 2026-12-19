/* HTTP picture server: GET /still answers one JPEG.
 *
 * Every request needs HTTP Basic credentials (cfg.still_user and
 * cfg.still_password). Each connection runs in its own small thread with
 * read and write time limits, at most cfg.still_max_clients at once, so a
 * slow client cannot hold up the others. */
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "config.h"
#include "http.h"
#include "log.h"
#include "picture.h"

enum { IO_TIMEOUT_S = 5, THREAD_STACK = 64 * 1024, AUTH_DELAY_MS = 300 };

static int listen_fd = -1;
static pthread_t acceptor;
static int acceptor_running;
static atomic_int clients;
static atomic_bool stopping;
static atomic_ullong pictures;

unsigned long long server_pictures(void) { return atomic_load(&pictures); }

static int send_all(int fd, const void *buf, size_t len)
{
	const char *p = buf;

	while (len) {
		ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return -1;
		p += n;
		len -= (size_t)n;
	}
	return 0;
}

static void reply(int fd, const char *status, const char *extra)
{
	char buf[256];
	int n = snprintf(buf, sizeof(buf),
			 "HTTP/1.1 %s\r\n%sContent-Type: text/plain\r\nContent-Length: %zu\r\n"
			 "Connection: close\r\n\r\n%s\n",
			 status, extra, strlen(status) + 1, status);
	if (n > 0 && n < (int)sizeof(buf))
		send_all(fd, buf, (size_t)n);
}

static void serve_still(int fd, int head_only)
{
	char hdr[200];
	struct picture *p = picture_get();
	int n;

	if (!p) {
		reply(fd, "503 Service Unavailable", "Retry-After: 2\r\n");
		return;
	}
	n = snprintf(hdr, sizeof(hdr),
		     "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n"
		     "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
		     p->len);
	if (n > 0 && n < (int)sizeof(hdr) && !send_all(fd, hdr, (size_t)n) && !head_only &&
	    !send_all(fd, p->data, p->len))
		atomic_fetch_add(&pictures, 1);
	picture_put(p);
}

static void handle(int fd)
{
	char buf[HTTP_MAX_REQUEST];
	size_t len = 0;
	struct http_request req;

	/* the whole header block within the read time limit, or nothing */
	while (len < sizeof(buf)) {
		ssize_t n = recv(fd, buf + len, sizeof(buf) - len, 0);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return;
		len += (size_t)n;
		if (http_header_end(buf, len))
			break;
	}
	if (!http_header_end(buf, len) || http_parse(buf, len, &req)) {
		reply(fd, "400 Bad Request", "");
		return;
	}
	if (!http_basic_auth_ok(req.authorization, cfg.still_user, cfg.still_password)) {
		/* slows down guessing: at most still_max_clients tries at a time */
		usleep(AUTH_DELAY_MS * 1000);
		reply(fd, "401 Unauthorized", "WWW-Authenticate: Basic realm=\"camera\", charset=\"UTF-8\"\r\n");
		return;
	}
	if (strcmp(req.path, "/still") && strcmp(req.path, "/still.jpg")) {
		reply(fd, "404 Not Found", "");
		return;
	}
	if (req.method == HTTP_OTHER) {
		reply(fd, "405 Method Not Allowed", "Allow: GET, HEAD\r\n");
		return;
	}
	serve_still(fd, req.method == HTTP_HEAD);
}

static void *client_thread(void *arg)
{
	int fd = (int)(intptr_t)arg;

	handle(fd);
	shutdown(fd, SHUT_WR);
	close(fd);
	atomic_fetch_sub(&clients, 1);
	return NULL;
}

static void set_timeouts(int fd)
{
	struct timeval tv = { .tv_sec = IO_TIMEOUT_S };
	int one = 1;

	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
}

static void *accept_loop(void *arg)
{
	pthread_attr_t attr;

	(void)arg;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, THREAD_STACK);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

	while (!atomic_load(&stopping)) {
		struct pollfd pfd = { .fd = listen_fd, .events = POLLIN };
		pthread_t t;
		int fd;

		if (poll(&pfd, 1, 500) <= 0)
			continue;
		if ((fd = accept(listen_fd, NULL, NULL)) < 0)
			continue;
		set_timeouts(fd);
		if (atomic_fetch_add(&clients, 1) >= cfg.still_max_clients) {
			atomic_fetch_sub(&clients, 1);
			reply(fd, "503 Service Unavailable", "Retry-After: 1\r\n");
			close(fd);
			continue;
		}
		if (pthread_create(&t, &attr, client_thread, (void *)(intptr_t)fd)) {
			atomic_fetch_sub(&clients, 1);
			close(fd);
		}
	}
	pthread_attr_destroy(&attr);
	return NULL;
}

int server_start(void)
{
	struct sockaddr_in a;
	int one = 1;

	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons((unsigned short)cfg.still_port);
	a.sin_addr.s_addr = htonl(INADDR_ANY);

	if ((listen_fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0) {
		ERR("http: socket: %s", strerror(errno));
		return -1;
	}
	setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(listen_fd, (struct sockaddr *)&a, sizeof(a)) || listen(listen_fd, 8)) {
		ERR("http: port %d: %s", cfg.still_port, strerror(errno));
		close(listen_fd);
		listen_fd = -1;
		return -1;
	}
	atomic_store(&stopping, false);
	acceptor_running = !pthread_create(&acceptor, NULL, accept_loop, NULL);
	if (!acceptor_running)
		return -1;
	LOG("http: /still on port %d, %d clients at most, Basic auth as '%s'", cfg.still_port,
	    cfg.still_max_clients, cfg.still_user);
	return 0;
}

void server_stop(void)
{
	atomic_store(&stopping, true);
	if (acceptor_running)
		pthread_join(acceptor, NULL);
	acceptor_running = 0;
	if (listen_fd >= 0)
		close(listen_fd);
	listen_fd = -1;
	/* let running requests finish (their sockets time out after 5 s) */
	for (int i = 0; i < 2 * (IO_TIMEOUT_S + 3) * 10 && atomic_load(&clients) > 0; i++)
		usleep(50 * 1000);
}
