#!/bin/sh
#
# copy a recorded file to the NAS (in the chroot /atom environment)
#   nas_copy.sh <file> <path from the directory of this camera on the NAS>
#   nas_copy.sh later <file> <path>   only note the file for the next retry
#   nas_copy.sh retry                 send the files that did not reach the NAS (every minute from cron)
#
# While the NAS does not answer, a copy waits for minutes. So only MAX_COPIES run at a time, and the files that
# are only in the RAM-Disk (no SD-Card recording) may use RAM_LIMIT: more than that is not copied to the NAS.
#
# A recording on the SD-Card gets a note in RETRY_DIR (2 lines: file, path on the NAS) before the copy, which is
# removed after the copy. So it is sent later even if the camera restarts during the copy. The note is locked while
# its file is being copied.
#
# A file sent at once (about 9MB) keeps a weak WiFi busy for seconds, and the video stops. So a recording on the
# SD-Card is sent in blocks with a pause after each. A file in the RAM-Disk is sent at once to free the memory soon.
#

MAX_COPIES=5
RAM_LIMIT=16777216
LOGFILE=/media/mmc/atomhack.log
RETRY_DIR=/media/mmc/nas_retry
BLOCK_KB=128
PAUSE_US=150000
MAX_PAUSE_US=20000000 # in total for one file: a big one must be sent before the next ones come

log() {
  echo "`date +"%Y/%m/%d %H:%M:%S"` : NAS copy : $1 : $DEST" >> $LOGFILE
}

not_copied() {
  log "$1"
  exit 1
}

copy() {
  OUTFILE="/mnt/`hostname`/$DEST"
  mkdir -p "${OUTFILE%/*}" || return 1
  case "$SRC" in
    /media/mmc/*) paced_copy ;;
    *) /bin/busybox cp -f "$SRC" "$OUTFILE" ;;
  esac
}

paced_copy() {
  BLOCKS=`ls -l "$SRC" | awk -v KB=$BLOCK_KB '{ print int(($5 + KB * 1024 - 1) / (KB * 1024)); }'`
  [ "$BLOCKS" = "" ] && return 1
  # in a subshell: a failed redirection would end this script
  ( : > "$OUTFILE" ) 2> /dev/null || return 1
  PAUSE=$PAUSE_US
  [ $((BLOCKS * PAUSE)) -gt $MAX_PAUSE_US ] && PAUSE=$((MAX_PAUSE_US / BLOCKS))
  BLOCK=0
  while [ $BLOCK -lt $BLOCKS ] ; do
    # fsync: without it the blocks could be collected in the memory and sent at once
    /bin/busybox dd if="$SRC" of="$OUTFILE" bs=${BLOCK_KB}k count=1 skip=$BLOCK seek=$BLOCK conv=notrunc,fsync 2> /dev/null || return 1
    BLOCK=$((BLOCK + 1))
    [ $BLOCK -lt $BLOCKS ] && /bin/busybox usleep $PAUSE
  done
  return 0
}

make_note() {
  NOTE="$RETRY_DIR/`echo "${SRC#/media/mmc/}" | sed 's|/|_|g'`"
  mkdir -p $RETRY_DIR
  # tried in a subshell first: a failed exec would end this script (SD-Card full)
  ( : >> "$NOTE" ) 2> /dev/null || { NOTE= ; return; }
  exec 8>> "$NOTE"
  flock -n 8
  printf '%s\n%s\n' "$SRC" "$DEST" > "$NOTE"
}

retry() {
  [ "`ls $RETRY_DIR 2> /dev/null`" = "" ] && exit 0
  exec 9> /tmp/nas_retry.lock
  flock -n 9 || exit 0
  # the oldest first. One at a time, and the rest waits for the next minute after an error.
  ls -tr $RETRY_DIR | while read NAME ; do
    NOTE="$RETRY_DIR/$NAME"
    [ -f "$NOTE" ] || continue
    exec 8< "$NOTE"
    flock -n 8 || continue
    SRC=`sed -n 1p "$NOTE" 2> /dev/null`
    DEST=`sed -n 2p "$NOTE" 2> /dev/null`
    if [ "$SRC" = "" -o "$DEST" = "" ] ; then
      # copied just now, or cut off by a power failure
      /bin/busybox rm -f "$NOTE"
      continue
    fi
    if [ ! -f "$SRC" ] ; then
      log "given up (no longer on the SD-Card)"
      /bin/busybox rm -f "$NOTE"
      continue
    fi
    if /tmp/system/bin/mount_cifs.sh && copy ; then
      /bin/busybox rm -f "$NOTE"
      log "sent later"
    else
      # to the end of the queue, so that one bad file does not stop the others
      touch "$NOTE"
      break
    fi
  done
  exit 0
}

[ "$1" = "retry" ] && retry
LATER=
[ "$1" = "later" ] && { LATER=on; shift; }

SRC=$1
DEST=$2
NOTE=

case "$SRC" in
  /tmp/*)
    USED=`ls -l /tmp/mv_* /tmp/rm_* 2> /dev/null | awk -v SRC="$SRC" '$NF != SRC { S += $5; } END { print S + 0; }'`
    [ "$USED" -ge $RAM_LIMIT ] && not_copied "skipped (RAM-Disk)"
  ;;
  /media/mmc/record/*|/media/mmc/alarm_record/*)
    make_note
  ;;
esac
[ "$LATER" = "on" ] && exit 0

# the lock ends with the process, so nothing is left behind when it is killed
SLOT=1
while : ; do
  exec 9> /tmp/nas_copy.$SLOT.lock
  flock -n 9 && break
  SLOT=$((SLOT + 1))
  [ $SLOT -gt $MAX_COPIES ] && not_copied "skipped (busy)"
done

/tmp/system/bin/mount_cifs.sh || not_copied "mount error"
copy || not_copied "error"
[ "$NOTE" = "" ] || /bin/busybox rm -f "$NOTE"
exit 0
