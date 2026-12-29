#pragma once
// 512 KB QSPI flash. Code never runs from it: the boot ROM copies the firmware to RAM.
#define FLASH_FW 0x00000        // boot header (32 bytes) + firmware + file system
#define FLASH_FW_SIZE 0x30000
#define FLASH_FW_HDR 0x20
#define FLASH_STAGE 0x30000     // a new firmware is received here, checked, then copied over FLASH_FW
#define FLASH_STAGE_SIZE 0x30000
#define FLASH_IMG 0x60000       // the image on the screen: one of two slots, so a failed transfer leaves the old one intact
#define FLASH_IMG_ALT 0x50000   // (inside the staging area: the image moves to FLASH_IMG before a firmware is received)
#define FLASH_IMG_SIZE 0x10000
#define FLASH_AUX 0x70000       // free: 52 KB
#define FLASH_KV_A 0x7D000      // settings, two copies in turn (store.c)
#define FLASH_KV_B 0x7E000
#define FLASH_OEPL1 0x7F000     // OEPL1 settings with the factory profile and MAC: never written by OEPL2
