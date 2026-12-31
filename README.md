# 88MZ100 tag firmware (OEPL2)

Firmware for e-paper tags with the Marvell/Synaptics **88MZ100** chip: the Solum M2 **7.5"** and **4.2"** tags. It speaks
**OEPL2**, the secure redesign of OpenEPaperLink: pairing with a code on the tag's own screen, and every message authenticated.

- Protocol: [OEPL2_Protocol](https://github.com/OpenEPaperLink/OEPL2_Protocol), with the specification, the user guide and
  [what each tag firmware can do](https://github.com/OpenEPaperLink/OEPL2_Protocol/blob/main/docs/features.md)
- Coordinator (keys, images, web page): [OEPL2_Coordinator](https://github.com/OpenEPaperLink/OEPL2_Coordinator)

**The last OEPL1 version:** [`oepl1-final`](https://github.com/OpenEPaperLink/Tag_FW_88MZ100/tree/oepl1-final). An OEPL2 tag does not talk to
an OEPL1 access point, or the other way round.

## State

| tag | |
|---|---|
| 7.5" black/white/red | works: images, updates over the air, NFC content, refresh modes, battery limits |
| 4.2" black/white/red | works: pairing, images, redraw, storage mode; its own waveform at 100 Hz for a sharper picture (`docs/refresh42.md`). One refresh mode (17 s) |
| 7.5" black/white | works: pairing, images, redraw, diagnostics, updates over the air, NFC content. Four refresh modes made from the panel's own waveform: 4.5, 3.2, 2.4 and 1.0 s (`docs/refresh75bw.md`) |
| 4.2" black/white | builds, **never tried on a tag** |

What has been tested and what has not: [docs/oepl2.md](docs/oepl2.md).

## Start here

- [docs/oepl2.md](docs/oepl2.md): build the firmware, and how it behaves
- [tools/README.md](tools/README.md): put it on a tag over the serial port. **Make a full dump of the tag's flash first**: it holds the
  tag's own MAC address and calibration
- [docs/README.md](docs/README.md): everything learned about the chip, the display and its waveforms

Clone with the shared libraries: `git clone --recurse-submodules https://github.com/OpenEPaperLink/Tag_FW_88MZ100`

| folder | |
|---|---|
| `tag_fw/oepl2` | the OEPL2 firmware |
| `tag_fw`, `tag_fw/mz100` | display and chip drivers, used by both; the OEPL1 program (`tag_fw/main.cpp`), with a few fixes since `oepl1-final` |
| `common`, `shared` | libraries shared with other tags (submodules) |
| `tools` | boot ROM client, flash tool, serial log |

## A tag's MAC address

It is on the label on the tag's side, with `0000` in front. OEPL2 reads it from the last flash sector (7F020), where OEPL1 keeps it.
OEPL1 builds up to `oepl1-final` contain an example address: tags that were flashed without filling in their own **share that address**
with each other. Set the address from the label before you pair such a tag. A tag without any address makes a temporary one from its flash chip's
serial number.

## License and credits

Free for hobby and other non-commercial use: see [tag_fw/LICENSE.txt](tag_fw/LICENSE.txt). Parts have a license of their own, named in the
file. Who made this: [AUTHORS.md](AUTHORS.md).
