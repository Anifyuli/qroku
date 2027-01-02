#!/bin/bash
# Within the robot's desktop: one round of the app. Started by run.sh.
here=$(dirname "$0")
if [ "$PHASE" = 21 ]; then # alarms: a notification service of its own, then a start by the alarm
    LC_ALL= LC_TIME=en_GB.UTF-8 python3 -I "$here/noted.py" > "$OUT/noted.log" 2>&1 & noted=$!
    timeout 45 "$1" > "$OUT/app.log" 2>&1
    sleep 6; PHASE=22 timeout 15 "$1" >> "$OUT/app.log" 2>&1; kill $noted
elif [ "$PHASE" = 35 ]; then # an update: the click on its notification starts the new one
    LC_ALL= LC_TIME=en_GB.UTF-8 python3 -I "$here/noted.py" > "$OUT/noted.log" 2>&1 & noted=$!
    timeout 45 "$1" > "$OUT/app.log" 2>&1; echo "first ended: $?" >> "$OUT/app.log"
    for i in $(seq 20); do sleep 1; [ "$(grep -c passed "$OUT/app.log")" -ge 2 ] && break; done
    [ "$(grep -c passed "$OUT/app.log")" -ge 2 ] || echo "FAIL: it did not start again" >> "$OUT/app.log"
    kill $noted
else
    timeout 75 "$1" > "$OUT/app.log" 2>&1
fi
