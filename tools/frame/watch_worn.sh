#!/bin/bash
# While the game is really played on the headset: every 5 s the chip speeds, the heat and
# the busiest threads of the whole headset -> ~/lhobvr/worn-load.txt. Ends with the game,
# or after 24 hours without one. Start: nohup ./watch_worn.sh > /dev/null 2>&1 &
cd ~/lhobvr; G=/sys/class/devfreq/3d00000.gpu; seen=; end=$((SECONDS + 86400))
while [ $SECONDS -lt $end ]; do
  if pgrep -f '^[A-Z]:.*LEGOHobbit.exe' > /dev/null; then
    [ -z "$seen" ] && { seen=1; : > worn-load.txt; }
    echo "== $(date +%T) gpu $(cat $G/cur_freq 2>/dev/null) load $(cat /sys/class/kgsl/kgsl-3d0/gpu_busy_percentage 2>/dev/null) cpu $(cat /sys/devices/system/cpu/cpu[0-7]/cpufreq/scaling_cur_freq | tr '\n' ' ') hottest $(cat /sys/class/thermal/thermal_zone*/temp 2>/dev/null | sort -n | tail -1)" >> worn-load.txt
    top -H -b -d 1 -n 2 -w 120 | awk '/^top/{k++} k==2 && $1+0>0 && $9>4 {printf "%s %s %s; ", $9, $12, $13} END {print ""}' >> worn-load.txt
  elif [ -n "$seen" ]; then exit; fi
  sleep 4
done
