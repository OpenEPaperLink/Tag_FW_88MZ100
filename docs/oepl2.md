# OEPL2 firmware (`tag_fw/oepl2`)

Speaks the OEPL2 protocol (version 2): authenticated and encrypted, with a pairing code per tag.

## Build
    cd tag_fw/oepl2
    make ARMGCC=/path/to/gcc-arm-none-eabi/bin/ firmware            # build/main2-fw.bin, code and file system
    make ARMGCC=... PANEL=75BW firmware                             # 75BWR (default), 75BW, 42BWR, 42BW

`EXTRA="-DFW_VERSION2=0x0107"` sets the version. The access point only sends an update with another version number than the tag's own.
The file system with fonts and pictures comes from `tag_fw/build/fs.img` (made with `tag_fw/mkfsOEPL`).

Only **75BWR has run on a tag**. The others build; for the 4.2" the screen layouts were checked, the display driver was not.

## Flash layout
See `flashmap.h`. OEPL1's settings sector (7F000) is read for the MAC and panel type and never written, so going back to OEPL1 keeps them.

## What it does
- **Pairing:** shows a code and a QR code (`OEPL2:<MAC>:<CODE>`), also as text on the NFC chip until the tag is paired.
- **No MAC:** makes a temporary one from the flash chip's serial number, the same after every reset. Set the real one from the web page;
  the tag keeps its pairing.
- **Images:** raw or zlib (8 KB window), two slots, so a failed transfer leaves the old image intact. 61440 bytes take 4 s, a zlib image
  of 2 KB 0.13 s. ACKs are off on a strong link (8% faster) and on below -75 dBm.
- **Updates over the air:** received into a staging area, checked for size, start address and panel type, then copied over the old firmware.
  A power cut during that last copy (2 s) needs the serial port to recover.
- **No access point:** icon after 30 minutes. After a week (unpaired: a day) the tag stops searching and shows "Sleeping", refreshed every week
  in one of eight places. A reset ends it, and so should a phone.
- **NFC:** writes content from the web page. A phone should wake the tag for a check-in at once; a second tap within a minute shows
  a diagnostics screen. Not tried with a phone yet.
- **Watchdog:** 2.1 s, started first in `main()`.

## Tests
`make MAIN=test_crypto`, `test_store` (**erases the pairing**), `test_radio`, `test_wdt`, `test_nfc`, `test_nfcscan`: small programs to run from
RAM. `test_nfcscan` with `-DNFC_REPAIR=0xAA,...` writes the chip's own 16 bytes of block 0 back when it has lost its I2C address.

Build flags for `main2`: `NO_SLEEP`, `NO_DRAW`, `FAST_DRAW`, `FAST_TIMERS`, `TIME_DIV=n`, `TEST_NO_AP`, `CHANNELS=...`, `XFER_BENCH=...`, `UI_TEST`.

## Tested on a 7.5" BWR tag
Pairing, unpairing, check-ins from deep sleep, scanning, raw and zlib images (pixels compared), identify, reboot, redraw with icons, changing the
MAC, firmware updates over the air (three), NFC content, and the no-connection mode with shortened timers.

Not tested: waking by phone, refusal of a wrong panel type by the tag itself (the coordinator refuses first), battery operation and sleep
current, a really bad radio link, the other panels.
