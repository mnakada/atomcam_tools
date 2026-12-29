#!/bin/sh
#
# /etc/hosts with the device name
#
# Samba looks up its own name for each connection. Without the name here it asks the DNS server, and some routers take
# tens of seconds to answer: the client gives up before that (#179).

printf '127.0.0.1\tlocalhost\n127.0.1.1\t%s atomtools\n' "`hostname`" > /tmp/hosts
grep -q ' /etc/hosts ' /proc/mounts || mount -o bind /tmp/hosts /etc/hosts
