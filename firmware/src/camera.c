/* Sensor, ISP, JPEG and H.264 encoder of the RV1103.
 *
 * The Rockchip libraries (librockit, librkaiq) and the sensor tuning files
 * are the camera's own (/oem/usr/lib, /etc/iqfiles); we link against them
 * dynamically and do not ship them. API names and structures as in the
 * Luckfox Pico SDK headers (Apache-2.0). */
#include "camera.h"
#include "overlay.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <rk_aiq_user_api2_imgproc.h>
#include <rk_aiq_user_api2_sysctl.h>

#include "config.h"
#include "log.h"
#include "picture.h"
#include "rk_mpi_mb.h"
#include "rk_mpi_sys.h"
#include "rk_mpi_venc.h"
#include "rk_mpi_vi.h"
#include "video.h"

enum { DEV = 0, PIPE = 0, CHN = 0, JPEG_CHN = 0, VIDEO_CHN = 1 };
enum { FRAME_WAIT_MS = 1000, ENCODE_WAIT_MS = 2000, VIDEO_WAIT_MS = 500, VIDEO_RETRY_S = 5 };

static struct {
	rk_aiq_sys_ctx_t *aiq;
	int sys, dev, chn, jpeg;
} st;

/* The frame pump. The VI channel is bound to nothing, so unless somebody
 * takes its frames, the ISP pipeline stops after its two buffers and auto
 * exposure and white balance stop with it. A thread therefore takes every
 * frame and gives it straight back, and hands one to the encoder when a
 * picture is asked for. */
static pthread_t pump;
static int pump_running;
static atomic_bool pump_stop;
static pthread_mutex_t pump_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pump_cond = PTHREAD_COND_INITIALIZER;
static int want;                    /* a picture is waiting for a frame */
static int have;                    /* handed over, not yet taken */
static VIDEO_FRAME_INFO_S handed;
static atomic_ullong frames;        /* frames seen, for the log */
static pthread_mutex_t overlay_lock = PTHREAD_MUTEX_INITIALIZER;
static char overlay[17];            /* drawn into pictures, "" for none */

unsigned long long camera_frames(void) { return atomic_load(&frames); }

void camera_set_overlay(const char *text)
{
	pthread_mutex_lock(&overlay_lock);
	snprintf(overlay, sizeof(overlay), "%s", text ? text : "");
	pthread_mutex_unlock(&overlay_lock);
}

/* The pairing code into the frame before the encoder reads it. */
static void draw_overlay(VIDEO_FRAME_INFO_S *frame)
{
	char text[sizeof(overlay)];

	pthread_mutex_lock(&overlay_lock);
	memcpy(text, overlay, sizeof(text));
	pthread_mutex_unlock(&overlay_lock);
	if (!text[0])
		return;
	uint8_t *y = RK_MPI_MB_Handle2VirAddr(frame->stVFrame.pMbBlk);
	int stride = (int)frame->stVFrame.u32VirWidth, rows = (int)frame->stVFrame.u32VirHeight;
	if (!y || stride < (int)frame->stVFrame.u32Width || rows < (int)frame->stVFrame.u32Height)
		return;
	overlay_text(y, y + (long)stride * rows, (int)frame->stVFrame.u32Width, (int)frame->stVFrame.u32Height,
		     stride, text);
	RK_MPI_SYS_MmzFlushCache(frame->stVFrame.pMbBlk, RK_FALSE);
}

static XCamReturn on_isp_error(rk_aiq_err_msg_t *msg)
{
	ERR("isp: error %d", msg->err_code);
	return XCAM_RETURN_NO_ERROR;
}

static int isp_up(void)
{
	rk_aiq_static_info_t info;

	memset(&info, 0, sizeof(info));
	if (rk_aiq_uapi2_sysctl_enumStaticMetas(0, &info)) {
		ERR("isp: no sensor");
		return -1;
	}
	LOG("isp: sensor %s", info.sensor_info.sensor_name);
	st.aiq = rk_aiq_uapi2_sysctl_init(info.sensor_info.sensor_name, cfg.iq_dir, on_isp_error, NULL);
	if (!st.aiq) {
		ERR("isp: init failed (tuning files in %s?)", cfg.iq_dir);
		return -1;
	}
	if (rk_aiq_uapi2_sysctl_prepare(st.aiq, 0, 0, RK_AIQ_WORKING_MODE_NORMAL) ||
	    rk_aiq_uapi2_sysctl_start(st.aiq)) {
		ERR("isp: start failed");
		return -1;
	}
	LOG("isp: running");
	if (cfg.flip)
		rk_aiq_uapi2_setMirrorFlip(st.aiq, cfg.flip & 1, (cfg.flip & 2) >> 1, 3);

	return 0;
}

static int vi_up(void)
{
	VI_DEV_ATTR_S dev;
	VI_DEV_BIND_PIPE_S bind;
	VI_CHN_ATTR_S chn;
	RK_S32 ret;

	memset(&dev, 0, sizeof(dev));
	ret = RK_MPI_VI_GetDevAttr(DEV, &dev);
	if (ret == RK_ERR_VI_NOT_CONFIG && (ret = RK_MPI_VI_SetDevAttr(DEV, &dev))) {
		ERR("vi: device attributes 0x%x", ret);
		return -1;
	}
	if (RK_MPI_VI_GetDevIsEnable(DEV) != RK_SUCCESS) {
		if ((ret = RK_MPI_VI_EnableDev(DEV))) {
			ERR("vi: enable device 0x%x", ret);
			return -1;
		}
		memset(&bind, 0, sizeof(bind));
		bind.u32Num = 1;
		bind.PipeId[0] = PIPE;
		if ((ret = RK_MPI_VI_SetDevBindPipe(DEV, &bind))) {
			ERR("vi: bind pipe 0x%x", ret);
			return -1;
		}
	}
	st.dev = 1;

	/* Nothing is bound to the channel: we fetch frames ourselves, so it
	 * needs a user queue (depth). Two ISP buffers keep CMA use low. */
	memset(&chn, 0, sizeof(chn));
	chn.stIspOpt.u32BufCount = 2;
	chn.stIspOpt.enMemoryType = VI_V4L2_MEMORY_TYPE_DMABUF;
	chn.stSize.u32Width = cfg.width;
	chn.stSize.u32Height = cfg.height;
	chn.enPixelFormat = RK_FMT_YUV420SP;
	chn.enCompressMode = COMPRESS_MODE_NONE;
	chn.u32Depth = 1;
	if ((ret = RK_MPI_VI_SetChnAttr(PIPE, CHN, &chn)) || (ret = RK_MPI_VI_EnableChn(PIPE, CHN))) {
		ERR("vi: channel 0x%x", ret);
		return -1;
	}
	st.chn = 1;
	LOG("vi: channel %dx%d enabled", cfg.width, cfg.height);
	return 0;
}

static int jpeg_up(void)
{
	VENC_CHN_ATTR_S attr;
	VENC_JPEG_PARAM_S param;
	VENC_RECV_PIC_PARAM_S recv;
	RK_S32 ret;

	memset(&attr, 0, sizeof(attr));
	attr.stVencAttr.enType = RK_VIDEO_ID_JPEG;
	attr.stVencAttr.enPixelFormat = RK_FMT_YUV420SP;
	attr.stVencAttr.u32PicWidth = cfg.width;
	attr.stVencAttr.u32PicHeight = cfg.height;
	attr.stVencAttr.u32VirWidth = cfg.width;
	attr.stVencAttr.u32VirHeight = cfg.height;
	attr.stVencAttr.u32StreamBufCnt = 1;
	/* JPEGs of this camera are ~80-100 KB at 1080p; half a raw frame leaves
	 * plenty of room for busy scenes at high quality */
	attr.stVencAttr.u32BufSize = cfg.width * cfg.height / 2;
	attr.stVencAttr.enMirror = MIRROR_NONE;
	attr.stVencAttr.stAttrJpege.bSupportDCF = RK_FALSE;
	attr.stVencAttr.stAttrJpege.enReceiveMode = VENC_PIC_RECEIVE_SINGLE;
	if ((ret = RK_MPI_VENC_CreateChn(JPEG_CHN, &attr))) {
		ERR("jpeg: create 0x%x", ret);
		return -1;
	}
	st.jpeg = 1;

	memset(&param, 0, sizeof(param));
	param.u32Qfactor = cfg.still_quality;
	if ((ret = RK_MPI_VENC_SetJpegParam(JPEG_CHN, &param)))
		ERR("jpeg: quality 0x%x (encoder default stays)", ret);

	memset(&recv, 0, sizeof(recv));
	recv.s32RecvPicNum = -1;
	if ((ret = RK_MPI_VENC_StartRecvFrame(JPEG_CHN, &recv))) {
		ERR("jpeg: start 0x%x", ret);
		return -1;
	}
	LOG("jpeg: encoder ready");
	return 0;
}

/* Video. Everything below runs in the pump thread, so the encoder has one
 * owner: it exists only while somebody watches (video.h), which keeps its
 * buffers free for everybody who only wants pictures. */
static struct {
	int up;
	uint64_t retry_at, due, started, encode_us, slowest_us;
	unsigned long long pictures, bytes;
	int memory_logged;
} vid;

/* Free memory for the log: the kernel's and the pool for image buffers. */
static void log_memory(const char *when)
{
	char line[96];
	long avail = -1, cma = -1;
	FILE *f = fopen("/proc/meminfo", "r");

	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		sscanf(line, "MemAvailable: %ld", &avail);
		sscanf(line, "CmaFree: %ld", &cma);
	}
	fclose(f);
	LOG("video: %s, %ld KB memory available, %ld KB CMA free", when, avail, cma);
}

static int video_up(void)
{
	VENC_CHN_ATTR_S attr;
	VENC_CHN_REF_BUF_SHARE_S share;
	VENC_RECV_PIC_PARAM_S recv;
	VENC_H264_VBR_S *rc = &attr.stRcAttr.stH264Vbr;
	RK_S32 ret;

	log_memory("before start");
	memset(&attr, 0, sizeof(attr));
	attr.stVencAttr.enType = RK_VIDEO_ID_AVC;
	attr.stVencAttr.enPixelFormat = RK_FMT_YUV420SP;
	attr.stVencAttr.u32Profile = H264E_PROFILE_MAIN;
	attr.stVencAttr.u32MaxPicWidth = cfg.width;
	attr.stVencAttr.u32MaxPicHeight = cfg.height;
	attr.stVencAttr.u32PicWidth = cfg.width;
	attr.stVencAttr.u32PicHeight = cfg.height;
	attr.stVencAttr.u32VirWidth = cfg.width;
	attr.stVencAttr.u32VirHeight = cfg.height;
	attr.stVencAttr.u32StreamBufCnt = 2;
	attr.stVencAttr.u32BufSize = cfg.width * cfg.height / 2;
	attr.stVencAttr.enMirror = MIRROR_NONE;
	attr.stRcAttr.enRcMode = VENC_RC_MODE_H264VBR;
	rc->u32Gop = 2 * cfg.rtsp_fps; /* a key frame every two seconds */
	rc->u32SrcFrameRateNum = rc->fr32DstFrameRateNum = cfg.rtsp_fps;
	rc->u32SrcFrameRateDen = rc->fr32DstFrameRateDen = 1;
	rc->u32BitRate = cfg.rtsp_kbps;
	rc->u32MaxBitRate = cfg.rtsp_kbps * 3 / 2;
	rc->u32MinBitRate = cfg.rtsp_kbps / 4;
	rc->u32StatTime = 3;
	attr.stGopAttr.enGopMode = VENC_GOPMODE_NORMALP;
	if ((ret = RK_MPI_VENC_CreateChn(VIDEO_CHN, &attr))) {
		ERR("video: create 0x%x", ret);
		return -1;
	}
	/* reference and reconstructed picture in one buffer: saves memory */
	memset(&share, 0, sizeof(share));
	share.bEnable = RK_TRUE;
	if ((ret = RK_MPI_VENC_SetChnRefBufShareAttr(VIDEO_CHN, &share)))
		ERR("video: shared reference buffer 0x%x (goes on without)", ret);
	memset(&recv, 0, sizeof(recv));
	recv.s32RecvPicNum = -1;
	if ((ret = RK_MPI_VENC_StartRecvFrame(VIDEO_CHN, &recv))) {
		ERR("video: start 0x%x", ret);
		RK_MPI_VENC_DestroyChn(VIDEO_CHN);
		return -1;
	}
	memset(&vid, 0, sizeof(vid));
	vid.up = 1;
	vid.started = now_us();
	LOG("video: encoder on, %dx%d, %d frames/s, %d kbit/s", cfg.width, cfg.height, cfg.rtsp_fps, cfg.rtsp_kbps);
	return 0;
}

static void video_down(void)
{
	uint64_t s = (now_us() - vid.started) / 1000000u;

	if (!vid.up)
		return;
	vid.up = 0;
	RK_MPI_VENC_StopRecvFrame(VIDEO_CHN);
	RK_MPI_VENC_DestroyChn(VIDEO_CHN);
	LOG("video: encoder off after %llu s: %llu frames, %llu kbit/s, %llu ms per frame, slowest %llu ms",
	    (unsigned long long)s, vid.pictures, s ? vid.bytes * 8 / 1000 / s : 0,
	    vid.pictures ? vid.encode_us / 1000 / vid.pictures : 0, (unsigned long long)(vid.slowest_us / 1000));
	log_memory("after stop");
}

static void video_frame_in(const VIDEO_FRAME_INFO_S *frame, uint64_t taken)
{
	VENC_STREAM_S stream;
	VENC_PACK_S pack;
	uint64_t every = 1000000u / (unsigned)cfg.rtsp_fps, took;
	RK_S32 ret;

	if (!video_wanted()) {
		video_down();
		return;
	}
	if (!vid.up) {
		if (taken < vid.retry_at)
			return;
		if (video_up()) {
			vid.retry_at = taken + VIDEO_RETRY_S * 1000000ull;
			video_failed();
			return;
		}
	}
	/* rtsp_fps out of the sensor's 30: frames that come too early are left out */
	if (taken + every / 4 < vid.due)
		return;
	vid.due = vid.due + every > taken ? vid.due + every : taken + every;

	if (video_take_key_request() && vid.pictures)
		RK_MPI_VENC_RequestIDR(VIDEO_CHN, RK_TRUE);
	if ((ret = RK_MPI_VENC_SendFrame(VIDEO_CHN, frame, VIDEO_WAIT_MS))) {
		ERR("video: send 0x%x", ret);
		video_down();
		vid.retry_at = taken + VIDEO_RETRY_S * 1000000ull;
		return;
	}
	memset(&stream, 0, sizeof(stream));
	memset(&pack, 0, sizeof(pack));
	stream.pstPack = &pack;
	/* the encoder reads the frame until the stream is out */
	if ((ret = RK_MPI_VENC_GetStream(VIDEO_CHN, &stream, VIDEO_WAIT_MS))) {
		ERR("video: encode 0x%x", ret);
		video_down();
		vid.retry_at = taken + VIDEO_RETRY_S * 1000000ull;
		return;
	}
	const void *data = RK_MPI_MB_Handle2VirAddr(pack.pMbBlk);
	if (data)
		video_publish(data, pack.u32Len, taken);
	RK_MPI_VENC_ReleaseStream(VIDEO_CHN, &stream);
	took = now_us() - taken;
	vid.pictures++;
	vid.bytes += pack.u32Len;
	vid.encode_us += took;
	if (took > vid.slowest_us)
		vid.slowest_us = took;
	if (!vid.memory_logged && now_us() - vid.started > 10 * 1000000ull) {
		vid.memory_logged = 1;
		log_memory("running for 10 s");
	}
}

/* Daylight tuning, once frames flow. The IQ file's scene "normal" has the
 * sub-scenes "day" (colour) and "gray" (black and white for the IR night
 * mode). Run in a thread of its own, after the pump has started: a vendor
 * call that waits for the image pipeline then cannot hold up the start, and
 * the log shows where it stopped. */
static void *tuning_thread(void *arg)
{
	opMode_t wb = OP_INVAL;
	int ret;

	(void)arg;
	for (int i = 0; i < 50 && atomic_load(&frames) < 30 && !atomic_load(&pump_stop); i++)
		usleep(100 * 1000);
	if (atomic_load(&pump_stop))
		return NULL;
	LOG("isp: %llu frames so far, switching to scene normal/day", atomic_load(&frames));
	ret = rk_aiq_uapi2_sysctl_switch_scene(st.aiq, "normal", "day");
	if (ret)
		ERR("isp: scene normal/day not set (%d)", ret);
	else
		LOG("isp: scene normal/day");
	if (rk_aiq_uapi2_getWBMode(st.aiq, &wb) == XCAM_RETURN_NO_ERROR)
		LOG("isp: white balance mode %d (0 = auto)", (int)wb);
	if (wb != OP_AUTO && wb != OP_INVAL && rk_aiq_uapi2_setWBMode(st.aiq, OP_AUTO) == XCAM_RETURN_NO_ERROR)
		LOG("isp: white balance set to auto");
	return NULL;
}

static void *pump_loop(void *arg)
{
	uint64_t since = now_us();
	unsigned long long counted = 0;
	int first = 1;

	(void)arg;
	while (!atomic_load(&pump_stop)) {
		/* the frame rate in the log: after one minute, then every hour */
		uint64_t t = now_us();
		if (t - since >= (first ? 60u : 3600u) * 1000000ull) {
			unsigned long long n = atomic_load(&frames);
			LOG("camera: %.1f frames/s", (double)(n - counted) * 1e6 / (double)(t - since));
			counted = n;
			since = t;
			first = 0;
		}
		VIDEO_FRAME_INFO_S f;

		memset(&f, 0, sizeof(f));
		if (RK_MPI_VI_GetChnFrame(PIPE, CHN, &f, 200) != RK_SUCCESS)
			continue;
		atomic_fetch_add(&frames, 1);
		/* before the frame goes to the JPEG encoder, which may draw into it */
		if (cfg.rtsp)
			video_frame_in(&f, now_us());
		pthread_mutex_lock(&pump_lock);
		if (want && !have) {
			handed = f;
			have = 1;
			want = 0;
			pthread_cond_broadcast(&pump_cond);
			pthread_mutex_unlock(&pump_lock);
			continue;
		}
		pthread_mutex_unlock(&pump_lock);
		RK_MPI_VI_ReleaseChnFrame(PIPE, CHN, &f);
	}
	video_down();
	return NULL;
}

/* The next frame from the pump, or -1 after FRAME_WAIT_MS. Only one caller
 * at a time (picture.c encodes one picture at a time). */
static int next_frame(VIDEO_FRAME_INFO_S *frame)
{
	struct timespec until;
	int ok = -1;

	clock_gettime(CLOCK_REALTIME, &until);
	until.tv_sec += FRAME_WAIT_MS / 1000;
	until.tv_nsec += (long)(FRAME_WAIT_MS % 1000) * 1000000L;
	if (until.tv_nsec >= 1000000000L) {
		until.tv_sec++;
		until.tv_nsec -= 1000000000L;
	}
	pthread_mutex_lock(&pump_lock);
	want = 1;
	while (!have)
		if (pthread_cond_timedwait(&pump_cond, &pump_lock, &until))
			break;
	if (have) {
		*frame = handed;
		have = 0;
		ok = 0;
	}
	want = 0;
	pthread_mutex_unlock(&pump_lock);
	return ok;
}

static struct picture *encode_one(void)
{
	VIDEO_FRAME_INFO_S frame;
	VENC_STREAM_S stream;
	VENC_PACK_S pack;
	struct picture *p = NULL;
	uint64_t t0 = now_us(), taken;
	RK_S32 ret;

	if (next_frame(&frame)) {
		ERR("jpeg: no frame within %d ms (frames so far: %llu)", FRAME_WAIT_MS, atomic_load(&frames));
		return NULL;
	}
	taken = now_us();
	draw_overlay(&frame);
	ret = RK_MPI_VENC_SendFrame(JPEG_CHN, &frame, ENCODE_WAIT_MS);
	if (ret) {
		RK_MPI_VI_ReleaseChnFrame(PIPE, CHN, &frame);
		ERR("jpeg: send 0x%x", ret);
		return NULL;
	}
	memset(&stream, 0, sizeof(stream));
	memset(&pack, 0, sizeof(pack));
	stream.pstPack = &pack;
	ret = RK_MPI_VENC_GetStream(JPEG_CHN, &stream, ENCODE_WAIT_MS);
	/* the encoder reads the frame until the stream is out */
	RK_MPI_VI_ReleaseChnFrame(PIPE, CHN, &frame);
	if (ret) {
		ERR("jpeg: encode 0x%x", ret);
		return NULL;
	}

	const void *data = RK_MPI_MB_Handle2VirAddr(pack.pMbBlk);
	if (data && pack.u32Len > 0 && (p = picture_alloc(pack.u32Len))) {
		memcpy(p->data, data, pack.u32Len);
		p->taken_us = taken;
	}
	RK_MPI_VENC_ReleaseStream(JPEG_CHN, &stream);
	if (p)
		LOG("jpeg: %zu bytes in %llu ms", p->len, (unsigned long long)((now_us() - t0) / 1000));
	else
		ERR("jpeg: empty picture or out of memory");
	return p;
}

int camera_start(void)
{
	if (RK_MPI_SYS_Init() != RK_SUCCESS) {
		ERR("mpi: init failed");
		return -1;
	}
	st.sys = 1;
	if (isp_up() || vi_up() || jpeg_up())
		return -1;
	atomic_store(&pump_stop, false);
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, 128 * 1024);
	pump_running = !pthread_create(&pump, &attr, pump_loop, NULL);
	if (pump_running) {
		pthread_t tuning;
		if (!pthread_create(&tuning, &attr, tuning_thread, NULL))
			pthread_detach(tuning);
		else
			ERR("isp: tuning thread");
	}
	pthread_attr_destroy(&attr);
	if (!pump_running) {
		ERR("camera: frame thread");
		return -1;
	}
	picture_setup(encode_one, (unsigned)cfg.still_min_interval);
	LOG("camera: %dx%d, JPEG quality %d", cfg.width, cfg.height, cfg.still_quality);
	return 0;
}

void camera_stop(void)
{
	picture_setup(NULL, 0);
	picture_reset();
	atomic_store(&pump_stop, true);
	if (pump_running)
		pthread_join(pump, NULL);
	pump_running = 0;
	if (have) {
		RK_MPI_VI_ReleaseChnFrame(PIPE, CHN, &handed);
		have = 0;
	}
	if (st.jpeg) {
		RK_MPI_VENC_StopRecvFrame(JPEG_CHN);
		RK_MPI_VENC_DestroyChn(JPEG_CHN);
	}
	if (st.chn)
		RK_MPI_VI_DisableChn(PIPE, CHN);
	if (st.dev)
		RK_MPI_VI_DisableDev(DEV);
	if (st.aiq) {
		rk_aiq_uapi2_sysctl_stop(st.aiq, false);
		rk_aiq_uapi2_sysctl_deinit(st.aiq);
	}
	if (st.sys)
		RK_MPI_SYS_Exit();
	memset(&st, 0, sizeof(st));
}
