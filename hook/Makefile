# hook/Makefile - stage 1 of the Ace MT6261D player hook.
#
#   nix develop /home/maxmaster/data/proj/itel#kernel -c make -C hook
#
# Outputs (build/):
#   loader.elf / loader.bin    XIP loader for flash 0x8F800 (<= 2048 bytes)
#   loader_diag.*              same loader, logging every step to acelog.txt
#   patch/loader_diag.bin      its 2048-byte flash blob (full image in patch_diag/)
#   aceplayer_diag.bin         diagnostic player (copy to the card as aceplayer.bin)
#   aceplayer.bin              test player, copy to the memory card root
#   patch/                     table + loader blobs, revert data, patched image
#
#   make emu-test EMU_PYTHON=/path/to/venv-with-unicorn/bin/python

CROSS    ?= arm-none-eabi-
CC       := $(CROSS)gcc
OBJCOPY  := $(CROSS)objcopy
OBJDUMP  := $(CROSS)objdump
SIZE     := $(CROSS)size
PYTHON   ?= python3 -I
# emu-test needs the 'unicorn' package
EMU_PYTHON ?= $(PYTHON)

DUMP     ?= ../dump/ace-mt6261-flash-4mb-20261207-mtkclient.bin
B        := build

ARCH     := -mcpu=arm926ej-s -mthumb -mthumb-interwork
CFLAGS   := $(ARCH) -Os -std=c11 -Wall -Wextra -Werror -ffreestanding -nostdlib \
            -fno-common -fno-jump-tables -fno-tree-loop-distribute-patterns \
            -ffunction-sections -fdata-sections -Iinclude -Iloader
LDFLAGS  := -nostdlib -Wl,--gc-sections -Wl,--no-warn-rwx-segments
include player_common/player.mk
# ARM/Thumb lint input (tools/acetool.py lint): plain NOR from the dump, ALICE unpacked
ALICE    ?= ../unpacked/alice-py.bin
FW       := --dump $(DUMP) --alice $(ALICE)

.PHONY: all loader player patch diag emu-test disasm clean

all: loader player patch diag

loader: $(B)/loader.bin
player: $(B)/aceplayer.bin
patch:  $(B)/patch/manifest.txt
diag:   $(B)/patch/loader_diag.bin $(B)/aceplayer_diag.bin

$(B):
	mkdir -p $@

# --- loader: position dependent, executes in place at 0x1008F800 ---
LOADER_SRC := loader/loader.c loader/fw_ace.h loader/loader.ld include/ace_abi.h include/ace_log.h

$(B)/loader.elf: $(LOADER_SRC) | $(B)
	$(CC) $(CFLAGS) $(LDFLAGS) -T loader/loader.ld -o $@ loader/loader.c
	$(SIZE) $@

# diagnostic build: same code plus a log line per step (ACE_LDR_LOG)
$(B)/loader_diag.elf: $(LOADER_SRC) | $(B)
	$(CC) $(CFLAGS) -DACE_LDR_LOG $(LDFLAGS) -T loader/loader.ld -o $@ loader/loader.c
	$(SIZE) $@

# The ARM/Thumb lint (+ its bit-flip self-test) runs on every loader build.
$(B)/loader.bin $(B)/loader_diag.bin: $(B)/%.bin: $(B)/%.elf tools/acetool.py
	$(PYTHON) tools/acetool.py lint --selftest $< $(FW)
	$(OBJCOPY) -O binary -j .text $< $@
	@test $$(stat -c %s $@) -le 2048 || { echo "$@ exceeds 2048 bytes"; exit 1; }
	@echo "$@: $$(stat -c %s $@) / 2048 bytes"

# --- test player: linked at 0, relocated by the loader ---
PLAYER_DEPS := player_common/start.S player_common/player.ld player_common/player.mk include/ace_abi.h

$(B)/player_test.elf: $(PLAYER_DEPS) player_test/test_player.c | $(B)
	$(CC) $(CFLAGS) $(ACE_PLAYER_LDFLAGS) -o $@ player_common/start.S player_test/test_player.c

# mkplayer also runs the ARM/Thumb lint and the veneer check
$(B)/aceplayer.bin: $(B)/player_test.elf tools/acetool.py
	$(PYTHON) tools/acetool.py mkplayer $< $@ $(FW)

# --- diagnostic player: logs every step to acelog.txt (include/ace_log.h) ---
$(B)/player_diag.elf: $(PLAYER_DEPS) player_diag/diag_player.c include/ace_log.h loader/fw_ace.h | $(B)
	$(CC) $(CFLAGS) $(ACE_PLAYER_LDFLAGS) -o $@ player_common/start.S player_diag/diag_player.c

$(B)/aceplayer_diag.bin: $(B)/player_diag.elf tools/acetool.py
	$(PYTHON) tools/acetool.py mkplayer $< $@ $(FW)

# --- flash patch products ---
$(B)/patch/manifest.txt: $(B)/loader.elf $(B)/loader.bin tools/acetool.py $(DUMP)
	$(PYTHON) tools/acetool.py mkpatch --dump $(DUMP) --loader-elf $(B)/loader.elf \
		--loader-bin $(B)/loader.bin --out $(B)/patch

$(B)/patch_diag/manifest.txt: $(B)/loader_diag.elf $(B)/loader_diag.bin tools/acetool.py $(DUMP)
	$(PYTHON) tools/acetool.py mkpatch --dump $(DUMP) --loader-elf $(B)/loader_diag.elf \
		--loader-bin $(B)/loader_diag.bin --out $(B)/patch_diag

$(B)/patch/loader_diag.bin: $(B)/patch_diag/manifest.txt $(B)/patch/manifest.txt
	cp $(B)/patch_diag/loader.bin $@

# --- emulated run of the patched image's loader + test player (Unicorn) ---
PATCHED  := $(basename $(notdir $(DUMP)))-ace.bin

emu-test: $(B)/patch/manifest.txt $(B)/patch_diag/manifest.txt $(B)/aceplayer.bin \
		$(B)/aceplayer_diag.bin tests/emu_test.py
	$(EMU_PYTHON) tests/emu_test.py $(B)/patch/$(PATCHED) $(B)/aceplayer.bin \
		--ppm $(B)/emu_screen.ppm --image $(B)/patch_diag/$(PATCHED) \
		--diag-player $(B)/aceplayer_diag.bin

disasm: $(B)/loader.elf $(B)/player_test.elf
	$(OBJDUMP) -d $(B)/loader.elf > $(B)/loader.dis
	$(OBJDUMP) -dr $(B)/player_test.elf > $(B)/player_test.dis

clean:
	rm -r -f build
