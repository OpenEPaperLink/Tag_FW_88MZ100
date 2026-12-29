# Display refresh (UC8159, 7.5" BWR)

How the panel's waveform works, and the refresh modes the OEPL2 firmware makes from it. Nothing here writes to the display's own flash.

## The panel's waveform
The display's SPI flash holds tables for nine temperature ranges: below 2, 4, 7, 10, 15, 20, 25, 30 and 60 C (limits at 25002, in half
degrees). Per range:

| table | address | size |
|---|---|---|
| colours: black, white, gray 1, gray 2, red 0 to 3 | 2080 x range + 260 x colour | 20 phases of 13 bytes |
| common electrode (vcom) | 20800 + 220 x range | 20 phases of 11 bytes |
| XON | 23000 + 200 x range | 20 phases of 10 bytes |
| voltages of levels 3 and 4 (register 01, bytes 3 and 4) | 25011 + 2 x range | 2 bytes |
| frame rate (register 30), vcom voltage (register 82) | 25039, 25049 | 1 byte per range |

A phase is: repeat count, eight levels (4, 2 or 1 bits each, first step in the high bits), eight step lengths in frames. Frame rate 3C = 50 Hz,
3A = 100 Hz. Pixel levels: 0 = ground, 1 = +15 V, 2 = -15 V, 3 and 4 = the two voltages for red. Vcom levels: 0, 1 = positive,
2 = negative, so a pixel sees the *difference* of the two.

| phase | purpose |
|---|---|
| 0 | the opposite of what follows, to cancel its charge |
| 1, 2 | fast and slow shake, against ghosting |
| 3 | black and white |
| 4, 5, 6 | red, with a little black and white in 4 and 5 |

**Every pixel ends near zero charge.** Adding up (pixel - vcom) x frames gives the same number for black and for white: +21 and +21 at 20 to 25 C,
-25 and -25 in the ranges below 4 C. That charge is what wears a panel, so a short mode should end near zero as well. A full refresh
removes ghosting, but it does *not* undo the charge that other refreshes left: it is neutral itself.

**The voltages for red** are 3 V + 0.2 V x value: 10.2 V below 2 C, 8.0 V at 20 to 25 C, 7.4 V above, and -15 V for level 4. Found by asking
which voltages make red end at the same charge as black and white: in all nine ranges that fits to within one frame. With its own waveform
the controller fetches them itself. With a waveform from the registers it uses register 01, and the original driver put a fixed 4 V there: red came
out nearly black (photo). `loadRedVoltages()` now sets the panel's own values.

Gray 1 repeats phase 5 eight times, everything else two to four times, and all wait for it. We never draw gray.

Below 4 C the panel's own refresh takes about 50 s. The original driver gave up after 45 s; now 75 s.

## Modes
| mode | | time at 20-25 C | net charge black / white | removes ghosting |
|---|---|---|---|---|
| 0 | the panel's own | 30.0 s | +21 / +21 | yes |
| 1 | the same without the gray part | 23.5 s | +21 / +21 | yes |
| 2 | black and white: phases 0 to 5 without the red and idle steps, 100 Hz | 7.6 s | +21 / +21 | yes |
| 3 | black and white: phase 0 once, 1, 2 once, 3 three times, 100 Hz | 3.9 s | +5 / -7 | not counted as such |
| 4 | black and white: as 3 without phase 1 | 2.3 s | +5 / -7 | no, leaves shadows |

Times are measured. In modes 2 to 4 red comes out as black.

**Judged on the panel** (photos, 21 to 23 C), each drawn straight over a card with large red and black areas:

| | |
|---|---|
| mode 1 | red, black, white and single red dots look the same as in mode 0 |
| mode 2 | no shadows |
| mode 3 | no shadows; a checkerboard of single pixels comes out darker than in mode 2 |
| mode 4 | clear pinkish shadows, of the old black as well as of the old red: good for a preview before a full refresh |
| as 4 with phase 2 three times, 3.0 s | very light pink shadows (not kept) |

Twenty times mode 3 in a row with two cards in turn: still no shadows. The 21st came out as a full refresh, as it should.

Charge for a new black and white image or a colour card, transfer included (3.0 V): mode 0 310 mC, mode 1 275 mC, mode 3 99 mC.

The fast shake (phase 1) is what removes the shadows; it adds no charge. The original driver's short mode (phase 2 once and phase 3, 1.6 s) is not
offered: it ends at **+193 / -47**, and up to +455 / -125 in the cold, at every refresh. The OEPL1 firmware still uses it for its own screens.

The modes are built from the table for the present temperature (`uc8159::loadMode()`). Before use the tag adds up the charge itself; a mode that
should be balanced but is not, or a table with another layout, gives mode 0 instead.

## Limits on the tag
- Modes that do not remove ghosting run at most so many times in a row (mode 3: 20, mode 4: 5), whoever asks. Then a full refresh takes
  the place of the one that was asked. The tag's own screens and icons count too.
- After power-on the count is lost, so the first refresh is always a full one.
- An unknown mode, or a temperature outside the mode's range: full refresh.

## Protocol
Agreed with the coordinator; `PROTOCOL.md` there has the details.
- Identify TLV 0F lists the modes: id, capability flags, which colours come out right, time, limit in a row, temperature range. The coordinator goes by
  the flags, not by the ids.
- IMAGE and REDRAW take options after their arguments: 01 up to four modes, run one after the other; 03 a lower limit in a row.
- Capability bit 8 (0100) marks a mode that leaves shadows: never chosen automatically, only for "fastest" or as a preview before a clearing one.
- Check-in TLV 09: the mode that really ran, its time, and the number of refreshes since the last one that removes ghosting.
