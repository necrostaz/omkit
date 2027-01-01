# OMKit build (Linux or WSL; docs/build.md):
#   make -C OMKit          core             -> OMKit/build/CORE.BIN
#   make -C OMKit card     the card bundle  -> OMKit/build/card/OMKIT/
#   make -C OMKit test     host tests of both build kinds, the image check, data checks, the apps' tests
#   make -C OMKit clean    removes OUT
# BUILD=release (the default) or BUILD=debug picks the build's kind (docs/build.md, "Release and debug builds"):
#   release - what the user needs and nothing else: what is published and what goes on a card for use;
#   debug   - also everything for development (the debug service over USB, task dumps, probes of the camera's state,
#             test scenarios, the log's debug level): compiled with OMK_DEBUG, into OMKit/build/debug.
# The default is release, so that a build nobody asked a kind for is never the one with the development code.
# OUT=<dir> builds elsewhere (relative to this folder, or absolute); TC=<prefix>/bin/mn10300-elf- takes a toolchain
# installed elsewhere than ~/opt/mn10300 (toolchain/build-toolchain.sh).
PLATFORM := om5m2/fw1100
BUILD ?= release
ifeq ($(filter release debug,$(BUILD)),)
$(error BUILD=$(BUILD): release or debug)
endif
ifeq ($(BUILD),debug)
OUT ?= build/debug
KIND_CFLAGS := -DOMK_DEBUG
KIND_ASFLAGS := --defsym OMK_DEBUG=1
else
OUT ?= build
KIND_CFLAGS :=
KIND_ASFLAGS :=
endif
TC := $(HOME)/opt/mn10300/bin/mn10300-elf-
PYTHON ?= python3

# -fno-strict-aliasing: the code reads records, headers and firmware memory through pointers of other types (u8 buffers
# as u16/u32 words, structures over arena blocks), as embedded code usually does; the type-based alias rule must not
# let the optimizer reorder such reads and writes
CFLAGS := -Os -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -fno-strict-aliasing -nostdlib -Wall -Wextra -Isrc/core/include -Isrc/sdk/include -Isrc/ext/include $(KIND_CFLAGS) $(EXTRA)
# The parts of a debug build alone: the task dump, the debug service with its RAM ring, the test scenario and its run
# without hands, the memory probe; the driver's read-only probes of the effects' pipeline. The other files keep their
# debug parts under #ifdef OMK_DEBUG (the phase `raw`, fxphase.o and fxraw.o, is in both kinds: its trace, dump and full
# report are its debug parts)
DEBUG_OBJS := taskdump.o dring.o debug.o shoot.o uiscript.o handsfree.o memprobe.o
DEBUG_DRV_OBJS := fxprobe.o
OBJS := $(addprefix $(OUT)/,main.o clock.o mem.o cfg.o ini.o modsw.o log.o store.o util.o module.o svc.o hook.o ext.o event.o api.o power.o prof.o look.o isp.o grain.o dsp.o lens.o nd.o fxphase.o $(if $(filter debug,$(BUILD)),$(DEBUG_OBJS)) drv.o sites.o pictprof.o editor.o import.o ptp.o ispdrv.o graindrv.o nddrv.o fxlease.o fxraw.o $(if $(filter debug,$(BUILD)),$(DEBUG_DRV_OBJS)) dspdrv.o kernel.o thunks.o)
LD_SCRIPTS := src/core/core.ld src/platform/$(PLATFORM)/fw.ld

all: $(OUT)/CORE.BIN

# The build's name in the log's first line and in the debug service's INFO: the git branch and the short commit, "-dirty"
# with uncommitted changes, so that two test cards of one core version differ. git, else git.exe (WSL in a worktree made by
# Windows git: WSL's git cannot follow its link), else "unknown"; BUILD_ID=<name> on the command line sets it. The stamp
# file changes only when the name does: then main.o and debug.o, which print it, are compiled again. GIT_ID is one group:
# in "git || git.exe || unknown" an ungrouped && chain would go on to git.exe after git succeeded
GIT_ID = { b=$$($(1) rev-parse --abbrev-ref HEAD 2>/dev/null) && c=$$($(1) rev-parse --short=7 HEAD 2>/dev/null) && \
	{ $(1) diff --quiet HEAD -- 2>/dev/null && echo "$$b@$$c" || echo "$$b@$$c-dirty"; }; }
ifeq ($(origin BUILD_ID),undefined)
BUILD_ID := $(shell { $(call GIT_ID,git) || $(call GIT_ID,git.exe) || echo unknown; } | tr -d '\r')
endif
BUILD_STAMP := $(OUT)/build.id

$(BUILD_STAMP): FORCE
	@mkdir -p $(OUT)
	@echo '$(BUILD_ID)' | cmp -s - $@ || echo '$(BUILD_ID)' > $@

$(OUT)/main.o $(OUT)/module.o $(OUT)/debug.o $(OUT)/handsfree.o: $(BUILD_STAMP)
$(OUT)/main.o $(OUT)/module.o $(OUT)/debug.o $(OUT)/handsfree.o: CFLAGS += -DCORE_BUILD='"$(BUILD_ID)"'

# The kind the objects of OUT were built as: another kind into the same folder compiles everything again
KIND_STAMP := $(OUT)/build.kind

$(KIND_STAMP): FORCE
	@mkdir -p $(OUT)
	@echo '$(BUILD)' | cmp -s - $@ || echo '$(BUILD)' > $@

$(OBJS): $(KIND_STAMP)

# The MN10300 toolchain must be there before anything is compiled for the camera
toolchain-check:
	@command -v $(TC)gcc >/dev/null 2>&1 || { echo "OMKit: no MN10300 compiler $(TC)gcc: build it with toolchain/build-toolchain.sh, or pass TC=<prefix>/bin/mn10300-elf- (docs/build.md)" >&2; exit 1; }

$(OBJS): | toolchain-check

$(OUT)/%.o: src/core/%.c src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/drv.o: src/platform/$(PLATFORM)/drv.c src/platform/$(PLATFORM)/regions.h src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/pictprof.o: src/platform/$(PLATFORM)/pictprof.c src/platform/$(PLATFORM)/hint.h src/platform/$(PLATFORM)/hintfont.h src/platform/$(PLATFORM)/rowsw.h src/platform/$(PLATFORM)/lookcol.h src/platform/$(PLATFORM)/dial2.h src/platform/$(PLATFORM)/favstep.h src/platform/$(PLATFORM)/filtrow.h src/platform/$(PLATFORM)/profshot.h src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

# edtrig.h, texfill.h: plain C parts of the driver that the host tests run as they are (tests/host)
$(OUT)/editor.o: src/platform/$(PLATFORM)/editor.c src/platform/$(PLATFORM)/edtrig.h src/platform/$(PLATFORM)/hint.h src/platform/$(PLATFORM)/capfont.h src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/sites.o: src/platform/$(PLATFORM)/sites.c src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/import.o: src/platform/$(PLATFORM)/import.c src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

# dspwork.h: the plain C part of the DSP service that the host test runs as it is (tests/host/test_dspwork.c)
$(OUT)/dspdrv.o: src/platform/$(PLATFORM)/dspdrv.c src/platform/$(PLATFORM)/dspwork.h src/platform/$(PLATFORM)/regions.h src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/ptp.o: src/platform/$(PLATFORM)/ptp.c src/platform/$(PLATFORM)/memread.h src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/ispdrv.o: src/platform/$(PLATFORM)/ispdrv.c src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/nddrv.o: src/platform/$(PLATFORM)/nddrv.c src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/graindrv.o: src/platform/$(PLATFORM)/graindrv.c src/platform/$(PLATFORM)/texfill.h src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

# fxlease.h: the lease's checks and the heap's numbers, plain C the host test runs as it is (both kinds)
$(OUT)/fxlease.o: src/platform/$(PLATFORM)/fxlease.c src/platform/$(PLATFORM)/fxlease.h src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

# fxprobe.h: the plain C part the host test runs as it is (a debug build alone)
$(OUT)/fxprobe.o: src/platform/$(PLATFORM)/fxprobe.c src/platform/$(PLATFORM)/fxprobe.h src/platform/$(PLATFORM)/fxlease.h src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

# fxraw.h: the plain C part of the phase `raw` the host test runs as it is; optprobe.h: the bus and window checks (plain
# C, tests/host/test_optprobe.c)
$(OUT)/fxraw.o: src/platform/$(PLATFORM)/fxraw.c src/platform/$(PLATFORM)/fxraw.h src/platform/$(PLATFORM)/fxlease.h src/platform/$(PLATFORM)/optprobe.h src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/kernel.o: src/platform/$(PLATFORM)/kernel.c src/core/include/*.h src/sdk/include/*.h
	@mkdir -p $(OUT)
	$(TC)gcc $(CFLAGS) -c $< -o $@

$(OUT)/thunks.o: src/platform/$(PLATFORM)/thunks.s
	@mkdir -p $(OUT)
	$(TC)as $(KIND_ASFLAGS) $< -o $@

$(OUT)/core.elf: $(OBJS) $(LD_SCRIPTS)
	$(TC)ld -T src/platform/$(PLATFORM)/fw.ld -T src/core/core.ld $(OBJS) -o $@ -Map $(OUT)/core.map

$(OUT)/core.body: $(OUT)/core.elf
	$(TC)objcopy -O binary $< $@

$(OUT)/CORE.BIN: $(OUT)/core.body
	$(PYTHON) tools/pack.py $< $@

# Card bundle: <OUT>/card/OMKIT/CORE.BIN, the bundled modules in MODULES (always without RES_OVER: only what OMKit
# itself has, e.g. the committed pictures of resources/), the bundled grain tiles in GRAIN
# (resources/modules/filmlook/grain/manifest.json: tools/grainset.py checks every file's SHA-256 and container before it
# copies), the bundled FILMLOOK presets in FILMLOOK (resources/modules/filmlook/presets/manifest.json, checked the same
# way by tools/presetset.py), the raw phase's programs in DSP and lens tables in LENS (resources/dsp and resources/lens,
# checked the same way by tools/dspset.py), and OMKIT.INI: core's own sample (src/core/cfg.c) with the bundled modules on, made by
# tools/cardini.py, so that the modules run from the first start (core writes its sample, which loads no module,
# only when the card has no OMKIT.INI). RELEASE_MODULES: name:version, in load order
RELEASE_MODULES := creatprf:1.8 filmlook:1.15 livend:1.0
CARD := $(OUT)/card/OMKIT

card: $(OUT)/CORE.BIN
	rm -rf $(CARD)
	mkdir -p $(CARD)/MODULES
	cp $(OUT)/CORE.BIN $(CARD)/
	for mv in $(RELEASE_MODULES); do m=$${mv%%:*}; $(MAKE) -C src/modules MOD=$$m VERSION=$${mv#*:} BUILD=$(BUILD) OUT=$(abspath $(CARD))/../build RES_OVER= && 		cp $(CARD)/../build/$$(echo $$m | tr a-z A-Z).OMM $(CARD)/MODULES/ || exit 1; done
	rm -rf $(CARD)/../build
	$(PYTHON) tools/buildcheck.py --kind $(BUILD) --map $(OUT)/core.map $(CARD)/CORE.BIN $(CARD)/MODULES/*.OMM
	$(PYTHON) tools/grainset.py copy $(CARD)/GRAIN
	$(PYTHON) tools/presetset.py copy $(CARD)/FILMLOOK
	$(PYTHON) tools/dspset.py copy dsp $(CARD)/DSP
	$(PYTHON) tools/dspset.py copy lens $(CARD)/LENS
	$(PYTHON) tools/cardini.py write $(CARD)/OMKIT.INI $(RELEASE_MODULES)
	cd $(CARD)/.. && find OMKIT -type f | sort | xargs sha256sum

# Tests (docs/build.md, "Tests"). Host tests: parts of core and of the modules built with the host compiler against the
# stub driver tests/host/host_drv.c and run by tests/host/run.sh; the module loader test takes a real HELLO.OMM, built
# into <OUT>/test/modules with the MN10300 toolchain (skipped without it), as do the tests of tools/mkmod.py
# (tests/test_mkmod.py). `make test` runs the host tests for both build kinds (the debug kind's own - the debug service,
# the test scenario, the rescue - only there) and checks the camera images of both kinds (tools/buildcheck.py: a release
# image has no symbol or text of the debug build). Then the data sets and the committed pictures are checked and the
# apps' tests run; a check that needs numpy (or numpy and Pillow) is skipped without them, with a message.
HOST_CC ?= gcc
TEST := $(OUT)/test
HOST_CFLAGS := -std=gnu99 -Wall -Wextra -Werror $(KIND_CFLAGS)
HOST_INC := -Isrc/core/include -Isrc/sdk/include -Isrc/ext/include -Itests/host
HOST_CORE := $(addprefix src/core/,clock.c mem.c cfg.c ini.c log.c store.c util.c power.c prof.c isp.c dsp.c hook.c $(if $(filter debug,$(BUILD)),dring.c debug.c shoot.c uiscript.c handsfree.c memprobe.c))
HOST_DEPS := src/core/include/*.h src/sdk/include/*.h tests/host/host_drv.h tests/host/host_drv.c
HAVE_TC = $(shell command -v $(TC)gcc 2>/dev/null)
HAVE_NUMPY = $(shell $(PYTHON) -c "import numpy" 2>/dev/null && echo yes)
HAVE_PIL = $(shell $(PYTHON) -c "import numpy, PIL" 2>/dev/null && echo yes)

$(TEST)/test_core: $(HOST_CORE) src/core/lens.c src/core/fxphase.c tests/host/test_core.c $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) $(HOST_CORE) src/core/lens.c src/core/fxphase.c tests/host/host_drv.c 		tests/host/test_core.c -o $@

# Switches of OMKIT.INI rewritten in place through the journal: the power cut at every sector of a save and of the start after it
$(TEST)/test_ini: src/core/ini.c src/core/cfg.c src/core/util.c tests/host/test_ini.c tests/host/fakecard.h $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) src/core/ini.c src/core/cfg.c src/core/util.c tests/host/test_ini.c -o $@

# The service core.modules over it: the choices, when they are saved, what is said when they cannot be
$(TEST)/test_modsw: src/core/modsw.c src/core/ini.c src/core/cfg.c src/core/util.c tests/host/test_modsw.c \
		tests/host/fakecard.h $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) src/core/modsw.c src/core/ini.c src/core/cfg.c src/core/util.c \
		tests/host/test_modsw.c -o $@

# MODPAGE, the menu page over that service: its rows, and the page followed through the changed menu tables. Below 4 GB: the
# tables hold 32-bit addresses
MODPAGE := src/platform/om5m2/fw1100/ext/modpage
$(TEST)/test_modpage: $(wildcard $(MODPAGE)/*.c $(MODPAGE)/*.h) tests/host/test_modpage.c src/ext/include/*.h $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) -I$(MODPAGE) -static -no-pie tests/host/test_modpage.c -o $@

$(TEST)/test_hook: $(HOST_CORE) tests/host/test_hook.c $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) $(HOST_CORE) tests/host/host_drv.c tests/host/test_hook.c -o $@

$(TEST)/test_cani: src/core/look.c tests/host/test_cani.c $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) -ffunction-sections -fdata-sections -Wl,--gc-sections src/core/look.c tests/host/test_cani.c -o $@
$(TEST)/test_setlist: src/platform/$(PLATFORM)/setlist.h tests/host/test_setlist.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_setlist.c -o $@

$(TEST)/test_packbits: src/modules/creatprf/packbits.h tests/host/test_packbits.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include tests/host/test_packbits.c -o $@

$(TEST)/test_shoot: $(HOST_CORE) tests/host/test_shoot.c $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) $(HOST_CORE) tests/host/host_drv.c tests/host/test_shoot.c -o $@

$(TEST)/test_mod: $(HOST_CORE) src/core/modsw.c src/core/module.c src/core/ext.c src/core/svc.c src/core/api.c src/core/event.c src/core/lens.c src/core/nd.c tests/host/test_mod.c \
		$(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) $(HOST_CORE) src/core/modsw.c src/core/module.c src/core/ext.c src/core/svc.c src/core/api.c src/core/event.c src/core/lens.c src/core/nd.c \
		tests/host/host_drv.c tests/host/test_mod.c -o $@

$(TEST)/test_ispb: src/modules/filmlook/edits.c src/modules/filmlook/*.h tests/host/test_ispb.c src/sdk/include/*.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/modules/filmlook src/modules/filmlook/edits.c tests/host/test_ispb.c -o $@

$(TEST)/test_ispfile: src/modules/filmlook/ispfile.c src/modules/filmlook/ispfile.h tests/host/test_ispfile.c src/sdk/include/*.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/modules/filmlook src/modules/filmlook/ispfile.c tests/host/test_ispfile.c -o $@

FILMLOOK_SRC := src/modules/filmlook
$(TEST)/test_filmlook: $(FILMLOOK_SRC)/*.c $(FILMLOOK_SRC)/*.h tests/host/test_filmlook.c src/sdk/include/*.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -I$(FILMLOOK_SRC) $(FILMLOOK_SRC)/edits.c $(FILMLOOK_SRC)/ispfile.c $(FILMLOOK_SRC)/favs.c tests/host/test_filmlook.c -o $@

# The driver's plain C parts: the grain texture's fill, the editors' sines and the bus and window checks (optprobe.h)
$(TEST)/test_texfill: src/platform/$(PLATFORM)/texfill.h tests/host/test_texfill.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -O1 -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_texfill.c -o $@

$(TEST)/test_optprobe: src/platform/$(PLATFORM)/optprobe.h tests/host/test_optprobe.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_optprobe.c -o $@

# omk_fx.h: the effects' pipeline - the table of stages, the planner and the executor (tests/host/test_fx.c)
$(TEST)/test_fx: src/core/include/omk_fx.h tests/host/test_fx.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/core/include tests/host/test_fx.c -o $@

# omk_fxbh.h: Bloom's and Halation's requests to the engine, the integer plan (tests/host/test_fxbh.c)
$(TEST)/test_fxbh: src/core/include/omk_fxbh.h tests/host/test_fxbh.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/core/include tests/host/test_fxbh.c -o $@

# omk_fxh2.h: Halation II's requests, the integer plan (tests/host/test_fxh2.c, against the vectors the PC's model of the
# same plan wrote into tests/host/test_fxh2_vec.h)
$(TEST)/test_fxh2: src/core/include/omk_fxh2.h src/core/include/omk_fxbh.h tests/host/test_fxh2.c tests/host/test_fxh2_vec.h src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/core/include tests/host/test_fxh2.c -o $@

# omk_fxlens.h: the lens on the mosaic - its record, tables, plan and requests (tests/host/test_fxlens.c, against the
# vectors the PC's model of the same integer plan wrote into tests/host/test_fxlens_vec.h)
$(TEST)/test_fxlens: src/core/include/omk_fxlens.h src/core/include/omk_fxbh.h tests/host/test_fxlens.c tests/host/test_fxlens_vt.h tests/host/test_fxlens_vec.h src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/core/include tests/host/test_fxlens.c -o $@

$(TEST)/test_dspwork: src/platform/$(PLATFORM)/dspwork.h tests/host/test_dspwork.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_dspwork.c -o $@

$(TEST)/test_fxraw: src/platform/$(PLATFORM)/fxraw.h src/core/include/omk_fx.h src/core/include/omk_fxbh.h tests/host/test_fxraw.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/core/include -Isrc/platform/$(PLATFORM) tests/host/test_fxraw.c -o $@

$(TEST)/test_fxprobe: src/platform/$(PLATFORM)/fxprobe.h src/platform/$(PLATFORM)/fxlease.h tests/host/test_fxprobe.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_fxprobe.c -o $@

# The .DSP image's check in both kinds (core/dsp.c: the check is plain C; a debug build adds the load and the start)
$(TEST)/test_dspimg: $(HOST_CORE) src/core/dsp.c tests/host/test_dspimg.c $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) $(filter-out src/core/dsp.c,$(HOST_CORE)) src/core/dsp.c tests/host/host_drv.c \
		tests/host/test_dspimg.c -o $@

# The lens (both kinds): its table's check, its records of mode raw, the types and the look's choice (core/lens.c)
# The look's job hooks for the effects in RAW whatever the grain (core/grain.c with the driver counted)
$(TEST)/test_grain: $(HOST_CORE) src/core/grain.c tests/host/test_grain.c $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) $(HOST_CORE) src/core/grain.c tests/host/host_drv.c tests/host/test_grain.c -o $@

$(TEST)/test_lens: $(HOST_CORE) src/core/lens.c tests/host/test_lens.c tests/host/test_fxlens_vt.h tests/host/test_fxlens_vec.h 		$(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) $(HOST_CORE) src/core/lens.c tests/host/host_drv.c tests/host/test_lens.c -o $@

$(TEST)/test_debug: $(HOST_CORE) src/platform/$(PLATFORM)/memread.h tests/host/test_debug.c $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) -Isrc/platform/$(PLATFORM) $(HOST_CORE) tests/host/host_drv.c tests/host/test_debug.c -o $@

$(TEST)/test_edtrig: src/platform/$(PLATFORM)/edtrig.h tests/host/test_edtrig.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_edtrig.c -o $@

$(TEST)/test_rowsw: src/platform/$(PLATFORM)/rowsw.h tests/host/test_rowsw.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_rowsw.c -o $@

$(TEST)/test_ndvirt: src/platform/$(PLATFORM)/ndvirt.h tests/host/test_ndvirt.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_ndvirt.c -o $@

$(TEST)/test_dial2: src/platform/$(PLATFORM)/dial2.h tests/host/test_dial2.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_dial2.c -o $@

$(TEST)/test_favstep: src/platform/$(PLATFORM)/favstep.h src/platform/$(PLATFORM)/dial2.h tests/host/test_favstep.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_favstep.c -o $@

$(TEST)/test_look: src/core/look.c tests/host/test_look.c $(HOST_DEPS)
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_INC) -Isrc/core -ffunction-sections -fdata-sections -Wl,--gc-sections tests/host/test_look.c -o $@

$(TEST)/test_capfont: src/platform/$(PLATFORM)/capfont.h tests/host/test_capfont.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_capfont.c -o $@

$(TEST)/test_hintfont: src/platform/$(PLATFORM)/hintfont.h src/platform/$(PLATFORM)/hint.h tests/host/test_hintfont.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_hintfont.c -o $@

$(TEST)/test_filtrow: src/platform/$(PLATFORM)/filtrow.h tests/host/test_filtrow.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_filtrow.c -o $@

$(TEST)/test_lookcol: src/platform/$(PLATFORM)/lookcol.h tests/host/test_lookcol.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_lookcol.c -o $@

$(TEST)/test_filter: $(FILMLOOK_SRC)/edits.c $(FILMLOOK_SRC)/ispfile.c $(FILMLOOK_SRC)/*.h tests/host/test_filter.c src/sdk/include/*.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -I$(FILMLOOK_SRC) $(FILMLOOK_SRC)/edits.c $(FILMLOOK_SRC)/ispfile.c tests/host/test_filter.c -lm -o $@

$(TEST)/test_favs: $(FILMLOOK_SRC)/favs.c $(FILMLOOK_SRC)/edits.c $(FILMLOOK_SRC)/*.h tests/host/test_favs.c src/sdk/include/*.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -I$(FILMLOOK_SRC) $(FILMLOOK_SRC)/favs.c $(FILMLOOK_SRC)/edits.c tests/host/test_favs.c -o $@

$(TEST)/test_profshot: src/platform/$(PLATFORM)/profshot.h tests/host/test_profshot.c src/sdk/include/omk_types.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_profshot.c -o $@

$(TEST)/test_ispshift: src/platform/$(PLATFORM)/ispshift.h tests/host/test_ispshift.c src/sdk/include/omk_ispb.h
	@mkdir -p $(TEST)
	$(HOST_CC) $(HOST_CFLAGS) -Isrc/sdk/include -Isrc/platform/$(PLATFORM) tests/host/test_ispshift.c -o $@

# HELLO.OMM and hello.elf for the loader and mkmod tests, when the MN10300 toolchain is there
test-hello:
	$(if $(HAVE_TC),@$(MAKE) -s -C src/modules MOD=hello BUILD=$(BUILD) OUT=$(abspath $(TEST))/modules >/dev/null)
	$(if $(HAVE_TC),@$(MAKE) -s -C src/ext EXT=hellox BUILD=$(BUILD) OUT=$(abspath $(TEST))/modules >/dev/null)
	$(if $(HAVE_TC),@$(MAKE) -s -C src/ext EXT=drawx BUILD=$(BUILD) OUT=$(abspath $(TEST))/modules >/dev/null)
	$(if $(HAVE_TC),@$(MAKE) -s -C src/ext EXT=modpage BUILD=$(BUILD) OUT=$(abspath $(TEST))/modules >/dev/null)

HOST_TESTS := $(TEST)/test_core $(TEST)/test_ini $(TEST)/test_modsw $(TEST)/test_modpage $(TEST)/test_cani $(TEST)/test_setlist $(TEST)/test_hook $(TEST)/test_packbits $(TEST)/test_mod $(TEST)/test_ispb $(TEST)/test_ispfile $(TEST)/test_filmlook $(TEST)/test_filter $(TEST)/test_favs $(TEST)/test_lookcol \
              $(TEST)/test_texfill $(TEST)/test_edtrig $(TEST)/test_optprobe $(TEST)/test_dspwork $(TEST)/test_fxprobe $(TEST)/test_fxraw \
              $(TEST)/test_dspimg $(TEST)/test_lens $(TEST)/test_grain $(TEST)/test_fx $(TEST)/test_fxbh $(TEST)/test_fxh2 $(TEST)/test_fxlens \
              $(TEST)/test_rowsw $(TEST)/test_dial2 $(TEST)/test_favstep $(TEST)/test_look $(TEST)/test_capfont $(TEST)/test_hintfont $(TEST)/test_filtrow $(TEST)/test_profshot $(TEST)/test_ndvirt $(TEST)/test_ispshift $(if $(filter debug,$(BUILD)),$(TEST)/test_shoot $(TEST)/test_debug)

# The host tests' groups to run (tests/host/run.sh): ONLY=<topic>[,<topic>...] those of these topics alone (the topics of
# tests/areas.py: core, fx, filmlook ...), CHANGED=<branch> those of the topics the changes since that branch touch
# (all of them when a host test changed); neither - every group. The rest of `make test` runs in full
HOST_ONLY = $(if $(CHANGED),$(shell $(PYTHON) tests/areas.py --changed $(CHANGED) --host),$(ONLY))

# One kind's host tests (BUILD)
test-host: $(HOST_TESTS) test-hello
	@echo "host tests ($(BUILD) build):"
	@ONLY="$(HOST_ONLY)" sh tests/host/run.sh $(TEST) $(HOST_CC) $(BUILD) $(if $(HAVE_TC),$(abspath $(TEST))/modules $(TC) "$(PYTHON)")

# The camera image and the bundled modules of one kind (BUILD), built with the MN10300 toolchain into <OUT>/test/image and
# checked by tools/buildcheck.py: the kind named in the image, and in a release image no symbol and no text of the debug
# build. Skipped without the toolchain
test-image:
	$(if $(HAVE_TC),@$(MAKE) -s BUILD=$(BUILD) OUT=$(TEST)/image BUILD_ID=test EXTRA="$(EXTRA) -fstack-usage" >/dev/null && \
		for mv in $(RELEASE_MODULES); do $(MAKE) -s -C src/modules MOD=$${mv%%:*} VERSION=$${mv#*:} BUILD=$(BUILD) OUT=$(abspath $(TEST))/image/modules RES_OVER= >/dev/null || exit 1; done && \
		echo "camera image ($(BUILD) build):" && \
		$(PYTHON) tools/buildcheck.py --kind $(BUILD) --map $(TEST)/image/core.map $(TEST)/image/CORE.BIN $(TEST)/image/modules/*.OMM && \
		$(PYTHON) tools/stackcheck.py $(TEST)/image, \
		@echo "  skip  the camera image check ($(BUILD) build): no MN10300 toolchain")

# Both kinds, each into its own folder; then the RAW phase's stage functions the same bytes in both (buildcheck.py --same)
test-kinds:
	@$(MAKE) --no-print-directory BUILD=release OUT=$(OUT)/kinds/release test-host test-image
	@$(MAKE) --no-print-directory BUILD=debug OUT=$(OUT)/kinds/debug test-host test-image
	$(if $(HAVE_TC),@echo "the RAW phase in both kinds:" && 		$(PYTHON) tools/buildcheck.py --same $(OUT)/kinds/release/test/image/core.map $(OUT)/kinds/debug/test/image/core.map, 		@echo "  skip  the RAW phase's stages in both kinds: no MN10300 toolchain")

test-tools: test-hello
	@echo "tools/mkmod.py:"
	@OMKIT_TEST_MODULES=$(if $(HAVE_TC),$(abspath $(TEST))/modules) $(PYTHON) -m unittest discover -s tests

test-data:
	@echo "data sets and pictures:"
	$(PYTHON) tools/grainset.py check
	$(PYTHON) tools/presetset.py check
	$(PYTHON) tools/dspset.py check
	$(PYTHON) tools/mkicons_film.py resources/modules/filmlook/icons --check
	$(if $(HAVE_NUMPY),$(PYTHON) tools/mkicons_creatprf.py resources/modules/creatprf/icons --check,@echo "  skip  mkicons_creatprf.py --check: numpy is not installed for $(PYTHON)")

test-apps:
	@echo "apps:"
	$(if $(HAVE_PIL),$(PYTHON) -m unittest discover -s apps -t apps,@echo "  skip  the apps' tests: numpy and Pillow are not installed for $(PYTHON) (apps/requirements.txt)")

test: test-kinds test-tools test-data test-apps
	@echo "make test: all passed"

# The emulator tests (docs/emulator.md): the loader, core and the modules of both kinds on the camera's own firmware in
# om-emu, cloned at the pinned commit with our patches into <tree>/build/emu. Not part of `make test`: they need node,
# git and the official firmware file, which OMKit does not include - FIRMWARE=<file> gives it (needed once: setup
# keeps a copy in build/emu/firmware), FIRMWARE=download has om-emu fetch it from the manufacturer's update server.
# CASES=<names> runs those cases alone, TAGS=<topics> the cases of those topics, CHANGED=<branch> the cases of the topics
# changed since that branch; OMK_EMU_WORK=<folder> puts build/emu elsewhere (a fast local disk); OTHER_EMU=<folder> runs
# them on another om-emu folder as it is, not the pinned one (to check a newer om-emu, docs/emulator.md section 8)
test-emu:
	$(PYTHON) tests/emu/emu.py setup $(if $(filter download,$(FIRMWARE)),--download,$(if $(FIRMWARE),--firmware $(FIRMWARE))) $(if $(OTHER_EMU),--other-emu $(OTHER_EMU))
	TC=$(TC) $(PYTHON) tests/emu/emu.py build
	$(PYTHON) tests/emu/emu.py run $(CASES) $(if $(TAGS),--tag $(TAGS)) $(if $(CHANGED),--changed=$(CHANGED)) $(if $(OTHER_EMU),--other-emu $(OTHER_EMU))

clean:
	rm -rf $(OUT)

FORCE:

.PHONY: all clean card toolchain-check test test-emu test-hello test-host test-image test-kinds test-tools test-data test-apps FORCE
