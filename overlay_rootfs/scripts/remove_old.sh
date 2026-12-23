#!/bin/sh

. /atom_patch/system_bin/load_ini.sh
load_ini PERIODICREC_SDCARD_REMOVE PERIODICREC_SDCARD_REMOVE_DAYS ALARMREC_SDCARD_REMOVE \
  ALARMREC_SDCARD_REMOVE_DAYS TIMELAPSE_SDCARD_REMOVE TIMELAPSE_SDCARD_REMOVE_DAYS \
  PERIODICREC_CIFS_REMOVE PERIODICREC_CIFS_REMOVE_DAYS ALARMREC_CIFS_REMOVE ALARMREC_CIFS_REMOVE_DAYS \
  TIMELAPSE_CIFS_REMOVE TIMELAPSE_CIFS_REMOVE_DAYS ALARMREC_SDCARD PERIODICREC_SDCARD
HOSTNAME=`hostname`

if [ "$ALARMREC_SDCARD_REMOVE" = "on" ] && [ "$ALARMREC_SDCARD_REMOVE_DAYS" != "" ]; then
  find /media/mmc/alarm_record -depth -type f -mtime +$ALARMREC_SDCARD_REMOVE_DAYS -delete
  find /media/mmc/alarm_record -depth -type d -mmin +3 -empty -delete
fi
if [ "$PERIODICREC_SDCARD_REMOVE" = "on" ] && [ "$PERIODICREC_SDCARD_REMOVE_DAYS" != "" ]; then
  find /media/mmc/record -depth -type f -mtime +$PERIODICREC_SDCARD_REMOVE_DAYS -delete
  find /media/mmc/record -depth -type d -mmin +3 -empty -delete
fi
if [ "$TIMELAPSE_SDCARD_REMOVE" = "on" ] && [ "$TIMELAPSE_SDCARD_REMOVE_DAYS" != "" ]; then
  find /media/mmc/time_lapse -depth -type f -mtime +$TIMELAPSE_SDCARD_REMOVE_DAYS -delete
  find /media/mmc/time_lapse -depth -type d -mmin +3 -empty -delete
fi
find /media/mmc/time_lapse -depth -type f -name '*._mp4' -mtime +3 -delete
find /media/mmc/time_lapse -depth -type f -name '*.stsz' -mtime +3 -delete

[ "$PERIODICREC_CIFS_REMOVE" != "on" ] && [ "$ALARMREC_CIFS_REMOVE" != "on" ] && [ "$TIMELAPSE_CIFS_REMOVE" != "on" ] && exit 0

/atom_patch/system_bin/mount_cifs.sh || exit -1

if [ "$ALARMREC_CIFS_REMOVE" = "on" ] && [ "$ALARMREC_CIFS_REMOVE_DAYS" != "" ]; then
  find /atom/mnt/$HOSTNAME/alarm_record -depth -type f -mtime +$ALARMREC_CIFS_REMOVE_DAYS -delete
  find /atom/mnt/$HOSTNAME/alarm_record -depth -type d -mmin +3 -empty -delete
fi
if [ "$PERIODICREC_CIFS_REMOVE" = "on" ] && [ "$PERIODICREC_CIFS_REMOVE_DAYS" != "" ]; then
  find /atom/mnt/$HOSTNAME/record -depth -type f -mtime +$PERIODICREC_CIFS_REMOVE_DAYS -delete
  find /atom/mnt/$HOSTNAME/record -depth -type d -mmin +3 -empty -delete
fi
if [ "$TIMELAPSE_CIFS_REMOVE" = "on" ] && [ "$TIMELAPSE_CIFS_REMOVE_DAYS" != "" ]; then
  find /atom/mnt/$HOSTNAME/time_lapse -depth -type f -mtime +$TIMELAPSE_CIFS_REMOVE_DAYS -delete
  find /atom/mnt/$HOSTNAME/time_lapse -depth -type d -mmin +3 -empty -delete
fi
