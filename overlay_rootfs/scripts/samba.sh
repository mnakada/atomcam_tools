#!/bin/sh

if [ "$1" == "on" ]; then
  . /atom_patch/system_bin/load_ini.sh
  load_ini STORAGE_SDCARD_PUBLISH

  if [ "$STORAGE_SDCARD_PUBLISH" = "on" ]; then
    printf "Starting SMB services: "
    mkdir -p /media/mmc/.samba/cache
    pidof smbd || smbd -D
    [ $? = 0 ] && echo "OK" || echo "FAIL"
  fi
fi

if [ "$1" = "off" ]; then
  killall -9 smbd > /dev/null 2>&1
  killall -9 nmbd > /dev/null 2>&1
fi
