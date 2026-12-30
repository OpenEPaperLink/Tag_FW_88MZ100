# Changelog

The OEPL2 firmware's versions (`FW_VERSION2` in `tag_fw/oepl2/app.h`). Each release's notes are its section here.
For OEPL1, see the tag [`oepl1-final`](https://github.com/OpenEPaperLink/Tag_FW_88MZ100/tree/oepl1-final).

## 0113 (in development)

- **Storage mode** (STORAGE command, feature bit 9): the tag confirms, forgets its pairing and its image, draws the screen white twice with
  its longest full refresh and then sleeps with no wake source at all until the power is removed. After that it starts unpaired, with a new code
- Identify loop fixed: an ASSOC_ACK that echoes any part of the identify counts and the masks add up, so a lost first part no longer makes
  the tag identify again at every check-in. After an ACK only the missing parts are sent again

## 0112

- **New: the Solum M2 4.2" black/white/red tag** (`M2_88MZ_42_BWR`). Its panel's own waveform is drawn at 100 Hz instead of 150 Hz: black is
  black, red is red, and thin lines and small text keep their ink, where the original firmware's picture looks pale and blurry. One refresh mode, 17 s
- The temperature no longer reads 0 C below the sensor's offset: the SoC's reading is signed now. The 4.2" reports its display controller's sensor,
  because the SoC's reads far off on that board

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
