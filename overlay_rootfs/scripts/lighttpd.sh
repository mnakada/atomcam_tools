#!/bin/sh

# cron must not start lighttpd while the init scripts are running: S70lighttpd does it
[ "$1" = "watchdog" ] && [ ! -f /tmp/boot_done ] && exit 0

if [ "$1" = "off" ]; then
  killall lighttpd > /dev/null 2>&1
  echo `date +"%Y/%m/%d %H:%M:%S"` ": lighttpd stop"
  exit 0
fi

if [ "$1" = "watchdog" ]; then
  pidof lighttpd > /dev/null && exit 0
fi

. /atom_patch/system_bin/load_ini.sh
load_ini DIGEST
if [ "$DIGEST" != "" ]; then
  echo "$DIGEST" > /etc/lighttpd/user.digest
  echo 'server.modules += ( "mod_auth" )' > /etc/lighttpd/auth.conf
else
  echo "$DIGEST" > /etc/lighttpd/user.digest
  echo '#server.modules += ( "mod_auth" )' > /etc/lighttpd/auth.conf
fi

if [ "$1" = "restart" ]; then
  killall lighttpd > /dev/null 2>&1
  while netstat -ltn 2> /dev/null | grep ':80 ' > /dev/null; do
    sleep 0.5
  done
fi

echo `date +"%Y/%m/%d %H:%M:%S"` ": lighttpd start"
mkdir -p /tmp/log/lighttpd
chown www-data:www-data /tmp/log/lighttpd
/usr/sbin/lighttpd -f /etc/lighttpd/lighttpd.conf
