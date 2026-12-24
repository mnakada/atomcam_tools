#include <stdio.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <string.h>

// Thinning of the frames for the motion detection (MOTION_FRAME_SKIP in hack.ini, "motionSkip <n>" command).
//
// iCamera_app registers motion_yuv_frame_handle_cb for the YUV frames of ch1 (640x360) with
// local_sdk_video_set_yuv_frame_callback. The callback copies the Y plane into the motion buffer and
// counts the frames, and video_alarm_thread runs the motion detection (ViBe background subtraction
// on all the pixels) each time 3 new frames have come. At 28fps this is about 8 times a second and
// takes about a quarter of the CPU.
// The callback is wrapped here and only 1 of n frames is passed to it, so the detection runs n times less often.
// liblocalsdk keeps a list of callbacks for each channel, and iCamera_app adds another one to ch1 when it
// connects to the cloud. Only the first one (motion_yuv_frame_handle_cb from video_alarm_init at boot) is
// wrapped; the others are registered as they are.
// video_alarm_thread waits about 0.8 seconds for the 3 frames and then logs a timeout, so n is up to 4
// (3 frames in 0.43 seconds at 28fps).
// On an AtomSwing the motion alarm comes from the person detector instead, and person_detect.c thins it by the same n.

#define HACK_INI         "/tmp/hack.ini"
#define MOTION_CH        1
#define FRAME_SKIP_MAX   4

typedef int (*YuvFrameCallback)(void *frame);

static int (*real_local_sdk_video_set_yuv_frame_callback)(int ch, YuvFrameCallback callback);
static YuvFrameCallback MotionCallback = NULL;
static int FrameSkip = 0; // 0: not read from hack.ini yet
static unsigned int FrameCount = 0;

static void __attribute ((constructor)) motion_skip_init(void) {

  real_local_sdk_video_set_yuv_frame_callback = dlsym(dlopen("/system/lib/liblocalsdk.so", RTLD_LAZY), "local_sdk_video_set_yuv_frame_callback");
}

static int GetFrameSkip() {

  FILE *fp = fopen(HACK_INI, "r");
  if(!fp) return 1;
  char buf[256];
  int skip = 1;
  while(fgets(buf, sizeof(buf), fp)) {
    if(!strncmp(buf, "MOTION_FRAME_SKIP=", 18)) {
      skip = atoi(buf + 18);
      break;
    }
  }
  fclose(fp);
  return ((skip >= 1) && (skip <= FRAME_SKIP_MAX)) ? skip : 1;
}

// 1 of how many frames is used, also for person_detect.c
int MotionFrameSkip() {

  if(!FrameSkip) FrameSkip = GetFrameSkip();
  return FrameSkip;
}

static int MotionFrameCallback(void *frame) {

  YuvFrameCallback callback = MotionCallback;
  if(!callback) return 0;
  int skip = MotionFrameSkip();
  if((skip > 1) && (FrameCount++ % skip)) return 0;
  return callback(frame);
}

int local_sdk_video_set_yuv_frame_callback(int ch, YuvFrameCallback callback) {

  if(!real_local_sdk_video_set_yuv_frame_callback) return -1;
  if((ch != MOTION_CH) || !callback) return real_local_sdk_video_set_yuv_frame_callback(ch, callback);
  if(MotionCallback && (callback != MotionCallback)) {
    fprintf(stderr, "[motionSkip] ch%d another callback %p: not thinned\n", ch, callback);
    return real_local_sdk_video_set_yuv_frame_callback(ch, callback);
  }

  MotionCallback = callback;
  fprintf(stderr, "[motionSkip] ch%d 1/%d frames\n", ch, MotionFrameSkip());
  return real_local_sdk_video_set_yuv_frame_callback(ch, MotionFrameCallback);
}

char *MotionSkip(int fd, char *tokenPtr) {

  static char res[16];
  char *p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  if(p) {
    int skip = atoi(p);
    if((skip < 1) || (skip > FRAME_SKIP_MAX)) return "error";
    FrameSkip = skip;
    fprintf(stderr, "[motionSkip] 1/%d frames\n", FrameSkip);
  }
  if(!MotionCallback) return "error : not hooked";
  snprintf(res, sizeof(res), "%d", MotionFrameSkip());
  return res;
}
