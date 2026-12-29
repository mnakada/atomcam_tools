#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>

// IMP_Encoder_GetStream() of libimp looks for this debug file for every frame. The NAS is mounted on /mnt, so that asked
// the NAS about once a second, and the video thread waited for the answer. Over a weak WiFi it took longer than the
// buffer of the encoder lasts, and the next frames were not encoded. The file is not used: say so without asking.
#define DUMP_FILE "/mnt/mountdir/dump.bs"

int access(const char *path, int mode) {

  if(path && !strcmp(path, DUMP_FILE)) {
    errno = ENOENT;
    return -1;
  }
  return syscall(SYS_access, path, mode);
}
