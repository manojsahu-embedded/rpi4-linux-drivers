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
| `~/rpi/msplat` | Platform driver bound via DT overlay (`compatible = "manoj,msplat"`); reads `label` and `manoj,buffer-size`; creates `/dev/msplat0` | platform_driver, of_match_table, MODULE_DEVICE_TABLE, devm_kzalloc, device_property_read_*, dev_err_probe, miscdevice, simple_read_from_buffer | Built, not tested on HW |

Overlay build: `dtc -@ -I dts -O dtb -o msplat.dtbo msplat-overlay.dts`
Install on Pi: copy to `/boot/firmware/overlays/`, add `dtoverlay=msplat` to `/boot/firmware/config.txt`, reboot.

## Log
- 2026-12-18: Ubuntu installed (dual-boot), toolchain set up, RPi kernel 6.18.68-v8+ built,
  hello / mschar (+ioctl) / msplat built and committed.

## Next
1. msplat + GPIO LED (`led-gpios = <&gpio 17 0>`, devm_gpiod_get, sysfs attribute)
2. I2C client driver for ADS1115 (read trimmer pot)
3. GPIO button IRQ + wait queue (blocking read)
4. When the Pi arrives: flash SD, UART console, deploy kernel + modules, test all drivers
