# Changelog

The OEPL2 firmware's versions (`FW_VERSION2` in `tag_fw/oepl2/app.h`). Each release's notes are its section here.
For OEPL1, see the tag [`oepl1-final`](https://github.com/OpenEPaperLink/Tag_FW_88MZ100/tree/oepl1-final).

## 0122

- **Battery type** (OEPL2_Protocol spec/06, command BATTERY 20): a tag can be told it runs on NiMH cells. It keeps that in its
  settings (through an unpair and a new pairing too) and reports it in identify TLV 19, with its limits per type. For NiMH the
  low-battery icon comes on below 2350 mV at rest instead of 2550 mV; no updates (2200 mV) and switching off (2000 mV) with the
  radio on stay. Storage mode sets it back to primary cells. A coordinator 2.9.0 or later offers it (expert settings)
- **The 7.5" black/white/red tag says what it uses** (identify TLV 12: 3.0 uA asleep, 0.79 mC a check-in, as measured in
  `docs/oepl2.md`), for the coordinator's battery-life estimate. No figures for pictures yet (TLV 1A): not measured per KB
- The identify packet has room for 320 bytes (255 before: a 7.5" BWR with five refresh modes, a name and NFC had no room left)
- 0120 and 0121 were not released: 0122 has their changes, below
- **New board: the Solum M2 7.5" black/white tag** (`M2_88MZ_75_BW`, its own file in this release). Four refresh modes made from the
  panel's own waveform, measured on the tag (`docs/refresh75bw.md`): the panel's own 4.5 s, mode 2 3.2 s (the shake once: by every
  measure the same picture, removes ghosting), mode 3 2.4 s (the same at 67 Hz: no shadows after ten in a row; the coordinator's
  "auto"), mode 4 1.0 s (shadows, for previews). Times at 20 to 25 C
- On a black and white panel the tag's own redraws (after the diagnostics screen, after a restart) use the quickest mode without
  shadows that may run instead of the full refresh
- Register refresh modes start sooner: only the waveform phases a mode uses are read from the display's flash (100 -> 32 ms on the
  7.5" black/white), and black and white rows are packed faster
- **Release builds measured the refresh time wrong:** right after the wake-up from PM2 the RTC count reads 0 for a moment, so the
  time came out as a whole number of 500 ms slices (2.0 s for 2.4 s, in about half the refreshes), and a refresh shorter than 1 s
  could be taken for a failed one; three of those in a row switch the display off. Debug builds were not affected: their log
  line in the interrupt waited long enough
- 4.4 KB less code (printf without floating point, which nothing printed): less for the boot ROM to copy at every wake-up

## 0119

- **The tag's own name** (OEPL2_Protocol spec/06: command 18 NAME, identify TLV 16, feature bit 13): up to 20 plain characters, kept on
  the tag, shown on the "Paired!" and diagnostics screens. A coordinator (2.5.0 and later) sends its name for the tag and takes the
  tag's when it has none. Kept when the tag is unpaired, cleared by storage mode, never sent unencrypted
- Shared_Tag_CPP_Libraries main again (b245524), one library with the nRF52811 firmware: the built-in compressed image fix this
  firmware used from a branch is merged there, with drawing fixes (mirrored items one off and reading past their bitmap, no clipping
  at the screen's edges, a leak when the draw list is full) and faster drawing across the display's lines
- (0116 to 0118 were test builds)

## 0115

- **Diagnostics screen on command** (DIAG, feature bit 11): for the given seconds, a minute by default, then the picture comes back; a new
  image ends it. A phone now needs **three taps within a minute** (was two). The screen is drawn after the check-in, as for the command:
  drawn straight from the phone's wake-up it reset the 7.5" (watchdog), not seen since
- The refresh wait feeds the watchdog instead of trusting that it stands still in PM2
- "Updating..." with the shortest refresh: the new firmware draws the picture again over it anyway
- The long-term sleep screen moves and refreshes once a day instead of once a week

- **Release builds have no UART log** (about 4.5 KB less flash, a little less energy; the UART stays off). `make LOG=1` gives a debug build with the log.
- **Transfers through an EFR32MG21 AP work:** they failed at the first block. The tag asked for MAC-level ACKs on the parts, the AP missed
  most of them and sent every part three times, and while the radio answered those repeats by itself the AES engine stalled: the block MAC
  came out different at every try. Now an AES run that times out is done again, the tag no longer asks for ACKs on parts (a lost part
  costs a new request; the ACKs were slower on a good link too), and repeated parts keep the tag listening instead of asking again
- **Signal strength reads right:** the radio's RSSI was about 15 dB low (the APs measure the tag 15 dB stronger than the tag measures
  them, with both at +10 dBm). This also made the tag ask for ACKs on links that were good
- The watchdog is fed while a long burst of parts keeps coming

Version 0114 was never released: its changes are part of 0115.

## 0113

- **New board: the Solum M2 4.2" black/white/red tag** (`M2_88MZ_42_BWR`, its own file in this release). The panel's own waveform from the
  display controller is drawn at 100 Hz instead of 150 Hz: black is black, red is red, and thin lines and small text keep their ink, where the
  original firmware's picture looks pale and blurry. One refresh mode, 17 s at room temperature (`docs/refresh42.md`)
- **Storage mode** (STORAGE command, feature bit 9): the tag confirms, forgets its pairing and its image, draws the screen white twice with
  its longest full refresh and then sleeps with no wake source at all until the power is removed. After that it starts unpaired, with a new code
- **Temperature:** the SoC's reading is signed now; below the sensor's offset it used to read 0 C. The 4.2" reports its display controller's
  sensor instead, because the SoC's reads far off on that board
- **Identify loop fixed:** an acknowledgement that echoes any part of the identify counts and the masks add up, so a lost first part no longer
  makes the tag identify again at every check-in. After an acknowledgement only the missing parts are sent again

Version 0112 was never released: its changes are part of 0113.

## 0111

- After a restart, "Sleeping", the diagnostics screen and the no-signal and battery icons no longer stay on the screen: once the tag is online again it draws
  its image, or "Paired!" without one
- Such a redraw comes after the first check-in, so the coordinator hears of the restart at once

## 0110

- **Pairing is reported at once:** the tag checks in before it refreshes its screen, 0.4 s after pairing instead of 30 s. An image that comes with the
  answer replaces the pairing code directly, without the "Paired!" screen
- A restart, power loss or update right after pairing no longer leaves the used code or "Updating..." on the screen

## 010F

The first release, for the Solum M2 **7.5" black/white/red** tag (`M2_88MZ_75_BWR`).

- Pairing with a code on the screen, authenticated and encrypted messages, several access points, updates over the air
- Images in raw 1/2 bpp and zlib, NFC content, a redraw with status icons
- Five refresh modes chosen by the coordinator: a black and white image in 3.9 s instead of 30 s. The tag forces a full refresh now and then
- Tells the coordinator where to find its updates (this repository)
- Battery voltage at rest and under load; no updates below 2.2 V, switched off below 2.0 V
- Works with panels that need two resets to wake from a longer deep sleep

**Not tested yet:** a real battery, waking the tag with a phone, refreshing at anything but room temperature. The 7.5" black/white and the 4.2" tags are not in this
release: their firmware builds, but has never run on a tag.

**Installing:** a tag with OEPL1 needs this firmware over its serial port once, see
[tools/README.md](https://github.com/OpenEPaperLink/Tag_FW_88MZ100/blob/main/tools/README.md). **Make a full dump of its flash first.** After
that, updates go over the air.
