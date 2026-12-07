# Camera person detection (AtomSwing): libcallback stops the IVS person detector of iCamera_app when
# PERSONDET_DISABLE=on. "personDet" returns "<setting> <state of the real channel>". Read only.
# カメラの人物検知: 設定が PERSONDET_DISABLE と同じで、実際のチャンネルがそのとおり動いて/止まっているか（読み出しのみ）

got=$(remote '/scripts/cmd personDet' | tr -d '\0\r\n')
want=on
[ "$(ini_get PERSONDET_DISABLE)" = "on" ] && want=off
if [ "$(ini_get PRODUCT_MODEL)" != ATOM_CAKP1JZJP ]; then
  case "$got" in
    "error : not hooked") pass "personDet: no person detection on this camera" ;;
    *) skip "personDet" "person detection hooked on a non-AtomSwing model: $got" ;;
  esac
else
  case "$got" in
    "on running"|"off stopped")
      if [ "${got%% *}" = "$want" ]; then
        pass "personDet: $got"
      else
        fail "personDet" "PERSONDET_DISABLE=$(ini_get PERSONDET_DISABLE), applied: $got"
      fi
      ;;
    *)
      # "error : not hooked": the hook did not find the detector; "* not started": the app has not started it;
      # "on stopped" / "off running": the setting is not applied (it is applied at the app's next poll, < 1 s)
      fail "personDet" "PERSONDET_DISABLE=$(ini_get PERSONDET_DISABLE), applied: ${got:-no answer}"
      ;;
  esac
fi
