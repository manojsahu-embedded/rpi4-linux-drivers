# Raspberry Pi 4 Linux kernel drivers

Hands-on Linux device-driver projects on a **Raspberry Pi 4 (BCM2711)** running my own cross-compiled kernel **6.18.68-v8+**.
Every driver is an out-of-tree module, built on an Ubuntu host and tested on real hardware.

| Driver | What it shows | Status |
|---|---|---|
| [`hello_mod`](hello_mod) | module init/exit, cross-build, vermagic | tested on Pi 4 |
| [`mschar`](mschar) | character device: `alloc_chrdev_region`, `cdev`, `class_create`/`device_create`, read/write, mutex, ioctl (`_IO`/`_IOR`) + user-space test | tested on Pi 4 |
| [`msplat`](msplat) | platform driver bound through a **device-tree overlay**; gpiod LED; button **IRQ with delayed-work debounce**; **wait-queue blocking read**, `O_NONBLOCK`; sysfs | tested on Pi 4 |
| [`mseeprom`](mseeprom) | **I²C client driver** for AT24C256: 2-message read (repeated START), **page-split writes**, **ACK polling**, `llseek`, ioctl (info / erase), sysfs + user-space test | tested on Pi 4 |
| [`msadc`](msadc) | **ADS1015/ADS1115 ADC**: ALERT/RDY → GPIO22 **threaded IRQ**, **regmap**, **kfifo**, blocking `read()` + **`poll()`**, power-down when closed, **per-chip match data** (`i2c_get_match_data`), sysfs channel/rate | tested on Pi 4 |
| [`notes/bringup-2026-12-29.md`](notes/bringup-2026-12-29.md) | **Shared-bus bring-up**: msadc (0x48) + mseeprom (0x50) on one I²C bus, page-split test across 64/128, 1600 SPS with 0 overruns, both **autoload at boot** (depmod), decode checked with a **logic analyser** | tested on Pi 4 |

## Measured results

- **Debounce:** 713 raw GPIO interrupts → 19 counted presses (a jumper wire as a worst-case bouncing switch).
- **EEPROM page split:** a 23-byte write across the 64-byte page boundary at offset 64 verified with `hexdump`; 4 ACK polls (~2–4 ms write cycle).
- **EEPROM 32 KB erase:** **4974 ms at 100 kHz → 2364 ms at 400 kHz (2.1×)**. Per page 4.6 ms = 1.5 ms bus + ~3.1 ms write cycle, so the bottleneck moved from the bus to the chip.
- **ADC:** 3277 samples/s at 3300 SPS with 0 kfifo overruns (IRQ → thread → I²C read → kfifo → `poll`), 3297 mV on a 3.3 V input.
- **Debugging with ftrace:** IRQs spaced exactly 7.79 ms at a configured "8 SPS" + raw values always ending in hex 0 → the "ADS1115" board actually carries a 12-bit **ADS1015**; fixed with per-chip DT match data.

## Setup

- **Host:** Ubuntu 26.04, `aarch64-linux-gnu-gcc`, `dtc`
- **Target:** Raspberry Pi 4 (4 GB), Raspberry Pi OS Lite 64-bit, serial console on the UART (GPIO14/15)
- **Kernel:** [raspberrypi/linux](https://github.com/raspberrypi/linux), `bcm2711_defconfig`, 6.18.68-v8+

## Build and run

```sh
# kernel (once)
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- bcm2711_defconfig
make ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j$(nproc) Image modules dtbs

# a driver (KDIR defaults to ~/rpi/linux)
cd mseeprom
make
dtc -@ -I dts -O dtb -o mseeprom.dtbo mseeprom-overlay.dts

# on the Pi
sudo cp mseeprom.dtbo /boot/firmware/overlays/
echo "dtoverlay=mseeprom" | sudo tee -a /boot/firmware/config.txt   # then reboot
sudo install -D -m 644 mseeprom.ko /lib/modules/$(uname -r)/extra/mseeprom.ko && sudo depmod -a   # optional: autoload at every boot
sudo modprobe mseeprom      # load now (or: sudo insmod mseeprom.ko)
```

## Wiring

| Device | Pi 4 header |
|---|---|
| UART console | GND pin 6, TXD pin 8 (GPIO14), RXD pin 10 (GPIO15) |
| LED | GPIO17 (pin 11) → 330 Ω → LED → GND (pin 9) |
| Button | GPIO27 (pin 13) ↔ GND (pin 14), internal pull-up |
| AT24C256 EEPROM | VCC pin 1 (3.3 V), SDA pin 3, SCL pin 5, GND pin 25 |

## Notes

- [`notes/NOTES.md`](notes/NOTES.md): build log, roadmap, **troubleshooting and lessons learned**

## Interrupts, locking and debugging labs

Small out-of-tree modules, each reproducing one real-world problem and the tool that finds it.

| Module | Topic | What it shows |
|---|---|---|
| `msirq` (+ overlay) | Bottom halves with a real GPIO IRQ | ISR ~1 µs; tasklet / BH workqueue ~5 µs; threaded IRQ / workqueue ~8 µs; timer_list waits for the 4 ms tick |
| `msrace` | Race conditions | `counter++` on 4 CPUs loses ~73 % of updates; fixed with mutex, spinlock, `atomic_t` |
| `msdead` | ISR vs thread on one spinlock | `spin_lock` would deadlock on the same CPU; `spin_lock_irqsave` fixes it; deliberate hang captured with RCU stall + pstore |
| `msbank` | Mutex exercise | lost updates without a lock, correct balance with `DEFINE_MUTEX` |
| `msctx` + `spin` | IRQ entry/exit | `get_irq_regs()` shows the interrupted task, PC and exception level; user PCs decoded with addr2line |
| `msoops` | Crash analysis | NULL write → oops → pstore record → decoded with nm / objdump |
| `msbhlock` | Task vs timer softirq | `spin_lock` would deadlock 227/250 timer runs on the same CPU; `spin_lock_bh` fixes it, timer runs inside `spin_unlock_bh()` (197 loops = 197 timer runs) |
| `msabba` | ABBA deadlock | two mutexes in opposite order; found with `ps` D state, `/proc/PID/stack`, sysrq w and the hung-task detector ("blocked on a mutex likely owned by") |
| `msmem` | Memory bugs | silent without tools; with `slub_debug=FZPU`: redzone, poison and double-free reports; leak call site from `alloc_traces` (`6000 msmem_leak+0x4c`) |

Debugging tools used: `/proc/interrupts`, ftrace / trace-cmd, function_graph, `/proc/PID/stack`, sysrq w, hung-task detector, RCU stall detector, pstore/ramoops, objdump / nm / addr2line, `slub_debug`, slabinfo / slabtop, `alloc_traces`.

## Roadmap

ADS1115 ADC with ALERT/RDY interrupt (threaded IRQ, kfifo, `poll`) · SPI device · serdev UART (GPS) · `mmap` / DMA buffers · port to IIO / nvmem · an upstream patch

## License

GPL-2.0. See [LICENSE](LICENSE).

---
**Manoj Sahu**: embedded firmware and BSP engineer (AURIX RTOS, embedded Linux)

| rt/prio_inv.c | User-space RT demo: priority inversion vs PTHREAD_PRIO_INHERIT (3 SCHED_FIFO threads on one CPU). On my Pi 4, H waited 540.6 ms with a normal mutex and 40.4 ms with priority inheritance. Run: `sudo ./prio_inv none` / `sudo ./prio_inv pi` |
