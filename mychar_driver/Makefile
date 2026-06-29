obj-m += mychar_driver2.o

KDIR := /home/xuyi5/t113-linux-v1.2-20260403/t113-linux-v1.2/kernel/linux-5.4
CROSS_COMPILE := arm-none-linux-gnueabihf-
PWD := $(shell pwd)
ccflags-y += -fno-stack-protector
all:
	make -C $(KDIR) M=$(PWD) ARCH=arm CROSS_COMPILE=$(CROSS_COMPILE) modules

clean:
	make -C $(KDIR) M=$(PWD) ARCH=arm CROSS_COMPILE=$(CROSS_COMPILE) clean

