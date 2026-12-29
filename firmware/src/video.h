/* Encoded video on its way from the encoder to the viewers. Independent of
 * the hardware: camera.c publishes H.264 frames, rtsp_server.c reads them, the
 * host tests publish frames from a file.
 *
 * The frames sit in a small ring that all viewers share. A viewer that is too
 * slow loses frames and goes on with the next key frame; it never holds up the
 * encoder or another viewer. */
#ifndef BCL_VIDEO_H
#define BCL_VIDEO_H

#include <stddef.h>
#include <stdint.h>

#define VIDEO_VIEWERS_MAX 2
#define VIDEO_RING_BYTES (512 * 1024) /* memory for frames, all viewers */
#define VIDEO_PARAM_MAX 128           /* one SPS or PPS */

struct video_frame {
	int refs;
	int key;
	uint64_t taken_us;
	size_t len;
	uint8_t data[]; /* Annex B: start codes and NAL units */
};

struct video_viewer {
	uint64_t next; /* number of the next frame to read */
	int synced;    /* 0: waits for a key frame */
};

/* ---- encoder side (one thread) ---- */

/* Somebody watches, or did until a few seconds ago. */
int video_wanted(void);
/* A viewer needs a key frame; asked once, then cleared. */
int video_take_key_request(void);
/* Copies one encoded picture. Frames nobody waits for are dropped. */
void video_publish(const uint8_t *data, size_t len, uint64_t taken_us);
/* The encoder cannot start: viewers that wait are told at once. */
void video_failed(void);

/* ---- viewer side ---- */

/* 0, or -1 if VIDEO_VIEWERS_MAX already watch. */
int video_join(struct video_viewer *v);
void video_leave(struct video_viewer *v);
int video_viewers(void);
/* The next frame, or NULL after timeout_ms. Give it back with video_put. */
struct video_frame *video_next(struct video_viewer *v, unsigned timeout_ms);
void video_put(struct video_frame *f);
/* SPS and PPS of the running stream; waits up to timeout_ms. 0 or -1. */
int video_params(uint8_t *sps, size_t *spslen, uint8_t *pps, size_t *ppslen, unsigned timeout_ms);

/* Next NAL unit of an Annex B buffer from *pos on, without start code; NULL at
 * the end. */
const uint8_t *video_nal(const uint8_t *buf, size_t len, size_t *pos, size_t *nallen);

#endif
