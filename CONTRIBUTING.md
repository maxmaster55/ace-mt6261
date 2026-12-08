# Contributing to ace-mt6261

1. Open an issue first for anything bigger than a small fix.
2. Branch from `master`, one change per pull request, and run `make test` first.
3. Add a host test (`tests/`) for every bug fix in the parsers, decoder or player.
4. **Never commit MediaTek material.** That means no flash dumps (they also hold your
   phone's IMEI and calibration), no extracted firmware (`unpacked/`), no IDA
   databases, no decompiler output, and no leaked SDK/BSP headers. Firmware
   addresses and short behaviour notes are fine; pseudocode is not. The IDA
   scripts write their output to `notes/local/`, which git ignores.
5. Every user works from their **own** phone dump in `dump/` (see README).

By contributing you agree that your work is licensed under the MIT licence (`LICENSE`).
