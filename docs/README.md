# 88MZ100 documentation

- [soc.md](soc.md): the chip. Memory map, boot ROM, sleep, AES engine, radio, watchdog, and what goes wrong without a warning
- [sdk.md](sdk.md): the driver files in `tag_fw/mz100`, which parts are used, and their traps
- [hardware.md](hardware.md): the Solum M2 7.5" tag. Pins, display, NFC chip
- [refresh.md](refresh.md): the display's waveforms, their charge balance, and the refresh modes
- [refresh75bw.md](refresh75bw.md): the same for the 7.5" black/white panel, with measurements
- [refresh42.md](refresh42.md): the 4.2" black/white/red panel
- [oepl2.md](oepl2.md): the OEPL2 firmware in `tag_fw/oepl2`. Building, flashing, flash layout, behaviour, what has been tested

"Measured" means read from the chip or tried on a tag. Anything else is marked as inferred or not tried.
