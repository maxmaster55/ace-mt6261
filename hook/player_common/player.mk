# player.mk - link flags every aceplayer.bin must be linked with. Shared by
# hook/Makefile (test and diagnostic players) and the root module build:
#
#   include hook/player_common/player.mk
#   $(CC) ... $(ACE_PLAYER_LDFLAGS) -o player.elf start.o ...
#
#   -q            keep R_ARM_ABS32 relocations: acetool.py mkplayer turns them
#                 into the loader's relocation list
#   --pic-veneer  ARM<->Thumb veneers compute their target from PC; the default
#                 ones hold an absolute address the loader cannot relocate
#                 (mkplayer rejects them)
ACE_PLAYER_DIR := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
ACE_PLAYER_LDFLAGS := -nostdlib -Wl,--gc-sections -Wl,--no-warn-rwx-segments -Wl,-q \
                      -Wl,--pic-veneer -T $(ACE_PLAYER_DIR)/player.ld
