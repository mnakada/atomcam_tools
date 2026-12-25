#!/bin/sh

. /atom_patch/system_bin/load_ini.sh
load_ini MONITORING_NETWORK MONITORING_REBOOT HEALTHCHECK HEALTHCHECK_PING_URL

# Is the router reachable? A bad wifi link can still pass small packets and lose all the large ones (ssh and the web UI
# hang then), so a large ping is needed too. One answer to three pings is enough. Some routers do not answer to large
# pings: they only count after one has been answered since the boot.
LARGE_PING_OK=/tmp/large_ping_ok
router_ok() {
  [ "$ROUTER" != "" ] || return 1
  ping -c 1 $ROUTER > /dev/null || return 1
  [ "$MONITORING_NETWORK" = "off" ] && return 0
  if ping -c 3 -W 2 -s 1400 $ROUTER > /dev/null ; then
    touch $LARGE_PING_OK
    return 0
  fi
  [ ! -f $LARGE_PING_OK ]
}

# Scan the 2.4GHz channels: wpa_supplicant then moves to a clearly stronger access point of the same SSID by itself.
# One scan can miss access points, so try up to three times. A scan or a move stops the video for less than a second.
# $1: the least number of seconds since the last scan
WIFI_SCAN_TIME=/tmp/wifi_scan_time
WIFI_WEAK=-60
wifi_bssid() { wpa_cli -i wlan0 status 2> /dev/null | awk -F '=' '/^bssid=/ { b = $2 } /^wpa_state=COMPLETED/ { c = 1 } END { if(c) print b }'; }
wifi_rssi() { wpa_cli -i wlan0 signal_poll 2> /dev/null | awk -F '=' '/^RSSI=/ { print $2 }'; }
wifi_scan() {
  NOW=$(cut -d . -f 1 /proc/uptime)
  LAST=$(cat $WIFI_SCAN_TIME 2> /dev/null)
  [ "$LAST" != "" ] && [ $((NOW - LAST)) -lt $1 ] && return
  BSSID=$(wifi_bssid)
  [ "$BSSID" = "" ] && return
  RSSI=$(wifi_rssi)
  echo $NOW > $WIFI_SCAN_TIME
  for i in 1 2 3; do
    wpa_cli -i wlan0 scan freq=2412,2417,2422,2427,2432,2437,2442,2447,2452,2457,2462,2467,2472 > /dev/null 2>&1
    sleep 5
    NEW=$(wifi_bssid)
    if [ "$NEW" != "" -a "$NEW" != "$BSSID" ] ; then
      echo $(date +"%Y/%m/%d %H:%M:%S : WiFi access point : ") "$BSSID ($RSSI dBm) -> $NEW ($(wifi_rssi) dBm)" >> /media/mmc/healthcheck.log
      return
    fi
  done
}

for retry in 0 1 2 3 4 5; do
  ifconfig | grep 'Link encap:' | grep -v Loopback || break

  ERR=0
  [ -f /tmp/router_address ] && ROUTER=`cat /tmp/router_address`
  if [ "$ROUTER" = "" ]; then
    ip route | awk '/default/ { print $3 }' > /tmp/router_address
    ROUTER=`cat /tmp/router_address`
  fi
  if router_ok ; then
    if [ "$HEALTHCHECK" = "on" -a "$HEALTHCHECK_PING_URL" != "" ] ; then
      RES=`curl --ipv4 --max-time 5 --retry 3 --retry-delay 1 --location --silent --show-error --output /dev/null --write-out "%{http_code}" "$HEALTHCHECK_PING_URL"`
      echo $(date +"%Y/%m/%d %H:%M:%S : ") $RES >> /media/mmc/healthcheck.log
    fi
    if [ "$MONITORING_NETWORK" != "off" ] ; then
      RSSI=$(wifi_rssi)
      [ "$RSSI" != "" ] && [ $RSSI -lt $WIFI_WEAK ] && wifi_scan 3600
    fi
    exit 0
  fi

  [ "$MONITORING_NETWORK" = "off" ] && exit 0

  if [ $retry -lt 3 ] ; then
    echo $(date +"%Y/%m/%d %H:%M:%S : Network error : ") $retry  >> /media/mmc/healthcheck.log
    wifi_scan 600
  else
    echo $(date +"%Y/%m/%d %H:%M:%S : Network restart : ") $retry >> /media/mmc/healthcheck.log
    if [ -x /media/mmc/network_init.sh ] ; then
      /media/mmc/network_init.sh restart >> /media/mmc/healthcheck.log 2>&1
      [ "$?" = "100" ] && exit 0
    else
      if ifconfig | grep wlan0 > /dev/null 2>&1 ; then
        HWADDR=$(awk -F "=" '/(CONFIG_INFO|NETRELATED_MAC)=/ { print substr($2,1,2) ":" substr($2,3,2) ":" substr($2,5,2) ":" substr($2,7,2) ":" substr($2,9,2) ":" substr($2,11,2); exit;}' /atom/configs/.product_config)
        killall -SIGKILL wpa_supplicant udhcpc
        ifconfig wlan0 down
        ifconfig wlan0 hw ether $HWADDR up
        wpa_supplicant -f /tmp/log/wpa_supplicant.log -D nl80211 -i wlan0 -c /configs/etc/wpa_supplicant.conf -B
        udhcpc -i wlan0 -b >> /media/mmc/healthcheck.log 2>&1
      fi
    fi
  fi
  sleep 10
done

# the last restart may have repaired it
if router_ok ; then
  echo $(date +"%Y/%m/%d %H:%M:%S : Network recovered") >> /media/mmc/healthcheck.log
  exit 0
fi

[ "$MONITORING_REBOOT" = "off" -o -f /media/mmc/atom-debug ] && exit 0

echo $(date +"%Y/%m/%d %H:%M:%S : retry error -> reboot") >> /media/mmc/healthcheck.log
echo router=$ROUTER >> /media/mmc/healthcheck.log
[ "$ROUTER" != "" ] && ping -c 1 $ROUTER >> /media/mmc/healthcheck.log 2>&1
ping -c 1 8.8.8.8 >> /media/mmc/healthcheck.log 2>&1
ifconfig >> /media/mmc/healthcheck.log 2>&1
df -k >> /media/mmc/healthcheck.log
free >> /media/mmc/healthcheck.log
/scripts/cmd timelapse stop
sleep 3
sync
reboot

