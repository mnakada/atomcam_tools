# /etc/hosts check: the device name is there, so that Samba does not wait for the DNS server (#179). Read only.
# /etc/hosts の確認: デバイス名があり、SambaがDNSの応答を待たないこと（読み出しのみ）

name=$(remote 'hostname')
hosts=$(remote 'cat /etc/hosts')
if [ -n "$name" ] && echo "$hosts" | awk -v n="$name" '$1 == "127.0.1.1" { for(i = 2; i <= NF; i++) if($i == n) ok = 1 } END { exit !ok }'; then
  pass "hosts: device name ($name)"
else
  fail "hosts: device name" "$name is not in /etc/hosts"
fi
