# Camera person detection (AtomSwing): libcallback stops the IVS person detector of iCamera_app when
# PERSONDET_DISABLE=on. "personDet" returns the state that is applied. Read only.
# カメラの人物検知: 反映されている状態が PERSONDET_DISABLE と同じか（読み出しのみ）

got=$(remote '/scripts/cmd personDet' | tr -d '\0\r\n')
case "$got" in
  "error : not hooked")
    pass "personDet: no person detection on this camera"
    ;;
  *)
    want=on
    [ "$(ini_get PERSONDET_DISABLE)" = "on" ] && want=off
    if [ "$got" = "$want" ]; then
      pass "personDet: $got"
    else
      fail "personDet" "PERSONDET_DISABLE=$(ini_get PERSONDET_DISABLE), applied: ${got:-no answer}"
    fi
    ;;
esac
