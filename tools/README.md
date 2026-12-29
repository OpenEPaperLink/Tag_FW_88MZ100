# Serial tools (Python, pyserial)

They talk to the boot ROM on /dev/ttyUSB0, with the adapter's DTR on the tag's reset.

- `mzrom.py`: the boot ROM's commands; `mzmon.py`: a small monitor in RAM (`mon/`) at 500 kbaud
- `ramrun.py fw.bin SECONDS`: run a program from RAM and show its log. After deep sleep the tag runs what is in flash
- `flashfw.py fw fw.bin CONFIG_1`: write firmware to flash. CONFIG_1 is word 1 of the tag's own boot header (hex): **read it first and
  keep it**, it holds the oscillator's calibration. Settings are left alone. Make a full dump before the first time
- `listen.py SECONDS`: reset the tag and show its log
- `flashfw.py stage fw.bin`: put a firmware in the update area only, for the supply test's way back (see `docs/oepl2.md`)
- `voltdec.py`: `decode(current in uA, samples per second)` finds the supply test's reports in a current recording. Needs numpy; run it for a self-test
- `uidump.py log.txt prefix`: pictures from a `DEBUG_PIXEL_DUMP` log
- `release.sh`: builds the files for a GitHub release into `dist/`, with the notes from CHANGELOG.md
- `test_store_host.sh`: tests `tag_fw/oepl2/store.c` on the PC with simulated flash (gcc)
