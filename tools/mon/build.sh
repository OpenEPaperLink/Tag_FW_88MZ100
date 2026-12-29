#!/bin/sh -e
cd "$(dirname "$0")"; G=${ARMGCC:-${ARMGCC:-}}arm-none-eabi-
${G}gcc -mcpu=cortex-m3 -mthumb -Os -Wall -Wno-pointer-to-int-cast -ffreestanding -nostdlib -T mon.ld mon.c -o mon.elf
${G}objcopy -O binary mon.elf mon.bin; ${G}size mon.elf
S=../../tag_fw/mz100
${G}gcc -mcpu=cortex-m3 -mthumb -O1 -w -fdata-sections -ffunction-sections -Wl,--gc-sections -ffreestanding -nostartfiles --specs=nano.specs -I$S -T flash.ld -Wl,-e,table flash.c $S/mz100_flash.c $S/mz100_qspi.c $S/mz100_driver.c -o flash.elf
${G}objcopy -O binary flash.elf flash.bin; ${G}size flash.elf
