# Display refresh (UC8159, 7.5" black/white)

The Solum M2 7.5" black/white tag: 640 x 384, the same UC8159 controller and pins as the black/white/red tag
(`refresh.md`), OEPL1 profile at 7F020: bpp 1, controller 0, type 0x26. The display module's own SPI flash (Winbond,
JEDEC `EF 30 12`) holds its waveform in the layout of the black/white/red panel, in 0000 to 61FF. Read with
`make MAIN=test_epdrom PANEL=75BW LOG=1` from RAM; nothing here writes to that flash.

## The panel's waveform
Nine temperature ranges, limits at 25002 (half degrees): below 3, 6, 10, 15, 20, 25, 30, 40 and 50 C; the tables
from 25 C up are all the same. Frame rate (25039) 0x3C = 50 Hz in every range, vcom DC
(25049) 0x04 in every range, levels 3 and 4 (25011) 0x0A / 0x3C, not used. "S14" at 25036, 640 x 384 at 25031.

Only the tables for black (0x21) and white (0x22) drive anything; gray and red repeat the timing with all levels at
ground. The common electrode stays at ground in every phase, so a pixel's charge is its own level times frames.

| phase | what it does | 20-25 C | 15-20 C | below 15 C |
|---|---|---|---|---|
| 0 | the opposite of what follows | 33 frames | 44 | 50 to 92 |
| 1 | shake, -15 / +15 V in turn, net zero | 2 x 64 | 2 x 78 | 2 x 96 to 2 x 170 |
| 2 | short shake that already drives a little | 34 | 42 | the final drive (there is no phase 3) |
| 3 | black and white | 29 | 34 | - |
| | **the panel's own refresh** | 224 = 4.48 s | 276 = 5.52 s | 6.6 to 11.5 s |

**Every range ends at zero charge** for black and for white, also without phase 1, which is net zero by itself.

## Modes
| mode | | time at 20-25 C | removes ghosting |
|---|---|---|---|
| 0 | the panel's own (from its flash, 50 Hz) | 4.5 s | yes |
| 2 | phases 0, 1 once, 2, 3 at 50 Hz | 3.2 s | yes |
| 3 | as 2 at 67 Hz (PLL 0x3B) | 2.4 s | not counted as such; at most 20 in a row |
| 4 | phases 0, 2, 3 at 100 Hz (0x3A) | 1.0 s | no, leaves shadows; at most 5 in a row |

Times are measured (2.42 s gives 0x3B = 66.8 Hz). At 25 C and above phase 1 runs once anyway: mode 2 is then
the same as mode 0 (3.8 s), mode 3 2.8 s. The coordinator's "auto" takes mode 3. The tag's own redraws (after the
diagnostics screen) take the quickest mode without shadows that may run; after a restart that is mode 2.

## Measured on the panel (21 C, controller range 20-25 C)
A test card (targets of 1 and 2 px lines, checkerboards, text) drawn straight over a checkerboard of 32 px squares that was drawn with
mode 0. Webcam, about 1.1 camera pixels per panel pixel, so the numbers are for comparing settings only.
"black" and "white" in camera values (the camera's exposure moves them); t16: 16 px text, share of its ink that
shows; ghost: what is left of the checkerboard in the big white and black areas, % of white - black.

| | time | white | black | white/black | t16 | thin lines k1v / w1v | ghost W / K |
|---|---|---|---|---|---|---|---|
| mode 0 (panel's own) | 4.50 s | 141.6 | 30.0 | 4.72 | 0.38 | 0.97 / 0.67 | 0.3 / -0.4 |
| all phases from the registers, 50 Hz | 4.50 s | 127.0 | 25.0 | 5.09 | 0.40 | 1.06 / 0.58 | 0.2 / -0.3 |
| **mode 2** | 3.22 s | 145.0 | 32.0 | 4.53 | 0.39 | 0.96 / 0.67 | 0.3 / -0.2 |
| **mode 3** | 2.42 s | 124.0 | 25.1 | 4.95 | 0.41 | 1.09 / 0.60 | 0.7 / 0.5 |
| mode 3, after 10 times mode 3 with the checkerboard and its inverse in turn | 2.42 s | 123.0 | 25.0 | 4.92 | 0.41 | 1.10 / 0.59 | 0.4 / 0.2 |
| all phases at 100 Hz | 2.25 s | 125.2 | 28.3 | 4.42 | 0.29 | 1.02 / 0.65 | 1.1 / 1.3 |
| phases 0, 1 once, 2, 3 at 100 Hz | 1.61 s | 143.0 | 38.5 | 3.72 | 0.28 | 0.93 / 0.74 | 1.9 / 4.9 |
| phases 0, 2, 3 at 50 Hz | 1.95 s | 143.0 | 36.5 | 3.92 | 0.33 | 0.92 / 0.70 | 2.4 / 3.1 |
| **mode 4** | 0.98 s | 123.0 | 36.9 | 3.33 | 0.19 | 0.94 / 0.65 | 6.8 / 15.2 |

Repeatability: the same settings twice differ by about 0.05 in the shares and 0.3 in the ghost.

- Unlike the 4.2" (`refresh42.md`) the panel's own refresh is not underdriven: 50 Hz is a slow rate already.
- 67 Hz loses nothing; at 100 Hz thin lines and text get paler (t16 0.29 instead of 0.39) and the
  checkerboard starts to show. The same as on the 4.2": the line time matters, not only the total drive.
- One shake is as good as two at 20-25 C, by every number here and by eye.
- Without the shake the checkerboard stays visible (mode 4: clearly, as on the black/white/red tag's mode 4).

## Faster to start
Before the panel starts, the tag renders the rows and loads the waveform: 0.6 s before, now 0.5 s.
The waveform is read only for the phases a mode can use and not at all for the empty gray and red tables
(100 -> 32 ms), and the rows are packed two pixels per byte by table (card A 135 -> 97 ms to render). The rest:
start-up of the controller 0.29 s (reset twice, power on twice), sending the 120 KB of pixel data 0.13 s.
