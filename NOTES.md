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
  (GND pin 6, Pi TX GPIO14 pin 8, Pi RX GPIO15 pin 10), `picocom -b 115200 /dev/ttyUSB0`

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
| `~/rpi/hello_mod` | Prints on load/unload | module_init/exit, pr_info | Built, not tested on HW |
| `~/rpi/mschar` | `/dev/mschar`, 256-byte buffer; write stores, read returns; ioctl CLEAR / GET_LEN; `test_mschar` user app | alloc_chrdev_region, cdev, class_create, device_create, copy_to/from_user, mutex, unlocked_ioctl, _IO/_IOR | Built, not tested on HW |
| `~/rpi/msplat` | Platform driver bound via DT overlay (`compatible = "manoj,msplat"`); reads `label`, `manoj,buffer-size`, `led-gpios`; `/dev/msplat0` buffer, writing `1`/`0` switches LED on GPIO17; sysfs `/sys/bus/platform/devices/msplat/led` | platform_driver, of_match_table, MODULE_DEVICE_TABLE, devm_kzalloc, device_property_read_*, dev_err_probe, miscdevice, devm_gpiod_get, gpiod_set_value_cansleep, DEVICE_ATTR_RW, dev_groups, sysfs_emit | Built, not tested on HW |

Overlay build: `dtc -@ -I dts -O dtb -o msplat.dtbo msplat-overlay.dts`
Install on Pi: copy to `/boot/firmware/overlays/`, add `dtoverlay=msplat` to `/boot/firmware/config.txt`, reboot.

## Log
- 2026-12-18: Ubuntu installed (dual-boot), toolchain set up, RPi kernel 6.18.68-v8+ built,
  hello / mschar (+ioctl) / msplat built and committed.

## Roadmap
| # | Project | New topics | Hardware | Status |
|---|---|---|---|---|
| 1 | GPIO LED + button | platform driver, gpiod, IRQ, debounce, wait queue | LED, button | LED done (msplat); button next |
| 2 | AT24C256 EEPROM | I2C client, char dev, llseek, page write, ACK polling, mutex, ioctl, sysfs | ordered | – |
| 3 | ADS1115 ADC | threaded IRQ (ALERT/RDY), kfifo, blocking read, poll, regmap; compare with ADS7138 on AURIX and mainline ti-ads1015 (IIO) | ADS1115 (ALERT/RDY broken out), 0x48 | – |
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
