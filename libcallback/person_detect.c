#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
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
// When disabled, the channel is never started (or is stopped), and the polls of video_alarm_thread get an empty
// result (count 0 = nobody in view) every POLL_INTERVAL_MS, which is the same branch the app takes for an empty
// scene, so its state machine keeps running without errors.
// The channel is found by its handler, so nothing else on IVS is touched.

#define HACK_INI          "/tmp/hack.ini"
#define POLL_INTERVAL_MS  500
#define FAKE_RESULT_SIZE  4096  // the app reads up to offset 996 of the result

static void *(*real_Person_TrackerInterfaceInit)(void *param);
static int (*real_IMP_IVS_CreateChn)(int chn, void *handler);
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
static int Running = 0;           // the channel really receives frames
static unsigned int FakeResult[FAKE_RESULT_SIZE / sizeof(unsigned int)];

static void __attribute ((constructor)) person_detect_init(void) {

  void *imp = dlopen("/system/lib/libimp.so", RTLD_LAZY);
  real_IMP_IVS_CreateChn = dlsym(imp, "IMP_IVS_CreateChn");
  real_IMP_IVS_StartRecvPic = dlsym(imp, "IMP_IVS_StartRecvPic");
  real_IMP_IVS_StopRecvPic = dlsym(imp, "IMP_IVS_StopRecvPic");
  real_IMP_IVS_PollingResult = dlsym(imp, "IMP_IVS_PollingResult");
  real_IMP_IVS_GetResult = dlsym(imp, "IMP_IVS_GetResult");
  real_IMP_IVS_ReleaseResult = dlsym(imp, "IMP_IVS_ReleaseResult");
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

// only the models that have the person detector load libperson_tracker_inf.so, so it is looked up on the first call
void *Person_TrackerInterfaceInit(void *param) {

  if(!real_Person_TrackerInterfaceInit) {
    void *lib = dlopen("/system/lib/libperson_tracker_inf.so", RTLD_LAZY);
    if(lib) real_Person_TrackerInterfaceInit = dlsym(lib, "Person_TrackerInterfaceInit");
  }
  if(!real_Person_TrackerInterfaceInit) return NULL;
  void *handler = real_Person_TrackerInterfaceInit(param);
  PersonDetHandler = handler;
  return handler;
}

int IMP_IVS_CreateChn(int chn, void *handler) {

  if(!real_IMP_IVS_CreateChn) return -1;
  int ret = real_IMP_IVS_CreateChn(chn, handler);
  if(!ret && handler && (handler == PersonDetHandler)) {
    PersonDetChn = chn;
    fprintf(stderr, "[personDet] person detection is IVS chn%d\n", chn);
  }
  return ret;
}

int IMP_IVS_StartRecvPic(int chn) {

  if(!real_IMP_IVS_StartRecvPic) return -1;
  if(chn != PersonDetChn) return real_IMP_IVS_StartRecvPic(chn);

  pthread_mutex_lock(&PersonDetMutex);
  if(Disabled < 0) Disabled = GetDisabled();
  AppStarted = 1;
  int ret = 0;
  if(!Disabled && !Running) {
    ret = real_IMP_IVS_StartRecvPic(chn);
    if(!ret) Running = 1;
  }
  pthread_mutex_unlock(&PersonDetMutex);
  fprintf(stderr, "[personDet] start: %s\n", Running ? "running" : "stopped by PERSONDET_DISABLE");
  return ret;
}

int IMP_IVS_StopRecvPic(int chn) {

  if(!real_IMP_IVS_StopRecvPic) return -1;
  if(chn != PersonDetChn) return real_IMP_IVS_StopRecvPic(chn);

  pthread_mutex_lock(&PersonDetMutex);
  AppStarted = 0;
  int ret = 0;
  if(Running) {
    ret = real_IMP_IVS_StopRecvPic(chn);
    Running = 0;
  }
  pthread_mutex_unlock(&PersonDetMutex);
  return ret;
}

int IMP_IVS_PollingResult(int chn, int timeout) {

  if(!real_IMP_IVS_PollingResult) return -1;
  if((chn != PersonDetChn) || Running) return real_IMP_IVS_PollingResult(chn, timeout);
  // stopped: an empty result is ready every POLL_INTERVAL_MS
  int wait = POLL_INTERVAL_MS;
  if((timeout >= 0) && (timeout < wait)) wait = timeout;
  usleep(wait * 1000);
  return 0;
}

int IMP_IVS_GetResult(int chn, void **result) {

  if(!real_IMP_IVS_GetResult) return -1;
  if((chn != PersonDetChn) || Running) return real_IMP_IVS_GetResult(chn, result);
  memset(FakeResult, 0, sizeof(FakeResult));
  *result = FakeResult;
  return 0;
}

int IMP_IVS_ReleaseResult(int chn, void *result) {

  if(!real_IMP_IVS_ReleaseResult) return -1;
  // a result taken just before the channel was stopped is still a real one
  if(result == FakeResult) return 0;
  return real_IMP_IVS_ReleaseResult(chn, result);
}

char *PersonDet(int fd, char *tokenPtr) {

  char *p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  if(PersonDetChn < 0) return "error : not hooked";
  if(p) {
    int disable;
    if(!strcasecmp(p, "on")) {
      disable = 0;
    } else if(!strcasecmp(p, "off")) {
      disable = 1;
    } else {
      return "error";
    }
    pthread_mutex_lock(&PersonDetMutex);
    Disabled = disable;
    // the command thread and video_alarm_thread may race here only at a toggle; at worst one poll fails
    if(disable && Running) {
      real_IMP_IVS_StopRecvPic(PersonDetChn);
      Running = 0;
    } else if(!disable && AppStarted && !Running) {
      if(!real_IMP_IVS_StartRecvPic(PersonDetChn)) Running = 1;
    }
    pthread_mutex_unlock(&PersonDetMutex);
    fprintf(stderr, "[personDet] %s\n", disable ? "stopped" : "enabled");
  }
  pthread_mutex_lock(&PersonDetMutex);
  if(Disabled < 0) Disabled = GetDisabled();
  int disabled = Disabled;
  pthread_mutex_unlock(&PersonDetMutex);
  return disabled ? "off" : "on";
}
