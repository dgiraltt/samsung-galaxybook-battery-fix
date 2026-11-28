obj-m += galaxybook_battery_fix.o

KVER ?= $(shell uname -r)
KDIR ?= /lib/modules/$(KVER)/build
LLVM_FLAG := $(shell grep -q CONFIG_CC_IS_CLANG=y $(KDIR)/.config 2>/dev/null && echo LLVM=1)

all:
	$(MAKE) $(LLVM_FLAG) -C $(KDIR) M=$(CURDIR) modules

clean:
	$(MAKE) $(LLVM_FLAG) -C $(KDIR) M=$(CURDIR) clean
