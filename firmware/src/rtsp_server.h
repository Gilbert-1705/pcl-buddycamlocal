/* rtsp://<camera>:<rtsp_port>/video, H.264 over RTP inside the RTSP connection. */
#ifndef BCL_RTSP_SERVER_H
#define BCL_RTSP_SERVER_H

int rtsp_server_start(void);
void rtsp_server_stop(void);

#endif
