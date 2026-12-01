# DNS servers: libcallback keeps iCamera_app from writing its own DNS servers (8.8.8.8, 8.8.4.4) to
# /etc/resolv.conf, so the servers from DHCP are used. Read only.
# DNSサーバー: resolv.conf が iCamera_app の固定のDNSサーバーで書き換えられず、DHCPのものになっているか（読み出しのみ）

conf=$(remote 'cat /etc/resolv.conf')
if [ -z "$conf" ]; then
  fail "resolv.conf" "empty or cannot be read"
elif echo "$conf" | grep -q '# HUALAI DNS #'; then
  fail "resolv.conf" "written by iCamera_app: $(echo "$conf" | grep nameserver | tr '\n' ' ')"
else
  pass "resolv.conf: $(echo "$conf" | sed -ne 's/^nameserver \([^ ]*\).*/\1/p' | tr '\n' ' ')"
fi
