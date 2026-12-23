#!/bin/sh

echo "Cache-Control: no-cache"
echo "Content-Type: text/plain"
echo ""

if [ "$REQUEST_METHOD" = "POST" ]; then
  # a flat JSON object: {"KEY":"value","KEY":0,...} -> KEY=value lines
  awk '
  function unescape(str,   out, c) {
    out = "";
    while((c = index(str, "\\")) > 0) {
      out = out substr(str, 1, c - 1);
      str = substr(str, c + 1);
      c = substr(str, 1, 1);
      if(c == "u") {
        str = substr(str, 6);
      } else {
        # a value is one line, so the control characters (\n, \t, ...) are dropped
        if(c !~ /[bfnrt]/) out = out c;
        str = substr(str, 2);
      }
    }
    return out str;
  }
  {
    json = json $0;
  }
  END {
    while(match(json, /"[A-Za-z0-9_]+"[ \t]*:[ \t]*/)) {
      key = substr(json, RSTART + 1);
      key = substr(key, 1, index(key, "\"") - 1);
      json = substr(json, RSTART + RLENGTH);
      if(substr(json, 1, 1) == "\"") {
        if(!match(json, /^"([^"\\]|\\.)*"/)) break;
        value = unescape(substr(json, 2, RLENGTH - 2));
      } else {
        match(json, /^[^,}]*/);
        value = substr(json, 1, RLENGTH);
      }
      json = substr(json, RLENGTH + 1);
      if(key ~ /^(appver|PRODUCT_MODEL|HOSTNAME|KERNELVER|ATOMHACKVER|HWADDR)/) continue;
      print key "=" value;
    }
  }
  ' > /media/mmc/hack.ini
  cat /media/mmc/hack.ini > /tmp/hack.ini
  exit 0
fi

awk '/^appver/ { print }' /atom/system/bin/app.ver
awk '/^PRODUCT_MODEL/ { print }' /atom/configs/.product_config
echo "HOSTNAME=`hostname`"
echo "KERNELVER=`uname -a`"
echo "ATOMHACKVER=`cat /etc/atomhack.ver`"
ifconfig | awk '/HWaddr/ { gsub(/^.*HWaddr */, ""); print "HWADDR=" $0}'
awk '
  /^appver/ { next; }
  /^PRODUCT_MODEL/ { next; }
  /^HOSTNAME/ { next; }
  /^KERNELVER/ { next; }
  /^ATOMHACKVER/ { next; }
  /^HWaddr/ { next; }
  { print; }
' /tmp/hack.ini
