#!/bin/sh
# tools and chroot /atom environment

LOCKFILE=/tmp/mount_cifs.lock
HACK_INI=/tmp/hack.ini
ALARMREC_CIFS=$(awk -F "=" '/^ALARMREC_CIFS *=/ { gsub(/^\/*/, "", $2);print $2}' $HACK_INI)
PERIODICREC_CIFS=$(awk -F "=" '/^PERIODICREC_CIFS *=/ { gsub(/^\/*/, "", $2);print $2}' $HACK_INI)
TIMELAPSE_CIFS=$(awk -F "=" '/^TIMELAPSE_CIFS *=/ { gsub(/^\/*/, "", $2);print $2}' $HACK_INI)
STORAGE_CIFSSERVER=$(awk -F "=" '/^STORAGE_CIFSSERVER *=/ {gsub(/\/$/, "", $2); print $2}' $HACK_INI)
STORAGE_CIFSUSER=$(awk -F "=" '/^STORAGE_CIFSUSER *=/ {print $2}' $HACK_INI)
STORAGE_CIFSPASSWD=$(awk -F "=" '/^STORAGE_CIFSPASSWD *=/ {print $2}' $HACK_INI)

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
      if mount -t cifs -ousername=$STORAGE_CIFSUSER,password=$STORAGE_CIFSPASSWD,vers=$VER,iocharset=utf8 $STORAGE_CIFSSERVER /atom/mnt || mounted /atom/mnt ; then
        /bin/busybox rm -f $LOCKFILE
        exit 0
      fi
    else
      if LD_LIBRARY_PATH=/tmp/system/lib:/tmp/system/usr/lib:/tmp/system/usr/lib/samba /tmp/system/lib/ld.so.1 /tmp/system/bin/busybox mount -t cifs -ousername=$STORAGE_CIFSUSER,password=$STORAGE_CIFSPASSWD,vers=$VER,iocharset=utf8 $STORAGE_CIFSSERVER /mnt || mounted /mnt ; then
        /bin/busybox rm -f $LOCKFILE
        exit 0
      fi
    fi
  done
  /bin/busybox rm -f $LOCKFILE
fi
exit -1
