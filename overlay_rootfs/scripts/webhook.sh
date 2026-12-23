#!/bin/sh

HACK_INI=/tmp/hack.ini
mkdir -p /tmp/log
[ -f /media/mmc/atom-log ] && ATOM_LOG="on"
[ -f /media/mmc/timelapse_hook.sh ] && TIMELAPSE_HOOK="on"
awk '
BEGIN {
  while((getline line < HACK_INI) > 0) {
    pos = index(line, "=");
    if(pos) ENV[substr(line, 1, pos - 1)] = substr(line, pos + 1);
  }
  close(HACK_INI);
  WEBHOOK_URL = ENV["WEBHOOK_URL"];
  # quoted for the shell
  gsub(/\x27/, "\x27\"\x27\"\x27", WEBHOOK_URL);
  WEBHOOK_URL = "\x27" WEBHOOK_URL "\x27";
  "hostname" | getline HOSTNAME;
  close("hostname");
  logDisable = 1;
  lastTimestamp = 0;
  logPause = 0;
  if(ATOM_LOG == "on") logDisable = 0;
  if(ENV["WEBHOOK_INSECURE"] == "on") INSECURE_FLAG = "-k ";
}

/\[webhook\] time_lapse_event/ {
  if(TIMELAPSE_HOOK == "on") {
    split($4, count, "/");
    system("/media/mmc/timelapse_hook.sh " $3 " " count[1] " " count[2] " " $5 " >/dev/null 2>&1 &");
  }
}

/\[webhook\] time_lapse_finish/ {
  split($0, str, / \t*/);
  system("/scripts/timelapse.sh finish " str[3]);
}

/motor reset done./ {
  system("/scripts/motor_init reboot");
  if(!logDisable) print "motor reset done !!!" >> "/tmp/log/atom.log";
  print "motor reset done !!!" >> "/dev/console";
  print > "/tmp/motor_initialize_done";
}

{
  if(!logDisable) {
    timestamp = systime();
    logLength += length($0);
    if(timestamp != lastTimestamp) {
      if(logLength / (timestamp - lastTimestamp) < 1024) {
        logPause = 0;
      } else {
        logPause = 1;
        time = strftime("%Y/%m/%d %H:%M:%S", timestamp);
        printf("%s : --- Logging is suspended ---\n", time) >> "/tmp/log/atom.log";
      }
      logLength = 0;
      lastTimestamp = timestamp;
    }
    if(!logPause) print >> "/tmp/log/atom.log";
  }
}

/\[aiAlgo\] start/ {
  OnvifEvent("motion");
  if(ENV["WEBHOOK_ALARM_EVENT"] == "on") Post("alarmEvent");
}

/alarm_event_handle.*timestamp/ {
  OnvifEvent("motion");
  if(ENV["WEBHOOK_ALARM_EVENT"] == "on") Post("alarmEvent");
}

/(alarm_event_handle).*== readly to alarm ==/ {
  OnvifEvent("motion");
  if(ENV["WEBHOOK_ALARM_EVENT"] == "on") Post("alarmEvent");
}

/\[aiAlgo\] call_TD_Human_Pet_Predict/ {
  gsub(/^.*Predict \[off:[0-9]*\] /, "");
  gsub(/tm:/, "");
  gsub(/\|/, ",");
  gsub(/res:/, ",");
  gsub(/\[/, "");
  gsub(/\]/, "");
  if(ENV["WEBHOOK_ALARM_INFO"] == "on") Post("recognitionNotify", "\"" $0 "\"");
}

/alarm_event_handle.*alarmType/ {
  gsub(/^.*alarmType:/, "");
  type = tolower($0);
  if(type ~ /fire|smoke|co|caution/) {
    OnvifEvent("caution");
  } else if(type ~ /sound|audio|cry/) {
    OnvifEvent("sound");
  }
  if(ENV["WEBHOOK_ALARM_INFO"] == "on") Post("recognitionNotify", "\"" $0 "\"");
}

/\[webhook\] time_lapse_event/ {
  gsub(/^.*time_lapse_event /, "");
  if(ENV["WEBHOOK_TIMELAPSE_EVENT"] == "on") Post("timelapseEvent", "\"" $0 "\"");
}

function Post(event, data) {
  if(ENV["WEBHOOK_URL"] == "") return;
  if(data == "") {
    system("curl -X POST -m 3 -H \x27Content-Type: application/json\x27 -d \x27{\"type\":\"" event "\", \"device\":\"" HOSTNAME "\"}\x27 " INSECURE_FLAG WEBHOOK_URL " > /dev/null 2>&1");
  } else {
    system("curl -X POST -m 3 -H \x27Content-Type: application/json\x27 -d \x27{\"type\":\"" event "\", \"device\":\"" HOSTNAME "\", \"data\":" data "}\x27 " INSECURE_FLAG WEBHOOK_URL " > /dev/null 2>&1");
  }
}

function OnvifEvent(file) {
  system("/scripts/onvif_event.sh trigger " file " >/dev/null 2>&1");
}
' -v HACK_INI=$HACK_INI -v ATOM_LOG=$ATOM_LOG -v TIMELAPSE_HOOK=$TIMELAPSE_HOOK /var/run/atomapp
