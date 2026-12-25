#!/bin/sh
#
# copy a recorded file to the NAS (in the chroot /atom environment)
#   nas_copy.sh <file> <path from the directory of this camera on the NAS>
#
# While the NAS does not answer, a copy waits for minutes. So only MAX_COPIES run at a time, and the files that
# are only in the RAM-Disk (no SD-Card recording) may use RAM_LIMIT: more than that is not copied to the NAS.
#

MAX_COPIES=5
RAM_LIMIT=16777216
LOGFILE=/media/mmc/atomhack.log

not_copied() {
  echo "`date +"%Y/%m/%d %H:%M:%S"` : NAS copy : $1 : $DEST" >> $LOGFILE
  exit 1
}

SRC=$1
DEST=$2

case "$SRC" in
  /tmp/*)
    USED=`ls -l /tmp/mv_* /tmp/rm_* 2> /dev/null | awk -v SRC="$SRC" '$NF != SRC { S += $5; } END { print S + 0; }'`
    [ "$USED" -ge $RAM_LIMIT ] && not_copied "skipped (RAM-Disk)"
  ;;
esac

# the lock ends with the process, so nothing is left behind when it is killed
SLOT=1
while : ; do
  exec 9> /tmp/nas_copy.$SLOT.lock
  flock -n 9 && break
  SLOT=$((SLOT + 1))
  [ $SLOT -gt $MAX_COPIES ] && not_copied "skipped (busy)"
done

/tmp/system/bin/mount_cifs.sh || not_copied "mount error"
OUTFILE="/mnt/`hostname`/$DEST"
mkdir -p "${OUTFILE%/*}" && /bin/busybox cp -f "$SRC" "$OUTFILE" || not_copied "error"
exit 0
