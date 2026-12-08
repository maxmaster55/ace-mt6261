CC      := gcc
CFLAGS  := -Wall -Wextra -O2 -std=c11

ARM_CC      ?= arm-none-eabi-gcc
ARM_OBJCOPY ?= arm-none-eabi-objcopy
ARM_SIZE    ?= arm-none-eabi-size
ARM_NM      ?= arm-none-eabi-nm
ARM_CFLAGS  := -mcpu=arm926ej-s -mthumb -mthumb-interwork -Os -ffreestanding -nostdlib -Wall -Wextra -std=c11

# Portable core: host-tested by `make test`, linked into the phone module.
CORE_SRCS := src/mp4_demux.c src/avi_demux.c src/srt_parser.c src/zoom_blit.c src/player_core.c src/av_sync.c \
             src/ace_jpeg.c src/ace_path.c src/ace_resume.c src/vendor/tjpgd/tjpgd.c \
             src/h263_dec.c src/vid_seq.c

.PHONY: all test arm module emu-module clean

all: test

test: build/test_aceplayer build/test_h263 build/test_edge_cases
	python3 tests/gen_test_media.py
	python3 tests/gen_h263_ref.py
	./build/test_aceplayer
	./build/test_h263
	./build/test_edge_cases

build/test_aceplayer: $(CORE_SRCS) $(wildcard src/*.h) tests/test_aceplayer.c
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(CORE_SRCS) tests/test_aceplayer.c

build/test_edge_cases: $(CORE_SRCS) $(wildcard src/*.h) tests/test_edge_cases.c
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(CORE_SRCS) tests/test_edge_cases.c

build/test_h263: $(CORE_SRCS) $(wildcard src/*.h) tests/test_h263.c
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(CORE_SRCS) tests/test_h263.c -lm

# --- aceplayer.bin for the flash loader (hook/) --------------------------
# Image format, head (start.S), linker script and packer are the loader's
# (hook/include/ace_abi.h, hook/player_common/, hook/tools/acetool.py), used
# read-only so the module always matches the flashed loader. Linked at 0 with
# -q; acetool.py mkplayer turns the surviving R_ARM_ABS32 words into the
# loader's relocation list and rejects GOT/PLT or undefined symbols.
#
#   nix develop /home/maxmaster/data/proj/itel#kernel -c make module
HOOK        := hook
include $(HOOK)/player_common/player.mk
# On-device failure log to <card>:\acelog.txt (hook/include/ace_log.h, capped
# at 16 KiB): one line per refused clip or card failure, plus p_main. 0 = off.
PLAYER_LOG ?= 1
MOD_CFLAGS  := -mcpu=arm926ej-s -mthumb-interwork -Os -std=c11 -Wall -Wextra -Werror \
               -ffreestanding -nostdlib -fno-common -fno-jump-tables \
               -fno-tree-loop-distribute-patterns -ffunction-sections -fdata-sections \
               -fstack-usage -I$(HOOK)/include -I$(HOOK)/loader -Isrc \
               -DACE_PLAYER_LOG=$(PLAYER_LOG)
# -q, --pic-veneer and the linker script come from player.mk (ACE_PLAYER_LDFLAGS)
MOD_LDFLAGS := $(ACE_PLAYER_LDFLAGS) -Wl,-Map=build/module/aceplayer.map
# Hot pixel loops run in ARM state (ARM7EJ-S: no Thumb-1 barrel shifter or
# conditional execution); everything else is Thumb for size.
MOD_ARM_SRCS   := src/vendor/tjpgd/tjpgd.c src/zoom_blit.c src/h263_dec.c
MOD_THUMB_SRCS := $(filter-out $(MOD_ARM_SRCS),$(CORE_SRCS)) src/main_ace_os.c src/ace_libc.c
MOD_OBJS := $(patsubst src/%.c,build/module/%.o,$(MOD_THUMB_SRCS) $(MOD_ARM_SRCS)) build/module/start.o
MOD_ARM_OBJS := $(patsubst src/%.c,build/module/%.o,$(MOD_ARM_SRCS))

module: build/aceplayer.bin

$(MOD_ARM_OBJS): MOD_MODE := -marm
build/module/%.o: src/%.c $(wildcard src/*.h) $(HOOK)/include/ace_abi.h $(HOOK)/include/ace_log.h \
                    $(HOOK)/loader/fw_ace.h
	@mkdir -p $(dir $@)
	$(ARM_CC) $(MOD_CFLAGS) $(or $(MOD_MODE),-mthumb) -c $< -o $@

build/module/start.o: $(HOOK)/player_common/start.S
	@mkdir -p $(dir $@)
	$(ARM_CC) -mcpu=arm926ej-s -mthumb -c $< -o $@

# ARM<->Thumb calls the linker cannot turn into BLX (ARMv4T libgcc objects)
# get veneers; player.mk links with --pic-veneer, and mkplayer rejects any
# absolute (non-relocatable) veneer and runs the ARM/Thumb interworking lint
# against the firmware (needs dump/ and unpacked/alice-py.bin).
build/module/aceplayer.elf: $(MOD_OBJS) $(HOOK)/player_common/player.ld $(HOOK)/player_common/player.mk Makefile
	$(ARM_CC) -mcpu=arm926ej-s -mthumb $(MOD_LDFLAGS) -o $@ build/module/start.o \
		$(filter-out build/module/start.o,$(MOD_OBJS)) -lgcc

build/aceplayer.bin: build/module/aceplayer.elf $(HOOK)/tools/acetool.py tools/module_report.py
	python3 -I $(HOOK)/tools/acetool.py mkplayer $< $@
	$(ARM_SIZE) $<
	python3 -I tools/module_report.py $< $@ build/module

# Real aceplayer.bin through the flashed loader under Unicorn (needs the
# 'unicorn' package and `make -C hook` for the patched image).
EMU_PYTHON ?= python3
EMU_IMAGE  ?= $(HOOK)/build/patch/ace-mt6261-flash-4mb-20261207-mtkclient-ace.bin
emu-module: build/aceplayer.bin
	$(EMU_PYTHON) -I tests/emu_module.py $(EMU_IMAGE) build/aceplayer.bin
	$(EMU_PYTHON) -I tests/emu_h263.py $(EMU_IMAGE) build/aceplayer.bin

# --- abandoned bare-metal BROM backend (kept for RAM-only LCD experiments) ---
arm: build/aceplayer-mt6261.bin

build/aceplayer-mt6261.elf: $(CORE_SRCS) src/mt6261_hw.c src/main_mt6261.c src/mt6261.ld
	mkdir -p build
	$(ARM_CC) $(ARM_CFLAGS) -T src/mt6261.ld -Wl,--gc-sections -o $@ \
		$(CORE_SRCS) src/mt6261_hw.c src/main_mt6261.c -lgcc
	$(ARM_SIZE) $@

build/aceplayer-mt6261.bin: build/aceplayer-mt6261.elf
	$(ARM_OBJCOPY) -O binary $< $@
	ls -lh $@

clean:
	rm -rf build tests/fixtures
