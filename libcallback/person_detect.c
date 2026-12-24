#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <time.h>
#include <dlfcn.h>
#include <pthread.h>

// Stops the camera's own person detection (PERSONDET_DISABLE in hack.ini, "personDet on|off" command).
//
// iCamera_app (persondet/algo_ivs_persondet.c) runs a neural-net person detector from libperson_tracker_inf.so
// on an IVS channel of libimp: Person_TrackerInterfaceInit returns the IVS handler, IMP_IVS_CreateChn and
// IMP_IVS_RegisterChn bind it to the frame source, and video_alarm_thread starts it with IMP_IVS_StartRecvPic and
// reads the results with IMP_IVS_PollingResult / GetResult / ReleaseResult. On an AtomSwing it takes 17-19% of
// the CPU (thread "IVS(5)-ivs_proc") even with the motion alarm, the person detection and the tracking all off
// in the app. It is not needed when an NVR does the detection.
// The motion alarm and the green frame of an AtomSwing come from its results too, so they stop with it.
//
// While disabled (and started by the app), the real channel does not run, and the polls of video_alarm_thread get
// an empty result (count 0 = nobody in view) every POLL_INTERVAL_MS, which is the same branch the app takes for an
// empty scene, so its state machine keeps running without errors. In every other case the calls go to libimp.
// The channel is found by its handler, so nothing else on IVS is touched.
//
// The real IMP_IVS_StartRecvPic / StopRecvPic are only called from the app's own IVS calls (StartRecvPic,
// StopRecvPic, PollingResult), never from the command thread: "personDet on|off" only changes Disabled and the
// polling thread applies it at its next poll, so a channel is never stopped under a PollingResult that waits on it.
// Each poll records whether it was real or fake, and the GetResult that follows uses the same mode.
//
// Thinning (MOTION_FRAME_SKIP in hack.ini, "motionSkip <n>" command, see motion_skip.c): the detector gets 1 of n
// frames, because the motion alarm of an AtomSwing comes from it and not from the detection that motion_skip.c thins.
// The IVS thread of libimp calls processAsync of the handler for each frame that comes while it is idle. The handler
// owns the frame and gives it back with IMP_IVS_ReleaseData. The return value is 0: a result is ready, > 0: no result
// for this frame, < 0: error, the IVS thread ends. So a frame is dropped by releasing it and returning 1.

#ifndef LIBIMP_PATH
#define LIBIMP_PATH        "/system/lib/libimp.so"
#endif
#ifndef PERSONDET_LIB_PATH
#define PERSONDET_LIB_PATH "/system/lib/libperson_tracker_inf.so"
#endif
#ifndef HACK_INI
#define HACK_INI           "/tmp/hack.ini"
#endif
#define POLL_INTERVAL_MS   500
#define FAKE_RESULT_SIZE   4096  // the app reads up to offset 996 of the result

// the head of IMPFrameInfo and of IMPIVSInterface of libimp
typedef struct {
  int index;
  int poolIdx;
  unsigned int width;
  unsigned int height;
  int pixfmt;
  unsigned int size;
  unsigned int phyAddr;
  void *virAddr;
} IvsFrame;

typedef struct {
  void *param;
  int paramSize;
  int pixfmt;
  int (*init)(void *handler);
  void (*exit)(void *handler);
  int (*preProcessSync)(void *handler, IvsFrame *frame);
  int (*processAsync)(void *handler, IvsFrame *frame);
} IvsInterface;

extern int MotionFrameSkip(); // motion_skip.c

static void *(*real_Person_TrackerInterfaceInit)(void *param);
static int (*real_processAsync)(void *handler, IvsFrame *frame);
static int (*real_IMP_IVS_ReleaseData)(void *vaddr);
static int (*real_IMP_IVS_CreateChn)(int chn, void *handler);
static int (*real_IMP_IVS_DestroyChn)(int chn);
static int (*real_IMP_IVS_StartRecvPic)(int chn);
static int (*real_IMP_IVS_StopRecvPic)(int chn);
static int (*real_IMP_IVS_PollingResult)(int chn, int timeout);
static int (*real_IMP_IVS_GetResult)(int chn, void **result);
static int (*real_IMP_IVS_ReleaseResult)(int chn, void *result);

static pthread_mutex_t PersonDetMutex = PTHREAD_MUTEX_INITIALIZER;
static void *PersonDetHandler = NULL;
static int PersonDetChn = -1;     // IVS channel of the person detector, -1 until it is created
static int Disabled = -1;         // -1: not read from hack.ini yet
static int AppStarted = 0;        // the app wants the channel running
static int Running = 0;           // the real channel receives frames
static int FakePoll = 0;          // the last PollingResult of the channel was answered with a fake result
static long long NextFakeMs = 0;  // when the next fake result is ready (CLOCK_MONOTONIC)
static unsigned int DetFrames = 0; // frames that the IVS thread took
static unsigned int FakeResult[FAKE_RESULT_SIZE / sizeof(unsigned int)];

static void __attribute ((constructor)) person_detect_init(void) {

  void *imp = dlopen(LIBIMP_PATH, RTLD_LAZY);
  real_IMP_IVS_CreateChn = dlsym(imp, "IMP_IVS_CreateChn");
  real_IMP_IVS_DestroyChn = dlsym(imp, "IMP_IVS_DestroyChn");
  real_IMP_IVS_StartRecvPic = dlsym(imp, "IMP_IVS_StartRecvPic");
  real_IMP_IVS_StopRecvPic = dlsym(imp, "IMP_IVS_StopRecvPic");
  real_IMP_IVS_PollingResult = dlsym(imp, "IMP_IVS_PollingResult");
  real_IMP_IVS_GetResult = dlsym(imp, "IMP_IVS_GetResult");
  real_IMP_IVS_ReleaseResult = dlsym(imp, "IMP_IVS_ReleaseResult");
  real_IMP_IVS_ReleaseData = dlsym(imp, "IMP_IVS_ReleaseData");
}

static long long NowMs() {

  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int GetDisabled() {

  FILE *fp = fopen(HACK_INI, "r");
  if(!fp) return 0;
  char buf[256];
  int disabled = 0;
  while(fgets(buf, sizeof(buf), fp)) {
    if(!strncmp(buf, "PERSONDET_DISABLE=", 18)) {
      disabled = !strncmp(buf + 18, "on", 2);
      break;
    }
  }
  fclose(fp);
  return disabled;
}

// on the IVS thread
static int DetProcessAsync(void *handler, IvsFrame *frame) {

  if(frame && (DetFrames++ % MotionFrameSkip())) {
    real_IMP_IVS_ReleaseData(frame->virAddr);
    return 1;
  }
  return real_processAsync(handler, frame);
}

// with the mutex held: start or stop the real channel so that it matches AppStarted and Disabled
static int Apply(int chn) {

  if(Disabled < 0) Disabled = GetDisabled();
  int ret = 0;
  if(AppStarted && !Disabled && !Running) {
    ret = real_IMP_IVS_StartRecvPic(chn);
    if(!ret) Running = 1;
    fprintf(stderr, "[personDet] %s\n", ret ? "start failed" : "running");
  } else if(Running && (!AppStarted || Disabled)) {
    ret = real_IMP_IVS_StopRecvPic(chn);
    Running = 0;
    if(AppStarted) fprintf(stderr, "[personDet] stopped by PERSONDET_DISABLE\n");
  }
  return ret;
}

static void ResetChannel() {

  PersonDetChn = -1;
  AppStarted = 0;
  Running = 0;
  FakePoll = 0;
}

// only the models that have the person detector load libperson_tracker_inf.so, so it is looked up on the first call
void *Person_TrackerInterfaceInit(void *param) {

  if(!real_Person_TrackerInterfaceInit) {
    void *lib = dlopen(PERSONDET_LIB_PATH, RTLD_LAZY);
    if(lib) real_Person_TrackerInterfaceInit = dlsym(lib, "Person_TrackerInterfaceInit");
  }
  if(!real_Person_TrackerInterfaceInit) return NULL;
  void *handler = real_Person_TrackerInterfaceInit(param);
  PersonDetHandler = handler;
  IvsInterface *interface = handler;
  if(interface && interface->processAsync && real_IMP_IVS_ReleaseData) {
    real_processAsync = interface->processAsync;
    interface->processAsync = DetProcessAsync;
    fprintf(stderr, "[personDet] 1/%d frames\n", MotionFrameSkip());
  }
  return handler;
}

int IMP_IVS_CreateChn(int chn, void *handler) {

  if(!real_IMP_IVS_CreateChn) return -1;
  int ret = real_IMP_IVS_CreateChn(chn, handler);
  if(ret) return ret;
  pthread_mutex_lock(&PersonDetMutex);
  if(handler && (handler == PersonDetHandler)) {
    ResetChannel();
    PersonDetChn = chn;
    fprintf(stderr, "[personDet] person detection is IVS chn%d\n", chn);
  } else if(chn == PersonDetChn) {
    ResetChannel(); // the channel number now belongs to another algorithm
  }
  pthread_mutex_unlock(&PersonDetMutex);
  return ret;
}

int IMP_IVS_DestroyChn(int chn) {

  if(!real_IMP_IVS_DestroyChn) return -1;
  pthread_mutex_lock(&PersonDetMutex);
  if(chn == PersonDetChn) ResetChannel();
  pthread_mutex_unlock(&PersonDetMutex);
  return real_IMP_IVS_DestroyChn(chn);
}

int IMP_IVS_StartRecvPic(int chn) {

  if(!real_IMP_IVS_StartRecvPic) return -1;
  pthread_mutex_lock(&PersonDetMutex);
  if(chn != PersonDetChn) {
    pthread_mutex_unlock(&PersonDetMutex);
    return real_IMP_IVS_StartRecvPic(chn);
  }
  AppStarted = 1;
  int ret = Apply(chn);
  if(ret) AppStarted = 0; // the real start failed: report it, as without this hook
  else if(Disabled) fprintf(stderr, "[personDet] not started (PERSONDET_DISABLE)\n");
  pthread_mutex_unlock(&PersonDetMutex);
  return ret;
}

int IMP_IVS_StopRecvPic(int chn) {

  if(!real_IMP_IVS_StopRecvPic) return -1;
  pthread_mutex_lock(&PersonDetMutex);
  if(chn != PersonDetChn) {
    pthread_mutex_unlock(&PersonDetMutex);
    return real_IMP_IVS_StopRecvPic(chn);
  }
  AppStarted = 0;
  int ret = Apply(chn);
  FakePoll = 0;
  pthread_mutex_unlock(&PersonDetMutex);
  return ret;
}

int IMP_IVS_PollingResult(int chn, int timeout) {

  if(!real_IMP_IVS_PollingResult) return -1;
  pthread_mutex_lock(&PersonDetMutex);
  if(chn != PersonDetChn) {
    pthread_mutex_unlock(&PersonDetMutex);
    return real_IMP_IVS_PollingResult(chn, timeout);
  }
  Apply(chn); // a "personDet on|off" since the last poll takes effect here, on the polling thread
  int fake = AppStarted && Disabled;
  FakePoll = fake;
  pthread_mutex_unlock(&PersonDetMutex);
  if(!fake) return real_IMP_IVS_PollingResult(chn, timeout);

  // disabled: an empty result is ready every POLL_INTERVAL_MS; the timeout is honoured, 0 does not block
  long long now = NowMs();
  long long wait = NextFakeMs - now;
  if(wait > 0) {
    if((timeout >= 0) && (timeout < wait)) {
      if(timeout > 0) usleep(timeout * 1000);
      return -1; // timeout, like the real function with no result ready
    }
    usleep(wait * 1000);
  }
  NextFakeMs = NowMs() + POLL_INTERVAL_MS;
  return 0;
}

int IMP_IVS_GetResult(int chn, void **result) {

  if(!real_IMP_IVS_GetResult) return -1;
  pthread_mutex_lock(&PersonDetMutex);
  int fake = (chn == PersonDetChn) && FakePoll;
  pthread_mutex_unlock(&PersonDetMutex);
  if(!fake) return real_IMP_IVS_GetResult(chn, result);
  memset(FakeResult, 0, sizeof(FakeResult));
  *result = FakeResult;
  return 0;
}

int IMP_IVS_ReleaseResult(int chn, void *result) {

  if(!real_IMP_IVS_ReleaseResult) return -1;
  if(result == FakeResult) return 0;
  return real_IMP_IVS_ReleaseResult(chn, result);
}

// personDet [on|off] : "<on|off> <running|stopped|not started>"
// on/off is the setting, the second word is the real channel: running, stopped (by the setting, or the app stopped
// it) or not started (the app has not started the channel yet). The setting is applied at the app's next poll.
char *PersonDet(int fd, char *tokenPtr) {

  char *p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  int disable = -1;
  if(p) {
    if(!strcasecmp(p, "on")) {
      disable = 0;
    } else if(!strcasecmp(p, "off")) {
      disable = 1;
    } else {
      return "error";
    }
  }
  pthread_mutex_lock(&PersonDetMutex);
  if(PersonDetChn < 0) {
    pthread_mutex_unlock(&PersonDetMutex);
    return "error : not hooked";
  }
  if(disable >= 0) {
    Disabled = disable;
    fprintf(stderr, "[personDet] set %s\n", disable ? "off" : "on");
  }
  if(Disabled < 0) Disabled = GetDisabled();
  char *res;
  if(Disabled) {
    res = Running ? "off running" : AppStarted ? "off stopped" : "off not started";
  } else {
    res = Running ? "on running" : AppStarted ? "on stopped" : "on not started";
  }
  pthread_mutex_unlock(&PersonDetMutex);
  return res;
}
