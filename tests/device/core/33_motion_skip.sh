# Motion detection frame skip: libcallback passes 1 of MOTION_FRAME_SKIP frames to the motion detection
# of iCamera_app. "motionSkip" returns the value that is applied. Read only.
# 動体検知の間引き: 反映されている値が MOTION_FRAME_SKIP と同じか（読み出しのみ）

want=$(ini_get MOTION_FRAME_SKIP)
want=${want:-1}
got=$(remote '/scripts/cmd motionSkip' | tr -d '\0\r\n')
if [ "$got" = "$want" ]; then
  pass "motionSkip: 1/$want frames"
else
  fail "motionSkip" "MOTION_FRAME_SKIP=$want, applied: ${got:-no answer}"
fi
