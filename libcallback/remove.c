#include <stdio.h>
#include <dlfcn.h>
#include <string.h>
#include <stdlib.h>

static int (*original_remove)(const char *pathname);
static const char *HookPath = "/media/mmc/time_lapse/.setup";
extern char TimeLapsePath[256];

static void __attribute ((constructor)) remove_hook_init(void) {

  original_remove = dlsym(dlopen ("/lib/libc.so.0", RTLD_LAZY), "remove");
}

int remove(const char *pathname) {

  // When iCamera_app deletes the periodic recording of minute 59, it also removes the directory of the file if that is
  // empty. With mp4write sd this is the work directory on the SD-Card: every recording fails without it, and a failing
  // alarm recording uses up the memory in 5 minutes.
  if(!strcmp(pathname, "/media/mmc/tmp") || !strcmp(pathname, "/media/mmc/tmp/")) return 0;

  if(!strncmp(pathname, HookPath, strlen(HookPath))) printf("[webhook] time_lapse_finish %s\n", TimeLapsePath); // stdout: for webhook
  if(!strncmp(pathname, "/tmp/alarm_", 11) || !strncmp(pathname, "/media/mmc/tmp/alarm_", 21)) {
    char buf[256];
    snprintf(buf, 255, "/bin/rm %s", pathname);
    return system(buf);
  }
  return original_remove(pathname);
}


