#!/bin/bash
# Within the robot's desktop: one round of the app. Started by run.sh.
here=$(dirname "$0")
if [ "$PHASE" = 21 ]; then # alarms: a notification service of its own, then a start by the alarm
    LC_ALL= LC_TIME=en_GB.UTF-8 python3 -I "$here/noted.py" > "$OUT/noted.log" 2>&1 & noted=$!
    timeout 45 "$1" > "$OUT/app.log" 2>&1
    sleep 6; PHASE=22 timeout 15 "$1" >> "$OUT/app.log" 2>&1; kill $noted
else
    timeout 75 "$1" > "$OUT/app.log" 2>&1
fi
