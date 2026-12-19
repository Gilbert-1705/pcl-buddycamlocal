/* Shared picture cache.
 *
 * Requests that arrive within max_age of the last picture get that same
 * picture, and only one picture is encoded at a time; everyone waiting
 * shares it. Several programs asking at once cost one encode. */
#ifndef BCL_PICTURE_H
#define BCL_PICTURE_H

#include <stddef.h>
#include <stdint.h>

struct picture {
	int refs;           /* guarded by the cache lock */
	uint64_t taken_us;  /* monotonic clock, when the frame was captured */
	size_t len;
	unsigned char data[];
};

/* Encodes one JPEG; returns a picture from picture_alloc() or NULL. */
typedef struct picture *(*picture_encode_fn)(void);

void picture_setup(picture_encode_fn fn, unsigned max_age_ms);

/* A picture taken no earlier than max_age before the call, or NULL if the
 * encoder failed. Release it with picture_put(). Thread-safe. */
struct picture *picture_get(void);
void picture_put(struct picture *p);

/* Drop the cached picture (at shutdown). */
void picture_reset(void);

struct picture *picture_alloc(size_t len);
uint64_t now_us(void);

#endif
