# The SDK in `tag_fw/mz100`

Marvell's peripheral drivers (`mz100_*.c`, with register layouts in `*_reg.h`), recovered and extended for these tags, plus a few helpers.

| file | for | used by OEPL2 |
|---|---|---|
| `mz100_clock` | oscillators, dividers, clock gates | yes |
| `mz100_pmu` | power modes, wake-up pins, reset cause | yes |
| `mz100_sleep`, `mz100_aon_ram` | deep sleep; copy of the `.aonshadow` variables in always-on RAM, with a checksum | yes |
| `mz100_rtc` | 32 kHz counter, two channels, wake-up | yes |
| `mz100_gpt`, `timer` | 32 MHz timers. `timerGet()` is the time since start, `timerDelay()` waits | yes |
| `mz100_wdt` | watchdog | yes |
| `mz100_gpio`, `mz100_pinmux`, `gpio` | pins; `gpio` has the pin states for boot and sleep and the sleep during a display refresh | yes |
| `mz100_qspi`, `mz100_flash` | flash | yes |
| `mz100_ssp` | SPI, to the display | yes |
| `mz100_uart`, `printf` | serial log | yes |
| `mz100_adc` | ADC, temperature sensor, supply voltage | yes |
| `mz100_aes` | AES engine | no: `oepl2/crypto.c` talks to the registers |
| `nfc` | the older NFC code | no: `oepl2/i2c.c` and `nfc2.cpp` |
| `mz100_driver` | interrupt callbacks | yes |
| `util` | `delay()`, battery, temperature, flash helpers, `radioShutdown()` | partly |

There is no driver for the DMA controller; the peripherals' `*_DmaCmd()` functions only set the request bits.

## Memory layout (`mz100.ld`)
Code 90 KB at 100000, data after it at 20100000 + 90 KB, the last 2 KB for `.aonshadow` (copied to always-on RAM before sleep), `.aon` directly
in always-on RAM.

## Traps
- `delay(n)` is not in milliseconds; it is a counted loop. Use `timerDelay(TIMER_TICKS_PER_MSEC * ms)`.
- `sleep_with_with_wakeup(ms)` turns the RTC off, sets its limit and starts it again. It returns if an interrupt is pending.
- `PMU_GetLastResetCause()` clears the register.
- `main.h` sets the pins. `EPD_*` names are for the display.
- The code was written for `--specs=nano.specs`-free builds. With newlib-nano, anything that copies to always-on RAM or RF RAM needs its own
  32-bit loop, see [soc.md](soc.md).
- GCC 14: build with `--specs=nano.specs -fno-exceptions -fno-rtti`, or the code region overflows by 60 KB.
- The loader, the flasher and the update code find the file system by its marker, four parts of which must never appear as one string in the
  code: see `otaCheck()`.
