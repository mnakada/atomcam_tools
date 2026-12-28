#include <stdio.h>
#include <dlfcn.h>
#include <time.h>
#include <sys/time.h>

// iCamera_app sets the clock from its own NTP client, in whole seconds. When it cannot finish its network setup, it
// does so every 5 seconds: the clock jumps back and forth by up to a second against ntpd, and so do the timestamps of
// the RTSP video. So a small correction is left to ntpd. A large one is still done: the clock may not be set yet.
#define MIN_CORRECTION_SEC 2

static int (*original_settimeofday)(const struct timeval *tv, const struct timezone *tz);

static void __attribute ((constructor)) settimeofday_hook_init(void) {

  original_settimeofday = dlsym(dlopen ("/lib/libc.so.0", RTLD_LAZY), "settimeofday");
}

int settimeofday(const struct timeval *tv, const struct timezone *tz) {

  if(tv) {
    struct timeval now;
    gettimeofday(&now, NULL);
    double diff = difftime(tv->tv_sec, now.tv_sec) + (tv->tv_usec - now.tv_usec) / 1000000.0;
    if(diff > -MIN_CORRECTION_SEC && diff < MIN_CORRECTION_SEC) {
      static int logged = 0;
      if(!logged) fprintf(stderr, "[settimeofday] small corrections of the clock by iCamera_app are ignored (%+.3f s)\n", diff);
      logged = 1;
      return tz ? original_settimeofday(NULL, tz) : 0;
    }
    fprintf(stderr, "[settimeofday] the clock is set by iCamera_app (%+.3f s)\n", diff);
  }
  return original_settimeofday(tv, tz);
}
