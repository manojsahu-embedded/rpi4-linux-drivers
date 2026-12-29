#!/bin/sh
# write/read-back + a 100-byte write at offset 60 (crosses pages 64 and 128)
set -e
echo -n "hello manoj" | sudo dd of=/dev/mseeprom bs=11 count=1 conv=notrunc status=none
sudo dd if=/dev/mseeprom bs=11 count=1 status=none; echo
head -c 100 /dev/urandom > /tmp/t
sudo dd if=/tmp/t of=/dev/mseeprom bs=100 count=1 seek=60 oflag=seek_bytes conv=notrunc status=none
sudo dd if=/dev/mseeprom bs=100 count=1 skip=60 iflag=skip_bytes status=none | cmp - /tmp/t && echo "PASS: page split OK"
