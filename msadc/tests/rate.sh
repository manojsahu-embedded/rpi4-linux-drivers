#!/bin/sh
# samples per second at each rate; overruns must stay 0
D=/sys/bus/i2c/devices/1-0048
for r in 128 1600; do
  echo $r | sudo tee $D/rate >/dev/null
  n=$(sudo timeout 1 cat /dev/msadc | wc -l)
  echo "rate=$r lines=$n overruns=$(cat $D/overruns)"
done
echo 128 | sudo tee $D/rate >/dev/null
