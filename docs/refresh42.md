# Display refresh (UC8176, 4.2" BWR, 400x300)

The 4.2" M2 tag with the 88MZ100. Its controller is a UC8176; the waveform is in the controller's OTP. Nothing here writes the OTP.

## The panel's waveform (OTP)
Read with ROTP (command A2, the first byte is a dummy): 4 KB, then it wraps. **Never send A0 or A1: they program the OTP.**

| address | what |
|---|---|
| 000 | A5, CDI 87, upper temperature limits of the nine ranges: 5 10 15 20 25 30 35 40 127 C |
| 010 | 400x300, "M0BA" |
| 020 | A5, PSR 0F 00, booster 17 17 17, 00, CDI 77, TCON 22, 400x300 |
| 100 + 100 x range | 218 bytes: PLL, 00, VDH, VDL, VDHR, VCOM DC, VCOM LUT (44 bytes), LUTs for registers 21 (WW), 22 (red), 23 (white), 24 (black), 42 bytes each |

A LUT is 7 groups of: levels (4 x 2 bits, first step in the high bits), 4 step lengths in frames, repeat count. All five LUTs of a block have the
same step lengths. Pixel levels: 0 ground, 1 VDH, 2 VDL, 3 VDHR (red). Common electrode: 0 its DC level, 1 VDH, 2 VDL. Every LUT ends at zero net
charge (pixel minus common, over the frames), counting VDHR as 2.4 V + 0.2 V x its code.

On this panel: VDH = VDL = 11.0 V, VCOM DC -1.0 V, VDHR 8.0 V below 10 C and 5.0-6.0 V above. Frame rate: 50 Hz below 10 C, 100 Hz at 10-15 C,
**150 Hz from 15 C up**. At 20-25 C a refresh is 1726 frames, 11.3 s. The controller picks the range with the first limit at or above the temperature.

## What the firmware changes, and why
At 150 Hz this panel is underdriven: black comes out grey, red dull, and lines and text of one or two pixels get about half their ink, which reads
as a blurry picture (stock firmware and OEPL1 alike). The same waveform at 100 Hz draws them fully. At an equal total time 150 Hz is still worse
than 100 Hz, so it is the time per gate line that is too short, not only the drive time. Slower than 100 Hz black starts to spread: white lines of one
pixel in black fill in.

So `uc8176::epdSetup()` reads the block for the temperature from the OTP, checks the layout and the charge balance, and loads it through the
registers with the frame rate capped at 100 Hz (PLL 3A). 50 and 67 Hz blocks are kept as they are. A block it does not understand: the OTP waveform
as before. A refresh at 20-25 C takes 17 s instead of 11 s, 45 s below 5 C as before.

Measured from webcam photos of a test card (21 C), share of the ink that should be there, 1.0 = as dark as a large area:

| | stock (OTP, 150 Hz) | 100 Hz |
|---|---|---|
| black, white (relative to the tag's white plastic) | 38 / 77 | 27 / 76 |
| black lines of 1 px on white | 0.74 | 0.91 |
| white lines of 1 px on black | 1.58 | 0.89 |
| 16 px text, black | 0.82 | 1.11 |
| 12 px bold text, red | 0.31 | 0.65 |

No ghost of the picture before was seen after a change of picture. Other things tried: VCOM DC, TCON (0x33 is weaker; 0x22 and 0x11 alike), a higher red
voltage: no clear gain.
