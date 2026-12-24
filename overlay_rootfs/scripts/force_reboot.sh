#!/bin/sh
#
# Forced reboot 30 seconds after a reboot was asked for, if the camera is still running then.
#
# "reboot" only sends a signal to init. init first runs rcK, which stops the services one by one, so one service or
# one unmount that hangs stops the reboot forever. Started by /sbin/reboot, and by inittab for a reboot that does not
# go through it (iCamera_app runs in a chroot with its own reboot command).
# A normal shutdown ends before that: init kills this script and reboots.

WAIT=30
LOG=/media/mmc/atomhack.log

# only one at a time
mkdir /tmp/force_reboot 2> /dev/null || exit 0

if [ "$1" != "run" ]; then
  # in its own session, so that the end of the caller (sshd, webcmd.sh) does not stop it
  rmdir /tmp/force_reboot
  setsid "$0" run < /dev/null > /dev/null 2>&1 &
  exit 0
fi

cd /
uptime_s() {
  read up _ < /proc/uptime
  echo ${up%%.*}
}

# usleep and not sleep: "S61atomcam stop" kills every sleep
start=`uptime_s`
synced=0
while :; do
  passed=$((`uptime_s` - start))
  [ $passed -ge $WAIT ] && break
  if [ $synced = 0 ] && [ $passed -ge $((WAIT - 3)) ]; then
    # in the background, because a write to the SD card may be what hangs
    (echo "`date +"%Y/%m/%d %H:%M:%S"` : reboot did not end in $WAIT seconds -> forced reboot" >> $LOG; sync) &
    synced=1
  fi
  usleep 500000
done
/bin/busybox reboot -f
