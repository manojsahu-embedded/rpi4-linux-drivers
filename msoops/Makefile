obj-m += msoops.o
KDIR ?= $(HOME)/rpi/linux

all:
	$(MAKE) -C $(KDIR) M=$(PWD) ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
ccflags-y += -g
