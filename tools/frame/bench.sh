#!/bin/bash
# Runs ON the Steam Frame (see docs/STANDALONE_FRAME.md): start the game with the test
# profile (copied saves, stand-in headset), load slot 1, stand 10 s, walk 20 s, print the
# speed, close it. Usage: bench.sh LABEL WIDTH HEIGHT "Key=Value ..." "ini line; ini line"
L=$1; W=$2; H=$3; KV=$4; X=$5
D=$(ls -d /run/media/steamos/*/steamapps/common/"LEGO - The Hobbit" ~/.local/share/Steam/steamapps/common/"LEGO - The Hobbit" 2>/dev/null | head -1)
B=~/lhobvr; P="$D/lhobvr-test-profile"; C="$P/Warner Bros. Interactive Entertainment/LEGO The Hobbit"; log="$D/lhobvr.log"
export XDG_RUNTIME_DIR=/run/user/$(id -u)
if pgrep -f '^[A-Z]:.*LEGOHobbit.exe' >/dev/null; then echo "a game is running: not touching it"; exit 1; fi
sums() { find ~/.local/share/Steam/userdata/*/285160/remote -type f -exec sha256sum {} + | sort; }
before=$(sums)
[ -f "$D/lhobvr.ini.player" ] || cp -p "$D/lhobvr.ini" "$D/lhobvr.ini.player"
mkdir -p "$C"; rm -rf "$P/cloud"; cp -r $B/bench-save "$P/cloud"; rm -f "$P/lhobvr-game-settings.txt"
python3 - "$B/stock-pcconfig.txt" "$C/pcconfig.txt" $W $H $KV <<'P'
import sys
a=sys.argv; w={'ScreenWidth':a[3],'ScreenHeight':a[4],'WindowWidth':a[3],'WindowHeight':a[4]}
w.update(x.split('=') for x in a[5:])
o=[(k.ljust(30)+w[k] if (k:=(l.split() or [''])[0]) in w else l) for l in open(a[1]).read().splitlines()]
open(a[2],'w',newline='\r\n').write('\n'.join(o)+'\n')
P
{ printf 'dev.test_profile = true\ndev.input_inject = true\ndev.fake_headset = true\nvr.render_resolution = game\ndiagnostics.gpu_time = true\nvr.pair_same_moment = false\nvr.headset_clock = false\nplay.view = game_camera\n'; echo "$X" | tr ';' '\n' | sed 's/^ *//'; } > "$D/lhobvr.ini"
rm -f "$log"; t0=$(date +%s); steam -applaunch 285160 >/dev/null 2>&1 &
fin() { for s in TERM KILL; do p=$(pgrep -f '^[A-Z]:.*LEGOHobbit.exe') && kill -$s $p; sleep 2; done
  cp "$log" $B/bench-$L.log 2>/dev/null; cp -p "$D/lhobvr.ini.player" "$D/lhobvr.ini"; rm -f "$D/lhobvr.ini.player" "$D/lhobvr_press"
  [ "$before" = "$(sums)" ] && echo "real saves unchanged" || echo "!! REAL SAVES CHANGED"; }
# Steam can start the game minutes late (headset asleep): catch it while the test settings are still in place
late() { for i in $(seq 1 90); do pgrep -f '^[A-Z]:.*LEGOHobbit.exe' >/dev/null && { echo "late start closed"; return; }; sleep 1; done; }
trap fin EXIT
el() { echo $(( $(date +%s) - t0 )); }
clocks() { while sleep 0.5; do echo $(cat /sys/class/devfreq/*gpu/cur_freq /sys/devices/system/cpu/cpufreq/policy{2,5,7}/scaling_cur_freq /sys/class/devfreq/*gpu/max_freq) $(cat /sys/class/thermal/thermal_zone*/temp 2>/dev/null | sort -n | tail -1); done; }
mem() { grep -a 'speed: ' "$log" 2>/dev/null | tail -1 | sed -E 's/.*space ([0-9]+) MB.*/\1/'; }
n() { grep -ac 'speed: ' "$log"; }
until grep -aq 'first frame presented' "$log" 2>/dev/null; do [ $(el) -gt 60 ] && { echo "no first frame"; late; exit 1; }; sleep 1; done
grep -aq 'test_profile: on' "$log" || { echo "test profile is not on"; exit 1; }
while ! grep -aq 'outside-view fade eye' "$log"; do  # the first 3D picture: in the level
  [ $(el) -gt ${LIMIT:-240} ] && { echo "$L: not in the level, free $(mem)"; touch "$D/lhobvr_shot"; sleep 2; cp "$D/lhobvr_shot.bmp" $B/shot-$L.bmp; exit 1; }
  [ -n "$SHOTS" ] && { k=$((k+1)); touch "$D/lhobvr_shot"; sleep 1.2; mv "$D/lhobvr_shot.bmp" $B/menu-$L-$(printf %02d $k).bmp 2>/dev/null; }
  echo 'a wait:2000' > "$D/lhobvr_press"; sleep 2.2; done
echo "world loading after $(el) s"; s=$(n); while [ $(( $(n) - s )) -lt 5 ]; do sleep 0.5; done
a=$(n); while [ $(( $(n) - a )) -lt 2 ]; do sleep 0.3; done
clocks > $B/clocks-$L.txt & CK=$!
( sleep 10; G=$(pgrep -f '^[A-Z]:.*LEGOHobbit.exe' | head -1); top -H -b -d 5 -n 2 -p $G > $B/threads-$L.txt; top -b -d 3 -n 2 > $B/procs-$L.txt ) 2>/dev/null &
echo 'ldown:9000 lleft:3000 ldown:8000' > "$D/lhobvr_press"; sleep 0.3; b=$(n); while [ $(( $(n) - b )) -lt 4 ]; do sleep 0.3; done
kill $CK
# EYES=1 (needs diagnostics.recon): both eyes' pictures, made by the mod and then drawn by the game
eyes() { touch "$D/lhobvr_eyeshot"; sleep 5; for e in 0 1; do mv "$D/lhobvr_eye$e.bmp" $B/eye-$1-$e.bmp; done; }
[ -n "$EYES" ] && { eyes made; sed -i 's/^vr.second_eye = .*/vr.second_eye = drawn/' "$D/lhobvr.ini"; sleep 4; eyes drawn; }
[ -n "$SHOT" ] && { touch "$D/lhobvr_shot"; touch "$D/lhobvr_hudshot"; sleep 3; cp "$D/lhobvr_shot.bmp" $B/shot-$L.bmp; mv "$D/lhobvr_hud.bmp" $B/hud-$L.bmp 2>/dev/null; rm -f "$D/lhobvr_hudshot"; }
echo "== $L ${W}x$H $KV | $X"; grep -a 'speed: ' "$log" | tail -6 | sed -E 's/.*speed: ([0-9.]+) fps.*avg ([0-9.]+).*p99 ([0-9.]+).*(game [0-9.]+) present.*(gpu [0-9.]+).*(mod [0-9.]+).*/\1 a second, \2 ms (p99 \3) \4 \5 \6/'
grep -a 'per published pair' "$log" | tail -1 | grep -o 'waiting.*'
awk '{g+=$1;a+=$2;b+=$3;c+=$4;m=$5;if($6>t)t=$6;n++} END {printf "clocks: graphics %.0f of %.0f MHz, processor %.0f %.0f %.0f MHz, hottest %.0f C\n",g/n/1e6,m/1e6,a/n/1e3,b/n/1e3,c/n/1e3,t/1e3}' $B/clocks-$L.txt
echo 'busiest threads of the game:'; awk '/^top/{k++} k==2 && $1+0>0 {print $9"%", $12, $13}' $B/threads-$L.txt | head -6 | tr '\n' ';'; echo
