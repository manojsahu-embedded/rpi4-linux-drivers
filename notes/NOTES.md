# Raspberry Pi 4 Linux driver learning – notes

## Host
- ThinkPad E14 Gen 5 (i7-1355U, 16 GB), hostname `sahu`
- Ubuntu 26.04.1 LTS dual-boot with Windows 11 (BitLocker on C:)
- Secure Boot on: the host won't load unsigned modules (doesn't affect Pi modules)
- Cross toolchain: `aarch64-linux-gnu-gcc` (crossbuild-essential-arm64), `dtc`
- Tools: picocom, i2c-tools, pulseview, rpi-imager; user in `dialout`

## Target
- Raspberry Pi 4 (4 GB): on order
- Plan: Raspberry Pi OS Lite (64-bit), serial console via 3.3 V USB-UART
  (GND pin 6, Pi TX GPIO14 pin 8, Pi RX GPIO15 pin 10), adapter = CDC-ACM -> `picocom -b 115200 /dev/ttyACM0`, Pi console on ttyS0

## Kernel
- Source: https://github.com/raspberrypi/linux (shallow clone, default branch) in `~/rpi/linux`
- Version (`make kernelrelease`): **6.18.68-v8+**
- Configure:
  `make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- bcm2711_defconfig`
- Build:
  `make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j$(nproc) Image modules dtbs`
- Outputs: `arch/arm64/boot/Image`, `arch/arm64/boot/dts/broadcom/bcm2711-rpi-4-b.dtb`

## Out-of-tree module build
Makefile template (recipe lines start with a Tab):

    obj-m += <name>.o
    KDIR ?= $(HOME)/rpi/linux
    all:
    	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
    clean:
    	$(MAKE) -C $(KDIR) M=$(PWD) clean

Check: `modinfo <name>.ko` – vermagic must match the kernel above.

## Drivers
| Repo | What it does | Key APIs | Status |
|---|---|---|---|
| `~/rpi/hello_mod` | Prints on load/unload | module_init/exit, pr_info | Tested on Pi 4 (6.18.68-v8+), 2026-12-23 |
| `~/rpi/mschar` | `/dev/mschar`, 256-byte buffer; write stores, read returns; ioctl CLEAR / GET_LEN; `test_mschar` user app | alloc_chrdev_region, cdev, class_create, device_create, copy_to/from_user, mutex, unlocked_ioctl, _IO/_IOR | Tested on Pi 4: test_mschar OK, major 236, 2026-12-23 |
| `~/rpi/msplat` | Platform driver bound via DT overlay (`compatible = "manoj,msplat"`); reads `label`, `manoj,buffer-size`, `led-gpios`; `/dev/msplat0` buffer, writing `1`/`0` switches LED on GPIO17; sysfs `/sys/bus/platform/devices/msplat/led` | platform_driver, of_match_table, MODULE_DEVICE_TABLE, devm_kzalloc, device_property_read_*, dev_err_probe, miscdevice, devm_gpiod_get, gpiod_set_value_cansleep, DEVICE_ATTR_RW, dev_groups, sysfs_emit | Tested on Pi 4 2026-12-23: probe via DT, LED sysfs OK, button irq 59, 713 IRQs -> 19 presses (debounce) |
| `~/rpi/mseeprom` | AT24C256 I2C EEPROM via DT overlay on i2c1 @0x50 (`compatible = "manoj,ms24c256"`, `size`, `pagesize`); `/dev/mseeprom` read/write/llseek, page-split writes, ACK polling; sysfs `size`, `pagesize`, `last_polls` | i2c_driver, i2c_transfer (2-msg read, repeated START), i2c_smbus_read_byte, fixed_size_llseek, memdup_user, mutex, dev_err_probe | ioctl GET_INFO / GET_POLLS / ERASE (FMODE_WRITE check, fatal_signal_pending, compat_ptr_ioctl) + test_mseeprom. Tested on Pi 4 2026-12-24: full erase 4974 ms @100 kHz (~9.7 ms/page = 5.9 ms bus + ~4 ms write cycle); 0x50 probed, 23-byte write at 60 crossed page 64 intact (2 page writes, last_polls=4, ~9.8 ms) |

Overlay build: `dtc -@ -I dts -O dtb -o msplat.dtbo msplat-overlay.dts`
Install on Pi: copy to `/boot/firmware/overlays/`, add `dtoverlay=msplat` to `/boot/firmware/config.txt`, reboot.

## Log
- 2026-12-18: Ubuntu installed (dual-boot), toolchain set up, RPi kernel 6.18.68-v8+ built,
  hello / mschar (+ioctl) / msplat built and committed.

- 2026-12-23: USB-UART received (shows as /dev/ttyACM0, cdc_acm). Serial console working: Debian 13, login on ttyS0.

- 2026-12-23: Phase B done. Own kernel 6.18.68-v8+ boots (kernel=kernel-msahu.img in config.txt, stock kernel kept as fallback; modules extracted into /lib/modules). hello + mschar loaded, test_mschar passed.

- 2026-12-23: Project 1 verified on Pi 4: msplat overlay + driver, LED via /dev and sysfs, button (jumper on pin 13 -> pin 14) with debounced IRQ and blocking read.

- 2026-12-24: I2C enabled (dtparam=i2c_arm=on + i2c-dev in /etc/modules-load.d). i2c-1 = bcm2835 @7e804000, IRQ 43 (GICv2 149 Level); i2c-20/21 = HDMI DDC. mseeprom overlay creates 1-0050; probe correctly fails with no chip.

- 2026-12-24: EEPROM module wired (VCC pin1, SDA pin3, SCL pin5, GND pin25); i2cdetect: 0x50 (array) + 0x58 (ID/serial area); mseeprom page-split write verified with hexdump.

- 2026-12-24: mseeprom ioctl + test_mseeprom OK; erase 32 KB = 4974 ms at 100 kHz. Bus time dominates: 66 bytes x 9 bits / 100 kHz = 5.9 ms per page.

- 2026-12-24: I2C1 at 400 kHz (dtparam=i2c_arm_baudrate=400000, verified via /sys/bus/i2c/devices/i2c-1/of_node/clock-frequency). Full erase 2364 ms vs 4974 ms at 100 kHz (2.1x): per page 4.62 ms = 1.49 ms bus + ~3.1 ms write cycle. Bottleneck moved from bus to EEPROM write cycle.

- 2026-12-24: ADS1115 module wired (VDD pin1, GND pin9, SCL pin5, SDA pin3, ALERT pin15/GPIO22); i2cdetect 0x48; manual single-shot via i2cset/i2cget: A0 at pin17 = 0x6710 = 3.298 V; floating inputs ~0.55-0.6 V.

- 2026-12-24: Project 3 msadc tested: ADS1015 detected via match data; 128/1576/3277 samples in 1 s at 128/1600/3300 SPS, 0 overruns; poll() test 3281 samples, avg 3297 mV.

## Troubleshooting & lessons

### 2026-12-21 · Pi 4 "not booting": not visible on the network after flashing
- **Symptom:** power on, red LED on, green LED blinking; `nmap -sn 192.168.1.0/24` shows only the router and laptop; `ssh` impossible.
- **Wrong guesses:** image written to the pen drive instead of the SD card; damaged FAT boot partition; LED error code. All ruled out by checking the card.
- **Checks that narrowed it down:**
  - `lsblk -o NAME,SIZE,FSTYPE,LABEL,MOUNTPOINTS`: card = `sda` (59.5G) with `bootfs` + `rootfs`.
  - `ls bootfs`: `start4.elf`, `fixup4.dat`, `kernel8.img`, `config.txt`, `cmdline.txt` all present, so the boot files were fine.
  - `grep -v '^#' bootfs/network-config` and `bootfs/user-data`: **empty**, only the commented template.
- **Root cause:** current Pi OS applies hostname, user, Wi-Fi and SSH through **cloud-init** (`user-data`, `network-config` on the FAT boot partition). Raspberry Pi Imager **1.8.5 (apt)** and **1.9.6 (snap)** did not write these files. The Pi booted with no Wi-Fi, no user and SSH off, so it was invisible.
- **Fix:** wrote `user-data` (hostname `rpi4`, user `manoj` with `openssl passwd -6` hash, `ssh_pwauth`, `runcmd: systemctl enable --now ssh`) and `network-config` (netplan v2: `wlan0` -> `<home-wifi>`, `eth0` DHCP backup) by hand, plus `touch bootfs/ssh`. Pi joined Wi-Fi at <pi-ip> and SSH worked.
- **Lesson:** "no network" does not mean "no boot". Without a console you cannot tell them apart. Always have a serial console (UART) on a new board, and verify config files on the card before booting.

### Quick log (small issues)
| Date | Symptom | Cause | Fix / lesson |
|---|---|---|---|
| 2026-12-18 | `cat Makefile`: no such file | `printf ... > Makefile` was pasted but never executed | Check with `ls` / `cat -A Makefile` (recipe lines must start with `^I` = Tab) |
| 2026-12-18 | git author saved as "Manoj" only | `git config user.name Manoj Sahu` without quotes | Quote values with spaces; fix the commit with `git commit --amend --reset-author --no-edit` |
| 2026-12-18 | External monitor blank on Ubuntu | Display not enabled after first boot | `Super+P` (mirror/join) or Settings -> Displays |
| 2026-12-21 | `rpi-imager`: `/usr/bin/rpi-imager: No such file` after snap install | bash cached the old (removed) apt path | `hash -r` or open a new terminal (snap lives in `/snap/bin`) |
| 2026-12-21 | `/media/manoj/bootfs` not found | Imager ejects the card; newer Ubuntu mounts under `/run/media/$USER` | Re-insert the card; find the mount point with `lsblk -o NAME,LABEL,MOUNTPOINTS` |
| 2026-12-21 | `lsblk` shows `sda 0B` | Card ejected in software, reader still attached | Physically remove and re-insert the card |
| 2026-12-21 | `ssh manoj@192.168.1.1`: connection refused | .1 is the router, not the Pi | Find the Pi with `nmap -sn`, `ping rpi4.local` |
| 2026-12-21 | `scp`: no such file / `manoj@rpi4:~: command not found` / `./hello` not found | Ran in the wrong terminal; pasted the prompt text | Check the prompt first (`sahu` = laptop, `rpi4` = Pi); `scp` runs where the file is; never copy `user@host:~ $` |
| 2026-12-23 | `insmod mschar`: No such file or directory | insmod needs a file path, not a module name | `sudo insmod ./mschar.ko`; `modprobe` takes names from /lib/modules |
| 2026-12-23 | DT node had no button-gpios; dmesg "LED gpio ready" | Button version of msplat was never built/committed on the laptop | Check `git log --oneline` and `ls /proc/device-tree/<node>/` before testing on HW |
| 2026-12-24 | `/dev/i2c-1` missing after dtparam=i2c_arm=on | `i2c-dev` module not loaded (raspi-config normally does it) | `modprobe i2c-dev` + `/etc/modules-load.d/i2c-dev.conf`; only needed for i2c-tools, not kernel drivers |
| 2026-12-24 | `cp: cannot stat mseeprom.dtbo` on Pi | build + scp on laptop not done first | Order: build on laptop -> scp -> install on Pi -> reboot |
| 2026-12-24 | ADS1115 A0 read 0 V with wire "on pin 17" | Jumper one pin off (0 V neighbour); floating inputs read ~0.55 V, a solid 0 V means connected to something at 0 V | Read all channels to locate the wire; drive a suspect GPIO high with `pinctrl` to test; recount pins from pin 15 on the inner row |
| 2026-12-24 | msadc: 1577 IRQs/s at "128 SPS", 128/s at "8 SPS" | Board carries an ADS1015 (12-bit, different DR table), not ADS1115. Proof: ftrace showed even 7.79 ms spacing; raw values always multiple of 16 | Per-chip `.data` in of_device_id / i2c_device_id + `i2c_get_match_data()`; measure (ftrace) before fixing: first guess (ringing) was wrong |

## Roadmap
| # | Project | New topics | Hardware | Status |
|---|---|---|---|---|
| 1 | GPIO LED + button | platform driver, gpiod, IRQ, debounce, wait queue | LED, button | LED done (msplat); button next |
| 2 | AT24C256 EEPROM | I2C client, char dev, llseek, page write, ACK polling, mutex, ioctl, sysfs | ordered | Done, tested on Pi 4 |
| 3 | ADS1115 ADC | threaded IRQ (ALERT/RDY), kfifo, blocking read, poll, regmap; compare with ADS7138 on AURIX and mainline ti-ads1015 (IIO) | ADS1115 (ALERT/RDY broken out), 0x48 | Done (ADS1015 on board), tested on Pi 4 |
| 4 | SPI: W25Q32 flash or MCP3008 | spi_driver, spi_message, full duplex, DMA-safe buffers | module | – |
| 5 | UART: NEO-6M GPS | serdev, kernel byte stream, NMEA parsing | GPS module | – |
| 6 | mmap + buffer sharing | remap_pfn_range, dma_alloc_coherent, zero copy | none | – |
| 7 | Port one driver to its subsystem | IIO (ADC) or nvmem (EEPROM) | none | – |
| 8 | Upstream a small patch | checkpatch, git send-email, review | none | – |
- 2026-12-18: msplat: GPIO LED added (overlay `led-gpios = <&gpio 17 0>`).
  Wiring: GPIO17 (pin 11) -> 330 ohm -> LED long leg; LED short leg -> GND (pin 9).

## Next
1. I2C client driver for ADS1115 (read trimmer pot)
2. GPIO button IRQ + wait queue (blocking read)
3. When the Pi arrives: flash SD, UART console, deploy kernel + modules, test all drivers

### Lesson 1 – interrupt contexts & tracing (msplat)
- trace_ctx module param (0644, runtime): ISR = hardirq, current=swapper; work = kworker (CPU0/3); read = cat.
- /proc/interrupts: 1 touch = 8–64 edges (bounce); IRQ 42 shared mmc0/mmc1; xhci = PCIe MSI.
- ftrace events: ISR 2–5 µs (flags d.h); work 20 ms after LAST edge; wake-up via IPI to CPU2 (~21 µs).
- function_graph: ISR = mod_delayed_work only; printk in ISR → 118 µs (!). Lone edge 6 µs vs bounce 15 µs (timer cancel).
- trace-cmd record/report = same ftrace, saved to trace.dat (KernelShark).

### Lesson 3 – race conditions (msrace)
- 4 kthreads × 1M increments. none: ~73% lost, varies per run; mutex/spinlock/atomic: exact 4M.
- Time: atomic ~216 ms < mutex ~410 ms < spinlock ~656 ms (qspinlock FIFO-fair → cache line moves every handoff; mutex allows lock stealing).
- Bug found: kthread_stop() before the thread ran → threadfn never executed (lost exactly 1M). Fix: completion per thread, wait, then kthread_stop.
- Rule: choose lock by context (sleep → mutex, ISR → spin_lock_irqsave, single counter → atomic_t), not by benchmark.

### Lesson 4 – ISR + thread sharing data (msdead)
- Worker pinned to CPU0 (GPIO IRQ CPU). none: 98.7% torn · spin_lock: 95.6% of IRQs would deadlock · irqsave: correct, ISR lat 3/8 µs (5 µs hold), 51/103 µs (100 µs hold).
- Real deadlock (mode 3): -110 firmware/SDIO timeouts after ~3 s, RCU stall at 21 s, no CPU0 backtrace (GICv2, no pseudo-NMI), panic_on_rcu_stall + panic=10 → auto reboot.
- Black box: dtoverlay=ramoops-pi4,total-size=0x20000,record-size=0x10000,console-size=0x8000 → logs in /var/lib/systemd/pstore/ (systemd-pstore). Default record → -28.
- Own bug: detector recorded owner after taking the lock → race → real hang. Rule: ISR takes lock → process context must use spin_lock_irqsave.
