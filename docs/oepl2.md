# OEPL2 firmware (`tag_fw/oepl2`)

Speaks the OEPL2 protocol (version 2): authenticated and encrypted, with a pairing code per tag.

## Build
    cd tag_fw/oepl2
    make ARMGCC=/path/to/gcc-arm-none-eabi/bin/ firmware            # build/main2-fw.bin, code and file system
    make ARMGCC=... PANEL=75BW firmware                             # 75BWR (default), 75BW, 42BWR, 42BW

`EXTRA="-DFW_VERSION2=0x0107"` sets the version. The access point only sends an update with another version number than the tag's own.
The file system with fonts and pictures comes from `tag_fw/build/fs.img` (made with `tag_fw/mkfsOEPL`).

**75BWR, 75BW and 42BWR have run on a tag.** 42BWR: pairing, images and redraw tested (the display waveform: `refresh42.md`). 75BW: see below (`refresh75bw.md`). 42BW builds only.

`make LOG=1` builds into `build/<name>-log`, so a debug and a release build of one panel do not share objects. Another `EXTRA` needs `make clean` first.

## Flash layout
See `flashmap.h`. OEPL1's settings sector (7F000) is read for the MAC and panel type and never written, so going back to OEPL1 keeps them.

## What it does
- **Pairing:** shows a code and a QR code (`OEPL2:<MAC>:<CODE>`), also as text on the NFC chip until the tag is paired.
  Once paired it checks in first; the code stays on the screen until that is answered. Then it shows "Paired!", or the image that came with the answer.
  A restart by command waits for "Paired!"; after any other reset or an update before that, it is drawn after the next check-in.
- **No MAC:** makes a temporary one from the flash chip's serial number, the same after every reset. Set the real one from the web page;
  the tag keeps its pairing.
- **Images:** raw or zlib (8 KB window), two slots, so a failed transfer leaves the old image intact. 61440 bytes take 4 s, a zlib image
  of 2 KB 0.13 s. ACKs are off on a strong link (8% faster) and on below -75 dBm.
- **Updates over the air:** received into a staging area, checked for size, start address and panel type, then copied over the old firmware.
  A power cut during that last copy (2 s, the screen says "Updating...") leaves no valid firmware: flash it again over the serial port. The
  settings and the pairing survive that. A forced update also installs another build with the same version number.
- **Storage mode** (STORAGE): confirms with a check-in (the AP's ACK is enough), forgets key, pairing code and image, two white full
  refreshes with the longest clearing mode, then PM4 with no RTC and no wake pins: only a power cut (or a reset) ends it, and that is a cold start.
- **Refresh modes:** five, chosen by the coordinator per image; the tag forces a full refresh once every so many. See `refresh.md`.
- **After an update** the new firmware draws the image again over "Updating...".
- **A restart never leaves an old screen:** after a reset in the middle of a drawing, or with "Sleeping", the diagnostics or a no-signal or battery icon on the
  screen, the image (or "Paired!" without one) is drawn again after the first answered check-in. At most three tries in a row.
- **No access point:** icon after 30 minutes. After a week (unpaired: a day) the tag stops searching and shows "Sleeping", refreshed every week
  in one of eight places. A reset ends it, and so should a phone.
- **NFC:** writes content from the web page. A phone should wake the tag for a check-in at once.
- **Diagnostics screen** (DIAG command, or three phone taps within a minute): model, firmware, battery, AP, channel, signal both ways,
  image; drawn after the check-in with the quick refresh, for the command's seconds (a minute by default), then the picture comes back.
  A new image ends it. The taps are tested with simulated wakes only (`NFC_SIM`), not with a phone.
- **Battery:** measured at boot, every 4 hours and on the MEASURE command, at rest and with the radio on (about 30 mA). The value under load
  decides: below 2.2 V no firmware updates, below 2.0 V one last check-in ("battery empty"), then no radio, flash or display any more and a
  new measurement once a day. It comes back by itself above 2.2 V. The icon goes by the value at rest: on below 2.55 V, off above 2.65 V.
- **Watchdog:** 2.1 s, started first in `main()`.
- **Message counters** (OEPL2_Protocol, spec/02-security.md): every start takes a new epoch, sent with only after it was read back from flash.
  After damage to the storage it skips 1024 ahead. When the 65535 are used up, or the count is lost while there is a key, the tag drops its
  key and shows the pairing screen. If the flash takes no new epoch, the tag stays silent and tries again every hour.

## Tests
`tools/test_store_host.sh`: the storage and the message counters on a PC, with a power loss at every byte, damage and write errors.

`make MAIN=test_crypto`, `test_store` (**erases the pairing**), `test_radio`, `test_wdt`, `test_nfc`, `test_nfcscan`: small programs to run from
RAM. `test_nfcscan` with `-DNFC_REPAIR=0xAA,...` writes the chip's own 16 bytes of block 0 back when it has lost its I2C address.

Build flags for `main2`: `BATT_PERIOD=s`, `EMPTY_SLEEP_MS=ms`, `VOLT_TEST` (below), `NO_SLEEP`, `NO_DRAW`, `FAST_DRAW`, `FAST_TIMERS`, `TIME_DIV=n`, `TEST_NO_AP`, `CHANNELS=...`, `XFER_BENCH=...`, `UI_TEST`.

## Tested on a 7.5" BWR tag
Pairing, unpairing, check-ins from deep sleep, scanning, raw and zlib images (pixels compared), identify, reboot, redraw with icons, changing the
MAC, firmware updates over the air, NFC content, the no-connection mode with shortened timers, the battery limits with a falling
supply, and the refresh modes with their limits (at 21 to 23 C only).

Not tested: waking by phone, refusal of a wrong panel type by the tag itself (the coordinator refuses first), a real
battery, a really bad radio link, the other panels.

## Tested on a 7.5" BW tag
Pairing, the screens (pairing, "Paired!", diagnostics, "Updating...", icons, "Sleeping", from `UI_TEST` in RAM), raw and
zlib images, all four refresh modes and the coordinator's auto (mode 3) and preview, ghosting after ten quick refreshes
in a row, redraw with icons, DIAG, MEASURE, NAME, NFC content, an update over the air (110 KB in 6.9 s), check-ins from
deep sleep every 10 s. At 21 C only, powered by the serial jig (3.3 V); no current measured.

## Power (PPK2 at 3.0 V, nothing else connected)
| | |
|---|---|
| deep sleep | 3.0 uA |
| check-in | 48 ms, 0.79 mC; about 20 ms of it is the boot ROM copying the code to RAM |
| new image with a full refresh | 31 s, 278 mC (0.08 mAh), 20 mC of it for the transfer |
| average with a check-in every 30 s / 5 min / 30 min | 30 / 5.7 / 3.5 uA |

After power-on the display module draws 8 or 28 uA extra until it has been started and put to sleep once; the firmware does that at every cold
start (`epdSleepOnly()`). Compared with doing nothing, three power-ons each: 11.0 uA without, 3.3 uA with.

### Lowest supply
Voltages as the chip itself measures them, internal reference:

| | |
|---|---|
| radio, flash, full refresh with good black and red | down to 1.83 V, the lowest tried with the display |
| radio and flash after a wake-up | down to 1.75 V |
| below that | hangs on the wake-up from deep sleep, before `main()`, at 4 to 13 mA. The watchdog does not help, often a higher supply neither: only a power cut |

`VOLT_TEST` (with `VOLT_RESTORE_SIZE=<size of the normal firmware>`, which waits in the update area: `flashfw.py stage`) repeats these loads in
every cycle and reports through the supply current: the radio is switched on and off, 3 ms per half bit, Manchester coded. So nothing but
the supply has to be connected; a serial adapter would feed the tag through its pins. Five steps of the supply up and down by more than
0.2 V, one per cycle, put the normal firmware back.
