#!/bin/sh
# after a reboot: load msadc + mseeprom, bind any device still unbound
sudo modprobe -a msadc mseeprom
for d in msadc:1-0048 mseeprom:1-0050; do
  drv=${d%%:*}; dev=${d##*:}
  [ -e /sys/bus/i2c/devices/$dev/driver ] || echo $dev | sudo tee /sys/bus/i2c/drivers/$drv/bind
done
sudo dmesg | grep -E 'msadc|mseeprom' | tail -4
