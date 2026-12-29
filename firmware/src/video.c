#include "video.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "log.h"
#include "picture.h" /* now_us */

enum { SLOTS = 64, LINGER_US = 5 * 1000 * 1000 };
enum { NAL_IDR = 5, NAL_SPS = 7, NAL_PPS = 8 };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t arrived = PTHREAD_COND_INITIALIZER;
static struct video_frame *ring[SLOTS]; /* frame n sits in ring[n % SLOTS] */
static uint64_t head, tail;             /* frames tail..head-1 are there */
static size_t ring_bytes;
static int viewers, want_key, failures;
static uint64_t left_us;                /* when the last viewer left */
static uint8_t sps[VIDEO_PARAM_MAX], pps[VIDEO_PARAM_MAX];
static size_t sps_len, pps_len;

const uint8_t *video_nal(const uint8_t *buf, size_t len, size_t *pos, size_t *nallen)
{
	size_t i = *pos, start, end;

	while (i + 3 <= len && !(buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 1))
		i++;
	if (i + 3 >= len)
		return NULL;
	start = i + 3;
	for (end = start; end + 3 <= len; end++)
		if (buf[end] == 0 && buf[end + 1] == 0 && buf[end + 2] <= 1)
			break;
	if (end + 3 > len)
		end = len;
	*pos = end;
	*nallen = end - start;
	return buf + start;
}

static void unref_locked(struct video_frame *f)
{
	if (f && --f->refs == 0)
		free(f);
}

static void drop_oldest_locked(void)
{
	struct video_frame **slot = &ring[tail++ % SLOTS];

	ring_bytes -= (*slot)->len;
	unref_locked(*slot);
	*slot = NULL;
}

static void clear_locked(void)
{
	while (tail < head)
		drop_oldest_locked();
	sps_len = pps_len = 0;
}

int video_wanted(void)
{
	int yes;

	pthread_mutex_lock(&lock);
	yes = viewers > 0 || (left_us && now_us() - left_us < LINGER_US);
	if (!yes && (left_us || head > tail)) {
		left_us = 0;
		clear_locked();
	}
	pthread_mutex_unlock(&lock);
	return yes;
}

int video_take_key_request(void)
{
	int k;

	pthread_mutex_lock(&lock);
	k = want_key;
	want_key = 0;
	pthread_mutex_unlock(&lock);
	return k;
}

static void keep_param(uint8_t *to, size_t *tolen, const uint8_t *nal, size_t n)
{
	if (n > VIDEO_PARAM_MAX)
		return;
	memcpy(to, nal, n);
	*tolen = n;
}

void video_publish(const uint8_t *data, size_t len, uint64_t taken_us)
{
	size_t pos = 0, n;
	const uint8_t *nal;
	struct video_frame *f;
	int key = 0;

	if (!len || len > VIDEO_RING_BYTES) {
		pthread_mutex_lock(&lock);
		want_key = 1; /* the frames after it refer to this one */
		pthread_mutex_unlock(&lock);
		return;
	}
	f = malloc(sizeof(*f) + len);
	pthread_mutex_lock(&lock);
	while ((nal = video_nal(data, len, &pos, &n))) {
		int type = n ? nal[0] & 0x1f : 0;
		if (type == NAL_SPS)
			keep_param(sps, &sps_len, nal, n);
		else if (type == NAL_PPS)
			keep_param(pps, &pps_len, nal, n);
		else if (type == NAL_IDR)
			key = 1;
	}
	if (!f) {
		want_key = 1;
		pthread_mutex_unlock(&lock);
		return;
	}
	f->refs = 1;
	f->key = key;
	f->taken_us = taken_us;
	f->len = len;
	memcpy(f->data, data, len);
	while (tail < head && (head - tail >= SLOTS || ring_bytes + len > VIDEO_RING_BYTES))
		drop_oldest_locked();
	ring[head++ % SLOTS] = f;
	ring_bytes += len;
	pthread_cond_broadcast(&arrived);
	pthread_mutex_unlock(&lock);
}

void video_failed(void)
{
	pthread_mutex_lock(&lock);
	failures++;
	pthread_cond_broadcast(&arrived);
	pthread_mutex_unlock(&lock);
}

int video_join(struct video_viewer *v)
{
	int ok = -1;

	pthread_mutex_lock(&lock);
	if (viewers < VIDEO_VIEWERS_MAX) {
		viewers++;
		left_us = 0;
		v->next = head;
		v->synced = 0;
		want_key = 1;
		ok = 0;
	}
	pthread_mutex_unlock(&lock);
	return ok;
}

void video_leave(struct video_viewer *v)
{
	(void)v;
	pthread_mutex_lock(&lock);
	if (--viewers == 0)
		left_us = now_us();
	pthread_mutex_unlock(&lock);
}

int video_viewers(void)
{
	int n;

	pthread_mutex_lock(&lock);
	n = viewers;
	pthread_mutex_unlock(&lock);
	return n;
}

static void deadline(struct timespec *ts, unsigned ms)
{
	clock_gettime(CLOCK_REALTIME, ts);
	ts->tv_sec += ms / 1000;
	ts->tv_nsec += (long)(ms % 1000) * 1000000L;
	if (ts->tv_nsec >= 1000000000L) {
		ts->tv_sec++;
		ts->tv_nsec -= 1000000000L;
	}
}

struct video_frame *video_next(struct video_viewer *v, unsigned timeout_ms)
{
	struct timespec until;
	struct video_frame *f = NULL;

	deadline(&until, timeout_ms);
	pthread_mutex_lock(&lock);
	for (;;) {
		if (v->next < tail) { /* too slow: frames are gone */
			v->next = tail;
			v->synced = 0;
			want_key = 1;
		}
		while (!v->synced && v->next < head) {
			if (ring[v->next % SLOTS]->key)
				v->synced = 1;
			else
				v->next++;
		}
		if (v->next < head) {
			f = ring[v->next++ % SLOTS];
			f->refs++;
			break;
		}
		if (pthread_cond_timedwait(&arrived, &lock, &until))
			break;
	}
	pthread_mutex_unlock(&lock);
	return f;
}

void video_put(struct video_frame *f)
{
	pthread_mutex_lock(&lock);
	unref_locked(f);
	pthread_mutex_unlock(&lock);
}

int video_params(uint8_t *s, size_t *slen, uint8_t *p, size_t *plen, unsigned timeout_ms)
{
	struct timespec until;
	int ok, failed_before;

	deadline(&until, timeout_ms);
	pthread_mutex_lock(&lock);
	failed_before = failures;
	while (!(sps_len >= 4 && pps_len) && failures == failed_before)
		if (pthread_cond_timedwait(&arrived, &lock, &until))
			break;
	ok = sps_len >= 4 && pps_len;
	if (ok) {
		memcpy(s, sps, sps_len);
		memcpy(p, pps, pps_len);
		*slen = sps_len;
		*plen = pps_len;
	}
	pthread_mutex_unlock(&lock);
	return ok ? 0 : -1;
}
