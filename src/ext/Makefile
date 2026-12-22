# Build a platform extension (Linux or WSL; docs/extensions.md):
#   make -C OMKit/src/ext EXT=hellox            -> OMKit/build/ext/HELLOX.OMX
# EXT: the extension's name; EXTDIR: its source folder (default ../platform/$(PLATFORM)/ext/$(EXT)), for one kept outside
# this tree: make -C OMKit/src/ext EXT=mine EXTDIR=/path/to/mine OUT=/path/to/out
# An extension sees the module API (src/sdk/include), the extension API (src/ext/include) and its platform's firmware
# symbols (src/platform/<platform>/fw.ld); its *.c, *.s and *.ld (firmware addresses fw.ld does not have) are linked. The platform tag in the file is the driver's name:
# the platform's folder with a space for the slash ("om5m2 fw1100"). BUILD=release or debug as for modules; VERSION.
EXT ?= hellox
PLATFORM ?= om5m2/fw1100
EXTDIR ?= ../platform/$(PLATFORM)/ext/$(EXT)
VERSION ?= 1.0
BUILD ?= release
ifeq ($(filter release debug,$(BUILD)),)
$(error BUILD=$(BUILD): release or debug)
endif
ifeq ($(BUILD),debug)
OUT ?= ../../build/debug/ext
KIND_CFLAGS := -DOMK_DEBUG
KIND_ASFLAGS := -Wa,--defsym,OMK_DEBUG=1
else
OUT ?= ../../build/ext
KIND_CFLAGS :=
KIND_ASFLAGS :=
endif
TC := $(HOME)/opt/mn10300/bin/mn10300-elf-
PYTHON ?= python3
TOOLS := ../../tools
UNAME := $(shell echo $(EXT) | tr a-z A-Z)
TAG := $(subst /, ,$(PLATFORM))
FWLD := ../platform/$(PLATFORM)/fw.ld
# an extension of this tree (the default EXTDIR) is OMKit's own; one kept elsewhere is logged as third-party
INTREE := $(if $(filter ../platform/$(PLATFORM)/ext/%,$(EXTDIR)),--in-tree,)

CFLAGS := -Os -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -fno-strict-aliasing -nostdlib -nostartfiles \
          -Wall -Wextra -Werror -I../sdk/include -Iinclude -I$(EXTDIR) $(KIND_CFLAGS) $(EXTRA)
SRCS := $(wildcard $(EXTDIR)/*.c) $(wildcard $(EXTDIR)/*.s) ../sdk/lib/omk_libc.c
HDRS := $(wildcard $(EXTDIR)/*.h)
LDS := $(wildcard $(EXTDIR)/*.ld)

all: $(OUT)/$(UNAME).OMX

KIND_STAMP := $(OUT)/$(EXT).kind
$(shell mkdir -p $(OUT) && (echo '$(BUILD)' | cmp -s - $(KIND_STAMP) || echo '$(BUILD)' > $(KIND_STAMP)))

$(OUT)/$(EXT).elf: $(SRCS) $(HDRS) $(LDS) ext.ld $(FWLD) ../sdk/include/*.h include/*.h $(KIND_STAMP) | toolchain-check
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) $(KIND_ASFLAGS) $(SRCS) $(FWLD) $(LDS) -Wl,-q -Wl,-T,ext.ld -Wl,-Map,$(OUT)/$(EXT).map -o $@

$(OUT)/$(UNAME).OMX: $(OUT)/$(EXT).elf $(TOOLS)/mkmod.py
	$(PYTHON) $(TOOLS)/mkmod.py build $(OUT)/$(EXT).elf $@ --name $(UNAME) --version $(VERSION) --ext "$(TAG)" $(INTREE) \
		$(if $(wildcard $(EXTDIR)/res),--res $(EXTDIR)/res)

toolchain-check:
	@command -v $(TC)gcc >/dev/null 2>&1 || { echo "OMKit: no MN10300 compiler $(TC)gcc: build it with toolchain/build-toolchain.sh, or pass TC=<prefix>/bin/mn10300-elf- (docs/build.md)" >&2; exit 1; }

clean:
	rm -rf $(OUT)/$(EXT).elf $(OUT)/$(EXT).map $(OUT)/$(UNAME).OMX $(KIND_STAMP)

.PHONY: all clean toolchain-check
