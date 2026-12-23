#!/bin/sh

. /atom_patch/system_bin/load_ini.sh
load_ini WEBHOOK_URL WEBHOOK_INSECURE TIMELAPSE_CIFS TIMELAPSE_SDCARD WEBHOOK_TIMELAPSE_FINISH \
  TIMELAPSE_CIFS_PATH WEBHOOK_TIMELAPSE_START TIMELAPSE_FPS TIMELAPSE_SDCARD_PATH
HOSTNAME=`hostname`
[ "$WEBHOOK_INSECURE" = "on" ] && INSECURE_FLAG="-k "

if [ "$1" = "finish" ] ; then
  (
    CIFS_ERROR=""
    if [ "$TIMELAPSE_CIFS" = "on" ] && ! /atom_patch/system_bin/mount_cifs.sh ; then
      # keep the movie on the SD card, it has not been copied anywhere
      CIFS_ERROR="error"
      echo "CIFS mount error $2" >> /media/mmc/atomhack.log
    elif [ "$TIMELAPSE_CIFS" = "on" ] ; then
      CIFSFILE=`date +"time_lapse/$TIMELAPSE_CIFS_PATH.mp4"`
      OUTFILE="/atom/mnt/$HOSTNAME/$CIFSFILE"
      DIR_PATH=${OUTFILE%/*}
      for i in 1 2 3 4; do
        [ "$i" = "4" ] && CIFS_ERROR="error" && break;
        mkdir -p $DIR_PATH
        cp -f $2 $OUTFILE
        [ -f $OUTFILE ] && cmp $2 $OUTFILE && break
      done
      [ "$CIFS_ERROR" = "error" ] && echo "CIFS error $2 $OUTFILE" >> /media/mmc/atomhack.log
      STORAGE=", \"cifsFile\":\"${CIFSFILE}\""
    fi

    if [ "$TIMELAPSE_SDCARD" = "on" ]; then
      STORAGE="${STORAGE}, \"sdcardFile\":\"${2##*media/mmc/}\""
    else
      [ "$CIFS_ERROR" = "" ] && rm $2
      find /media/mmc/time_lapse -depth -type d -empty -delete
    fi
    if [ "$WEBHOOK_URL" != "" ] && [ "$WEBHOOK_TIMELAPSE_FINISH" = "on" ]; then
      /usr/bin/curl -X POST -m 3 -H "Content-Type: application/json" -d "{\"type\":\"timelapseFinish\", \"device\":\"${HOSTNAME}\"${STORAGE}}" $INSECURE_FLAG "$WEBHOOK_URL" > /dev/null 2>&1
    fi
  ) &
  exit 0
fi

if [ "$1" = "start" ] ; then
  [ "$TIMELAPSE_SDCARD" = "on" -o "$TIMELAPSE_CIFS" = "on" ] || exit 0

  TIMELAPSE_FILE=`date +"/media/mmc/time_lapse/$TIMELAPSE_SDCARD_PATH.mp4"`
  TIMELAPSE_DIR=${TIMELAPSE_FILE%/*}
  mkdir -p $TIMELAPSE_DIR

  [ -f /media/mmc/timelapse_hook.sh ] && /media/mmc/timelapse_hook.sh $TIMELAPSE_FILE start $3 $4

  res=`/scripts/cmd timelapse $TIMELAPSE_FILE $2 $3 $TIMELAPSE_FPS $4`
  [ "$res" = "ok" ] || exit 1
  if [ "$WEBHOOK_URL" != "" ] && [ "$WEBHOOK_TIMELAPSE_START" = "on" ]; then
    /usr/bin/curl -X POST -m 3 -H "Content-Type: application/json" -d "{\"type\":\"timelapseStart\", \"device\":\"${HOSTNAME}\"}" $INSECURE_FLAG "$WEBHOOK_URL" > /dev/null 2>&1
  fi
fi
