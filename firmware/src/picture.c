/* Shared picture cache. Independent of the hardware: camera.c passes the
 * function that encodes one JPEG, the host tests pass a fake one. */
#include "picture.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t done = PTHREAD_COND_INITIALIZER;
static struct picture *latest;
static int encoding;
static picture_encode_fn encode;
static uint64_t max_age_us;

uint64_t now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

void picture_setup(picture_encode_fn fn, unsigned max_age_ms)
{
	pthread_mutex_lock(&lock);
	encode = fn;
	max_age_us = (uint64_t)max_age_ms * 1000u;
	pthread_mutex_unlock(&lock);
}

static void unref_locked(struct picture *p)
{
	if (p && --p->refs == 0)
		free(p);
}

void picture_put(struct picture *p)
{
	pthread_mutex_lock(&lock);
	unref_locked(p);
	pthread_mutex_unlock(&lock);
}

void picture_reset(void)
{
	pthread_mutex_lock(&lock);
	unref_locked(latest);
	latest = NULL;
	pthread_mutex_unlock(&lock);
}

struct picture *picture_get(void)
{
	struct picture *p = NULL;
	uint64_t asked = now_us();

	pthread_mutex_lock(&lock);
	for (;;) {
		/* a picture taken after (or shortly before) we asked will do */
		if (latest && latest->taken_us + max_age_us >= asked) {
			p = latest;
			p->refs++;
			break;
		}
		if (!encoding)
			break;
		pthread_cond_wait(&done, &lock);
		/* a picture finished while we waited; if it was taken before we
		 * asked and is too old, the loop takes or makes a newer one */
		if (latest && latest->taken_us >= asked) {
			p = latest;
			p->refs++;
			break;
		}
	}
	if (p || !encode) {
		pthread_mutex_unlock(&lock);
		return p;
	}

	encoding = 1;
	pthread_mutex_unlock(&lock);

	p = encode();

	pthread_mutex_lock(&lock);
	encoding = 0;
	if (p) {
		p->refs = 2; /* one for the cache, one for the caller */
		unref_locked(latest);
		latest = p;
	}
	pthread_cond_broadcast(&done);
	pthread_mutex_unlock(&lock);
	return p;
}

struct picture *picture_alloc(size_t len)
{
	struct picture *p = malloc(sizeof(*p) + len);

	if (!p)
		return NULL;
	memset(p, 0, sizeof(*p));
	p->len = len;
	p->taken_us = now_us();
	return p;
}
