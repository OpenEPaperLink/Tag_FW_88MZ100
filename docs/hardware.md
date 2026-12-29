# Solum M2 7.5" with 88MZ100

640x384, black/white/red, UC8159 controller. The display has its own SPI flash with waveforms: only read, never written.

| pin | use |
|---|---|
| GPIO4 / GPIO6 | serial TX / RX (UART2), also the boot ROM's |
| GPIO1 | NFC chip supply |
| GPIO28 / GPIO29 | NFC SCL / SDA |
| GPIO7 | NFC field detect, falling edge wakes the tag |
| GPIO5 | RF wake-up receiver (not used) |
| GPIO22, 12, 13, 23 | display SPI clock, MOSI, MISO, CS |
| GPIO24, 26, 27, 25, 2 | display reset, D/C, busy, HLT, BS |
| GPIO14 / GPIO15 | SWD clock / data (not tried) |

## Display
- A full refresh with the panel's own waveform takes 30 s. All about the waveform and the shorter modes: `refresh.md`.
- Pixel values on the wire: 0 black, 3 white, 4 red.
- Bad waveforms damage a panel. The OEPL2 firmware only uses phases of the panel's own.

## NFC chip
NTAG I2C 1k (NXP) at I2C address 0x55. It works without supply; the tag only powers it to read or write.
- 16-byte blocks. Block 0: serial number, lock bytes, capability container. 1..0x37 user memory. 0x3A configuration.
- The capability container on the tag here says EE, which is more than a 1k chip has. The size to use is 6D (872 bytes); a phone stops at the
  end of the message anyway, so it was left as it is.
- **A write takes 6.1 ms (measured), but the chip acknowledges its address again after 0.2 ms.** Do not poll with the address: always wait
  10 ms, also after an error, before switching the supply off.
- **Writing byte 0 of block 0 sets the I2C address.** A write that lost its supply halfway left the chip at address 0, where it takes writes
  but answers no reads. It was repaired with one write to address 0: block 0 as it was, with 0xAA (0x55 << 1) as first byte. Better: never
  write block 0.
- The I2C lines have pull-ups. Hold them low when the supply is off, or they keep feeding the chip.

### Two traps with the display
- **Reset it twice before use.** Some 7.5" panels do not wake with one reset pulse after a longer deep sleep (failed every time after 30 s,
  worked after 3 s). They then ignore everything: the waveform table cannot be read and a refresh never ends. `epdSetup()` calls
  `epdReset()` twice; both kinds of panel work with that.
- **Look at the busy pin, not only for its edge.** `wait_busy_sleep()` arms the wake-up again every 0.5 s and clears it by doing so. A display
  that got ready in that moment was missed and reported as failed after 75 s. So the level is read first, with the pin as a normal input:
  as a wake-up pin it always reads 0.
