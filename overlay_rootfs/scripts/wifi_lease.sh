#!/bin/sh
#
# Started by network_init.sh in the background: watch the wifi connection until wlan0 has an IP address.
#
# An access point can accept the connection and still pass no data. wpa_supplicant is content with it, so nothing
# moved the camera to another access point of the same SSID before health_check.sh, minutes later. Here the access
# point is put on the blacklist of wpa_supplicant. It clears the list at every connection, so all the bad ones are
# remembered here, and also when no access point is left, so this cannot keep the camera off the network.
#

LOGFILE=/media/mmc/atomhack.log
WAIT_LEASE=12     # seconds from the connection to the IP address
WAIT_TOTAL=180    # after this it is left to health_check.sh

uptime_sec() { cut -d . -f 1 /proc/uptime; }
bssid() { wpa_cli -i wlan0 status 2> /dev/null | awk -F '=' '/^bssid=/ { b = $2 } /^wpa_state=COMPLETED/ { c = 1 } END { if(c) print b }'; }
has_address() { ifconfig wlan0 2> /dev/null | grep 'inet addr' > /dev/null; }

END=$(( $(uptime_sec) + WAIT_TOTAL ))
AP=
BAD=
while ! has_address ; do
  NOW=$(uptime_sec)
  [ $NOW -ge $END ] && exit 1
  NEW=$(bssid)
  if [ "$NEW" != "$AP" ] ; then
    AP=$NEW
    SINCE=$NOW
    # udhcpc pauses between its tries: ask for an address right now
    [ "$AP" != "" ] && killall -USR1 udhcpc 2> /dev/null
  elif [ "$AP" != "" ] && [ $((NOW - SINCE)) -ge $WAIT_LEASE ] ; then
    # the clock may not be set yet
    echo "WiFi : no IP address from $AP, trying another access point (uptime $NOW)" >> $LOGFILE
    case "$BAD" in
      *$AP*) BAD=$AP ;;     # none is left: start again
      *) BAD="$BAD $AP" ;;
    esac
    for i in $BAD ; do
      wpa_cli -i wlan0 blacklist $i > /dev/null 2>&1
    done
    wpa_cli -i wlan0 reassociate > /dev/null 2>&1
    AP=
    sleep 1
  fi
  sleep 1
done
exit 0
