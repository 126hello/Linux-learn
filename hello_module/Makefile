KDIR := /home/xuyi5/t113-linux-v1.2-20260403/t113-linux-v1.2/kernel/linux-5.4
PWD := $(shell pwd)

obj-m += hello_module.o

all:
	make -C $(KDIR) M=$(PWD) ARCH=arm CROSS_COMPILE=arm-none-linux-gnueabihf- modules

clean:
	make -C $(KDIR) M=$(PWD) ARCH=arm CROSS_COMPILE=arm-none-linux-gnueabihf- clean
