#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

extern char CommandResBuf[];

extern int local_sdk_motor_get_position(float *step,float *angle);
extern int local_sdk_motor_move_abs_angle(float pan, float tilt, int speed, void (*done)(float a, float b), void (*canceled)(void), int mode);
extern int local_sdk_motor_move_rel_angle(float pan, float tilt, int speed, void (*done)(float a, float b), void (*canceled)(void), int mode);
extern int local_sdk_motor_move(int h, int v, int speed, void (*done)(float a, float b), void (*canceled)(void), int mode);
extern int local_sdk_motor_stop(void (*done)(float a, float b), void (*canceled)(void), int mode);
extern int IMP_ISP_Tuning_GetISPHflip(int *pmode);
extern int IMP_ISP_Tuning_GetISPVflip(int *pmode);
extern void CommandResponse(int fd, const char *res);
extern int swing;

int MotorFd = -1;
int LastPri = 3;
static volatile int ContMoving = 0;
static float ContLastPan, ContLastTilt;
static struct timeval ContLastChange;
struct timeval MotorLastMovedTime = { 0, 0 };

static void motor_cont_canceled();

// the running task of liblocalsdk_motor.so. state <= 0: none
struct MotorTaskSt {
  int state;
  int priority;
  void (*done)(float a, float b);
  void (*canceled)(void);
};

static volatile struct MotorTaskSt *motor_task() {

  static volatile struct MotorTaskSt *task = NULL;
  if(!task) task = dlsym(dlopen("/system/lib/liblocalsdk_motor.so", RTLD_LAZY), "curr_task");
  return task;
}

static int motor_cont_running() {

  volatile struct MotorTaskSt *task = motor_task();
  return task && (task->state > 0) && (task->canceled == &motor_cont_canceled);
}

static void motor_move_done(float pan, float tilt) {

  if(MotorFd >= 0) {
    int vflip, hflip;
    IMP_ISP_Tuning_GetISPHflip(&hflip);
    IMP_ISP_Tuning_GetISPVflip(&vflip);
    if(hflip) pan = 355.0 - pan;
    if(vflip) tilt = 180.0 - tilt;
    sprintf(CommandResBuf, "%f %f %d %d\n", pan, tilt, hflip, vflip);
    CommandResponse(MotorFd, CommandResBuf);
  }
  MotorFd = -1;
  struct timeval tv;
  gettimeofday(&MotorLastMovedTime, NULL);
}

// the vendor app reads the position back inside its own relative-move callback, so do the same
static void motor_relmove_done(float a, float b) {

  float pan, tilt;
  if(local_sdk_motor_get_position(&pan, &tilt)) {
    pan = a;
    tilt = b;
  }
  motor_move_done(pan, tilt);
}

static void motor_move_canceled() {

  if(MotorFd >= 0) CommandResponse(MotorFd, "error : canceled\n");
  MotorFd = -1;
  gettimeofday(&MotorLastMovedTime, NULL);
}

char *MotorMove(int fd, char *tokenPtr) {

  if(!swing) return "error";

  int vflip, hflip;
  IMP_ISP_Tuning_GetISPHflip(&hflip);
  IMP_ISP_Tuning_GetISPVflip(&vflip);

  char *p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  if(!p) {
    float pan; // 0-355
    float tilt; // 0-180
    int ret = local_sdk_motor_get_position(&pan, &tilt);
    if(ret) return "error";
    if(hflip) pan = 355.0 - pan;
    if(vflip) tilt = 180.0 - tilt;
    sprintf(CommandResBuf, "%f %f %d %d %d\n", pan, tilt, hflip, vflip, MotorFd >= 0 ? 0 : 1);
    return CommandResBuf;
  }
  float pan = atof(p); // 0-355
  if((pan < 0.0) || (pan > 355.0)) return "error";
  if(hflip) pan = 355.0 - pan;

  p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  if(!p) return "error";
  float tilt = atof(p); // 0-180
  if((tilt < 0.0) || (tilt > 180.0)) return "error";
  if(vflip) tilt = 180.0 - tilt;

  p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  int speed = 9; // 1: low - 9: high speed
  if(p) speed = atoi(p);
  if(speed < 1) speed = 1;
  if(speed > 9) speed = 9;

  p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  int pri = 2; // 0: high - 3: low
  if(p) pri = atoi(p);
  if(pri < 0) pri = 0;
  if(pri > 3) pri = 3;

  if(MotorFd >= 0) {
    if(pri < LastPri) {
      CommandResponse(MotorFd, "error : multiple request.");
    } else {
      return "error : dismiss request.";
    }
  }
  MotorFd = fd;
  LastPri = pri;
  local_sdk_motor_move_abs_angle(pan, tilt, speed, &motor_move_done, &motor_move_canceled, pri);
  if(!motor_cont_running()) ContMoving = 0; // still set when the continuous drive refused this move
  return NULL;
}

// relmove <dpan> <dtilt> [speed] [priority] : relative move in degrees, + = right / up as seen in the image
char *MotorRelMove(int fd, char *tokenPtr) {

  if(!swing) return "error";

  int vflip, hflip;
  IMP_ISP_Tuning_GetISPHflip(&hflip);
  IMP_ISP_Tuning_GetISPVflip(&vflip);

  char *p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  if(!p) return "error";
  float pan = atof(p);
  if((pan < -355.0) || (pan > 355.0)) return "error";
  if(hflip) pan = -pan;

  p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  if(!p) return "error";
  float tilt = atof(p);
  if((tilt < -180.0) || (tilt > 180.0)) return "error";
  if(vflip) tilt = -tilt;

  p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  int speed = 9; // 1: low - 9: high speed
  if(p) speed = atoi(p);
  if(speed < 1) speed = 1;
  if(speed > 9) speed = 9;

  p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  int pri = 2; // 0: high - 3: low
  if(p) pri = atoi(p);
  if(pri < 0) pri = 0;
  if(pri > 3) pri = 3;

  if(MotorFd >= 0) {
    if(pri < LastPri) {
      CommandResponse(MotorFd, "error : multiple request.");
    } else {
      return "error : dismiss request.";
    }
  }
  MotorFd = fd;
  LastPri = pri;
  local_sdk_motor_move_rel_angle(pan, tilt, speed, &motor_relmove_done, &motor_move_canceled, pri);
  if(!motor_cont_running()) ContMoving = 0; // still set when the continuous drive refused this move
  return NULL;
}

// The SDK calls done as soon as a continuous command is accepted (measured on a cam), not when the
// head stops, so ContMoving is cleared by contstop, by a new move, or by ptzstatus noticing a stall.
static void motor_cont_done(float a, float b) {

  gettimeofday(&MotorLastMovedTime, NULL);
}

static void motor_cont_canceled() {

  gettimeofday(&MotorLastMovedTime, NULL);
}

// Stop the head, but not a move somebody else is running (iCamera_app, or our own move / relmove): the SDK drops the
// callbacks of the move it cuts off without calling them. iCamera_app would then keep the motion detection paused
// forever, and our move would never answer. With no task running, the stop is always sent, to be on the safe side.
static void motor_cont_stop() {

  volatile struct MotorTaskSt *task = motor_task();
  ContMoving = 0;
  if(task && (task->state > 0) && !motor_cont_running()) return;
  local_sdk_motor_stop(&motor_cont_done, &motor_cont_canceled, 1);
  gettimeofday(&MotorLastMovedTime, NULL);
}

// Stop a continuous drive before the end of travel, because nothing says the SDK soft-limits it, and stop it anyway
// if nobody sends contstop. This is a thread of the app and not a loop in onvif_ptz.sh: under load the polls of a
// shell script came more than a second late (~47 deg/s).
#define CONT_POLL 100     // ms
#define CONT_TIMEOUT 6000 // ms
#define CONT_MARGIN 30.0  // deg: 0.1 s polls and ~10 deg coast
static pthread_mutex_t ContWatchMutex = PTHREAD_MUTEX_INITIALIZER;
static int ContWatching = 0;
static volatile int ContElapsed = 0;

static void *motor_cont_watch(void *arg) {

  float lastPan = -1.0, lastTilt = -1.0;
  while(1) {
    usleep(CONT_POLL * 1000);
    pthread_mutex_lock(&ContWatchMutex);
    if(!ContMoving) {
      ContWatching = 0;
      pthread_mutex_unlock(&ContWatchMutex);
      return NULL;
    }
    ContElapsed += CONT_POLL;
    int stop = ContElapsed >= CONT_TIMEOUT;
    float pan, tilt; // as the SDK reports them: the flip does not matter here
    if(!local_sdk_motor_get_position(&pan, &tilt)) {
      if(lastPan >= 0.0) {
        if((pan > lastPan + 0.1) && (pan >= 355.0 - CONT_MARGIN)) stop = 1;
        if((pan < lastPan - 0.1) && (pan <= CONT_MARGIN)) stop = 1;
        if((tilt > lastTilt + 0.1) && (tilt >= 180.0 - CONT_MARGIN)) stop = 1;
        if((tilt < lastTilt - 0.1) && (tilt <= CONT_MARGIN)) stop = 1;
      }
      lastPan = pan;
      lastTilt = tilt;
    }
    if(stop) motor_cont_stop();
    pthread_mutex_unlock(&ContWatchMutex);
  }
}

// contmove <h> <v> [speed] [priority] : drive the head until contstop (or the end of travel). Returns at once.
// h and v are the SDK's raw direction commands, 0 = none, 1 / 2 = the two directions. Which one is which
// depends on the mounting, so onvif_ptz.sh measures it once per boot instead of guessing.
char *MotorContMove(int fd, char *tokenPtr) {

  if(!swing) return "error";

  char *p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  if(!p) return "error";
  int h = atoi(p);
  p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  if(!p) return "error";
  int v = atoi(p);
  if((h < 0) || (h > 2) || (v < 0) || (v > 2)) return "error";

  p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  int speed = 9; // 1: low - 9: high speed
  if(p) speed = atoi(p);
  if(speed < 1) speed = 1;
  if(speed > 9) speed = 9;

  p = strtok_r(NULL, " \t\r\n", &tokenPtr);
  int pri = 2; // 0: high - 3: low
  if(p) pri = atoi(p);
  if(pri < 0) pri = 0;
  if(pri > 3) pri = 3;

  if((h == 0) && (v == 0)) {
    motor_cont_stop();
    return "ok";
  }
  if(MotorFd >= 0) {
    if(pri < LastPri) {
      CommandResponse(MotorFd, "error : multiple request.");
      MotorFd = -1;
    } else {
      return "error : dismiss request.";
    }
  }
  pthread_mutex_lock(&ContWatchMutex);
  ContMoving = 1;
  ContElapsed = 0;
  ContLastPan = -1000.0;
  gettimeofday(&ContLastChange, NULL);
  gettimeofday(&MotorLastMovedTime, NULL);
  // The SDK refuses a move of the same priority. A new direction has to replace our own drive (ONVIF sends pan and
  // tilt one after the other), so let that one give way. Its callbacks are dropped, but nobody waits for them.
  if(motor_cont_running()) motor_task()->priority = 100; // what the SDK itself sets for "no task"
  local_sdk_motor_move(h, v, speed, &motor_cont_done, &motor_cont_canceled, pri);
  if(!ContWatching) {
    pthread_t thread;
    if(!pthread_create(&thread, NULL, motor_cont_watch, NULL)) {
      pthread_detach(thread);
      ContWatching = 1;
    }
  }
  pthread_mutex_unlock(&ContWatchMutex);
  return "ok";
}

char *MotorContStop(int fd, char *tokenPtr) {

  if(!swing) return "error";
  motor_cont_stop();
  return "ok";
}

// ptzstatus : "<pan>,<tilt>,0,<moving>" in one line (rounded, flip corrected like move), meant for the ONVIF
// GetStatus hook so it costs one socket round trip. moving covers every mover: move, relmove, contmove.
char *MotorPtzStatus(int fd, char *tokenPtr) {

  if(!swing) return "error";

  int vflip, hflip;
  IMP_ISP_Tuning_GetISPHflip(&hflip);
  IMP_ISP_Tuning_GetISPVflip(&vflip);
  float pan; // 0-355
  float tilt; // 0-180
  if(local_sdk_motor_get_position(&pan, &tilt)) return "error";
  if(ContMoving) {
    // a continuous drive that stopped by itself (end of travel) shows as a head that stays put
    struct timeval now;
    gettimeofday(&now, NULL);
    if((pan > ContLastPan + 0.2) || (pan < ContLastPan - 0.2) || (tilt > ContLastTilt + 0.2) || (tilt < ContLastTilt - 0.2)) {
      ContLastPan = pan;
      ContLastTilt = tilt;
      ContLastChange = now;
    } else if(((now.tv_sec - ContLastChange.tv_sec) * 1000 + (now.tv_usec - ContLastChange.tv_usec) / 1000) > 700) {
      ContMoving = 0;
    }
  }
  if(hflip) pan = 355.0 - pan;
  if(vflip) tilt = 180.0 - tilt;
  sprintf(CommandResBuf, "%d,%d,0,%d\n", (int)(pan + 0.5), (int)(tilt + 0.5), (MotorFd >= 0 || ContMoving) ? 1 : 0);
  return CommandResBuf;
}
