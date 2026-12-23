# play.sh <build> <salida> <borrar?>: titulo -> arcade -> pelea
HERE=$(cd "$(dirname "$0")" && pwd); B=$1; O=$2; [ "$3" = nuevo ] && rm -rf $O; mkdir -p $O/run; cd $O; rm -f p*.png; export XDG_RUNTIME_DIR=$O/run SDL_AUDIODRIVER=dummy DISPLAY=:77
$B/Street_Fighter_EX2_Plus --no-launcher --memcard-dir $O/saves > o.txt 2>&1 & P=$!
K="python3 $HERE/key.py"; n=0; shot(){ n=$((n+1)); import -window root p$(printf %02d $n).png; }
sleep 14; $K Return =1; shot; $K Return =2; shot; $K Return =3; shot; $K Return =3; shot; $K x =2 x =2; shot; $K x =2 x =4; shot
for i in $(seq 1 ${N:-6}); do $K Right:.6 z a =.3 Right:.4 x s z =.5 a =1; shot; done
a=$(awk '{print $14+$15}' /proc/$P/stat); sleep 10; b=$(awk '{print $14+$15}' /proc/$P/stat); echo "cpu 10s: $((b-a)) ticks; $(grep VmRSS /proc/$P/status)"; kill -INT $P; sleep 3; kill -9 $P 2>/dev/null
grep -a "sfex:\|guest inst\|rror" o.txt | grep -v botones | cut -c1-170; ls -la data 2>/dev/null | head; montage p*.png -resize 420x -tile 4x -geometry +3+3 m.png
