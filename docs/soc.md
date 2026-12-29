# The 88MZ100

Marvell, Cortex-M3 r2p1 (CPUID 412FC231), 802.15.4 radio, AES engine, 160 KB RAM, 512 KB QSPI flash. The CPU cannot run code from flash:
the boot ROM copies the firmware to RAM.

## Memory map (measured, one word per block with bus faults caught)
| range | what |
|---|---|
| 00000000-0001FFFF | boot ROM, 128 KB |
| 00100000-00127FFF | RAM, 160 KB, also at 20100000 |
| 00130000-00130FFF | always-on RAM, 4 KB, also at 20130000 |
| 44000000 | DMA controller (Synopsys DesignWare) |
| 45000000 / 46000000 | AES / CRC |
| 48000000, 4A000000 | peripherals on APB0 and APB1 (4A080000: power management) |
| 4C000000 / 4C010000 | 802.15.4 MAC / RF block |

There is no window where flash can be read as memory.

## Three memories, one trap: 32-bit writes only
The always-on RAM and the code RAM of the RF block (4C014000) take an 8 or 16-bit write without a fault, but the value lands in every byte or
halfword of that word: writing AB to byte 1 gives ABABABAB. So:
- no `memcpy()` to them. newlib-nano's copies bytes. A copy loop has to be `volatile`, or GCC turns it back into `memmove()`;
- no `bool` or `uint8_t` variables that share a word in the `.aon` section, and no packed structs.

Reading them in any size is fine.

## Boot ROM
UART2 (GPIO4 TX, GPIO6 RX), 115200 baud. After a reset the ROM sends `:` within 3 ms. Answer `:` and it says `OK0` and takes commands: read and
write RAM, registers and flash, erase flash, run code. With no answer it starts the firmware after about 3 s.
Without a valid firmware (an interrupted update) it says `#OK0` instead and takes commands at once. It then draws 9 mA until it gets them.

The first 32 bytes of flash are the boot header:

| word | content |
|---|---|
| 0 | 0 |
| 1 | CONFIG_1. The low 7 bits are the calibration of the 32 MHz RC oscillator (used when bit 7 is 0). Written by `setupCLKCalib()`. Keep it |
| 2 | length of the code to load |
| 3 | CONFIG_2. Bits 2:0 of 4 or more: no CRC check. Bits 7:6 = n: 1 << n wrong passwords allowed |
| 4 | password, FFFFFFFF = none |
| 5 | load address (100000) |
| 6 | entry address |
| 7 | 4D52564C, "MRVL" |

What happens at a reset depends on PMU PWR_MODE (4A080000 bits 1:0; from ATC's work on the ROM): 0 clears the always-on RAM and loads the
firmware from flash; 2 jumps to the address stored at 20124000; other values keep the always-on RAM and load from flash.

With an open password the ROM should also switch on SWD (GPIO14 clock, GPIO15 data). Not tried.

## Deep sleep (PM4)
- RAM is lost, the 4 KB always-on RAM stays. A wake-up is a reset that loads the firmware again: about 21 ms from the timer to `main()`
  including the load (measured).
- Timer: the RTC on the 32 kHz RC oscillator. A 32-bit counter; the OEPL2 firmware sleeps at most 24 hours at a time and then goes on.
- Pins: GPIO5 (RF wake-up receiver, not used) and GPIO7 (NFC field) can wake the chip.
- What woke it: the external interrupt registers can only be written. Instead read the RTC raw interrupt register as the first thing in
  `main()`: bit 16 is set after a timer wake-up. If it is not, a pin did it, and the counter tells how long the sleep lasted.
  The timer half of this is measured, the pin half is not.
- The ROM shows its `:` after a wake-up from deep sleep as well, but does not wait for a password.

## Reset cause
PMU LAST_RESET (4A080034): bit 0 software reset, bit 1 lock-up, bit 2 watchdog; 0 after power-on or the reset pin. **Reading clears it**,
so read it once.

## Supply voltage: ADC and brown-out detector
Measured with a PPK2 as supply, on power-ons (about 5 ohm of wires and PPK2 in between, the same at every voltage).
- **Use the internal 1.2 V reference** (`ADC_VREF_INTERNAL`, channel `ADC_VBATS` = a third of the supply, full scale 3.6 V): right within a few
  10 mV from 1.8 to 3.3 V, and it does not care about the radio.
- `ADC_VREF_VCAU`, the 1.8 V analog supply that the original code used, moves with the radio: up to 0.17 V too much before the radio's first use and
  while it is on, right after `radioShutdown()`.
- The brown-out detector (PMU PMIP_BRN, 4A080084) has eight levels, BRNTRIG_CTRL 0 to 7; BRNDET_OUT says whether the supply is below. A
  higher number trips earlier: 7 between 2.22 and 2.18 V, 6 at about 2.09, 5 between 2.02 and 1.98, 4 between 1.92 and 1.88,
  3 between 1.83 and 1.75. 0 to 2 did not trip. Not used by the firmware.
- Below about 1.75 V the chip hangs on the wake-up from deep sleep, before any of our code runs. See `oepl2.md`.

## Flash bus speed
After a boot from flash the ROM leaves the QSPI clock at its fastest (CONF 1); long reads then go wrong. `setupCLKCalib()` sets it to half (CONF 2), so
call it before anything reads the flash.

## Watchdog
DesignWare. The time is 2^(16+n) cycles; at 64 MHz the firmware's 2^27 is **2.1 s** (measured). It does not run in deep sleep. The OEPL2
firmware starts it as the first thing in `main()`. Anything that can take longer than two seconds has to call `WDT_RestartCounter()`.

## AES engine (45000000)
AES-128. Checked against software AES with 90 length combinations and 14 CCM vectors; no tampered message was accepted.
- Data goes in and out in plain byte order. **The key goes to KEY4..KEY7 with the words reversed**: KEY7 holds key bytes 0-3.
- CTR: IV words reversed (IV3 = bytes 0-3).
- CCM with a 13-byte nonce: IV0.. = `nonce | 02 | 00 00`, *not* reversed. Header and message are one byte stream, zero-padded at the end only.
- MIC: OV0-3 with the words reversed. MIC_LEN 1/2/3 = 4/8/16 bytes.
- Decrypting: feed ciphertext and MIC. A bad MIC shows as 4 in STATUS bits 13:11.
- 82 bytes of CCM take 77 us.

`tag_fw/oepl2/crypto.c` is a small driver for this.

## Radio
Driver: `tag_fw/zigbee.c`. Start takes 0.5 ms with a stored calibration, 29 ms without one.
- The RF block has its own 8051. The boot ROM holds its program at 1000 (length at 0FFC); the driver copies and patches it. It does the
  calibration (inferred).
- **Frames with a wrong checksum are delivered too.** Check the CRC-16 yourself, or rely on a MIC and a length check.
- `radioShutdown()` clears 4C000000, 4C010000 and 4C010004. The next `RF_init()` then hangs until the watchdog bites. Save and restore them
  (`net.c`).

## Flash
4 KB sectors, 256-byte pages. The SDK driver works on the RC oscillator. `FLASH_GetUniqueID()` gives a 64-bit serial number; the OEPL2
firmware makes a temporary MAC from it when a tag has none.
