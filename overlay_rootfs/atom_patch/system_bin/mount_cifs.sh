#!/bin/sh
# tools and chroot /atom environment

LOCKFILE=/tmp/mount_cifs.lock
. ${0%/*}/load_ini.sh
load_ini ALARMREC_CIFS PERIODICREC_CIFS TIMELAPSE_CIFS STORAGE_CIFSSERVER STORAGE_CIFSUSER STORAGE_CIFSPASSWD
STORAGE_CIFSSERVER=${STORAGE_CIFSSERVER%/}

# mount can return an error after the share has been mounted (e.g. a slow server), and then the
# next version would be mounted over it, so check the mount table before trying the next version
mounted() {
  mount | grep "^$STORAGE_CIFSSERVER on $1 type cifs" > /dev/null
}

if [ "$ALARMREC_CIFS" = "on" -o "$PERIODICREC_CIFS" = "on" -o "$TIMELAPSE_CIFS" = "on" ] && [ "$STORAGE_CIFSSERVER" != "" ]; then
  mount | grep "$STORAGE_CIFSSERVER" > /dev/null && exit
  while [ -f $LOCKFILE ] ; do
    sleep 0.5
  done
  touch $LOCKFILE
  if mount | grep "$STORAGE_CIFSSERVER" > /dev/null ; then
    /bin/busybox rm -f $LOCKFILE
    exit
  fi
  for VER in 3.0 2.1 2.0
  do
    if [ -d /atom ] ; then
      if mount -t cifs -o"username=$STORAGE_CIFSUSER,password=$STORAGE_CIFSPASSWD,vers=$VER,iocharset=utf8" "$STORAGE_CIFSSERVER" /atom/mnt || mounted /atom/mnt ; then
        /bin/busybox rm -f $LOCKFILE
        exit 0
      fi
    else
      if LD_LIBRARY_PATH=/tmp/system/lib:/tmp/system/usr/lib:/tmp/system/usr/lib/samba /tmp/system/lib/ld.so.1 /tmp/system/bin/busybox mount -t cifs -o"username=$STORAGE_CIFSUSER,password=$STORAGE_CIFSPASSWD,vers=$VER,iocharset=utf8" "$STORAGE_CIFSSERVER" /mnt || mounted /mnt ; then
        /bin/busybox rm -f $LOCKFILE
        exit 0
      fi
    fi
  done
  /bin/busybox rm -f $LOCKFILE
fi
exit -1
