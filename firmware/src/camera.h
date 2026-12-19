/* Image path: sensor -> ISP (rkaiq) -> VI channel -> hardware JPEG encoder.
 * Frames are only taken when a picture is asked for (see picture.h). */
#ifndef BCL_CAMERA_H
#define BCL_CAMERA_H

int camera_start(void);
void camera_stop(void);

/* Frames taken from the sensor since start (for the frame rate). */
unsigned long long camera_frames(void);
/* Text drawn into every picture (the pairing code); "" or NULL for none. */
void camera_set_overlay(const char *text);

#endif
