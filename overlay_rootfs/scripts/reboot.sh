#!/bin/sh
. /atom_patch/system_bin/load_ini.sh
load_ini REBOOT

if [ "$REBOOT" = "on" ]; then
  /scripts/cmd timelapse stop
  sleep 3
  killall -SIGUSR2 iCamera_app
  sync
  sync
  sync
  reboot
fi
