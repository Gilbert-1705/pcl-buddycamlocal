/* Image path: sensor -> ISP (rkaiq) -> VI channel -> hardware JPEG encoder.
 * Frames are only taken when a picture is asked for (see picture.h). */
#ifndef BCL_CAMERA_H
#define BCL_CAMERA_H

int camera_start(void);
void camera_stop(void);

#endif
