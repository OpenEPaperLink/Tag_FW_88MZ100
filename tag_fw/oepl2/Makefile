# OEPL2 firmware for the 88MZ100. make ARMGCC=/path/to/bin/ [MAIN=test_crypto]
ARMGCC ?= /usr/bin/
P := $(ARMGCC)arm-none-eabi-
MAIN ?= main2
CPU := -mcpu=cortex-m3 -mthumb --specs=nano.specs
# panel: 75BWR (default), 75BW, 42BWR, 42BW
PANEL ?= 75BWR
# rows are drawn top to bottom: no need to keep unpacked data
B := build/$(MAIN)$(if $(filter-out 75BWR,$(PANEL)),-$(PANEL))$(if $(LOG),-log)
# SCREEN_CTRL: 0 UC8159, 1 UC8176. Only 75BWR has been tried on a tag
SCREEN_75BWR := -DBUILD_NAME='"M2_88MZ_75_BWR"' -DSCREEN_W=640 -DSCREEN_H=384 -DSCREEN_BPP=2 -DSCREEN_CTRL=0 -DSCREEN_TYPE=0x05 -DOUT_CACHE_SIZE=512
SCREEN_75BW := -DBUILD_NAME='"M2_88MZ_75_BW"' -DSCREEN_W=640 -DSCREEN_H=384 -DSCREEN_BPP=1 -DSCREEN_CTRL=0 -DSCREEN_TYPE=0x26 -DOUT_CACHE_SIZE=512
SCREEN_42BWR := -DBUILD_NAME='"M2_88MZ_42_BWR"' -DSCREEN_W=400 -DSCREEN_H=300 -DSCREEN_BPP=2 -DSCREEN_CTRL=1 -DSCREEN_TYPE=0x12 -DOUT_CACHE_SIZE=512
SCREEN_42BW := -DBUILD_NAME='"M2_88MZ_42_BW"' -DSCREEN_W=400 -DSCREEN_H=300 -DSCREEN_BPP=1 -DSCREEN_CTRL=1 -DSCREEN_TYPE=0x12 -DOUT_CACHE_SIZE=512
# release builds have no UART log (quiet.h); make LOG=1 for a debug build with it
QUIET := $(if $(LOG),,-DQUIET -include $(CURDIR)/quiet.h)
OPT := $(QUIET) -DPRINTF_DISABLE_SUPPORT_FLOAT -DPRINTF_DISABLE_SUPPORT_EXPONENTIAL -O2 -g -ffunction-sections -fdata-sections -fno-strict-aliasing -MMD -MP $(SCREEN_$(PANEL)) $(EXTRA)
CFLAGS := $(CPU) $(OPT) -std=gnu99 -Wall -Wno-format -Wno-array-bounds
CXXFLAGS := $(CPU) $(OPT) -std=gnu++17 -fno-exceptions -fno-rtti -Wall -Wno-format -Wno-array-bounds
MZ := core_cm3 mz100_ssp mz100_wdt mz100_gpio mz100_driver mz100_adc mz100_flash mz100_clock mz100_rtc mz100_pinmux mz100_pmu mz100_qspi mz100_gpt mz100_uart printf timer util gpio
ifeq ($(MAIN),main2)
MODULES := store net image ident ota ui2 i2c nfc2
MZ += mz100_sleep mz100_aon_ram
LIBS := drawing compression epd_interface uc8159-var-m2 uc8176-var-m2 oepl_fs settings
UZ := adler32 crc32 defl_static genlz77 tinfgzip tinflate tinfzlib
endif
ifeq ($(MAIN),test_epdrom)
LIBS := epd_interface uc8159-var-m2 uc8176-var-m2 drawing compression oepl_fs settings
UZ := adler32 crc32 defl_static genlz77 tinfgzip tinflate tinfzlib
endif
OBJ := $(MZ:%=$(B)/mz100/%.o) $(B)/zigbee.o $(B)/startup.o $(patsubst %,$(B)/oepl2/%.o,board crypto kdf $(MODULES) $(MAIN)) \
	$(LIBS:%=$(B)/lib/%.o) $(UZ:%=$(B)/uz/%.o) $(if $(LIBS),$(B)/qrcode.o)
all: $(B).bin
$(B).axf: $(OBJ) ../mz100/mz100.ld
	$(P)g++ $(CPU) -T ../mz100/mz100.ld --specs=nosys.specs -Wl,--gc-sections,-Map=$(B).map $(OBJ) -lc -lnosys -o $@
	$(P)size $@
$(B).bin: $(B).axf
	$(P)objcopy -O binary $< $@
$(B)/startup.o: ../startup.S
	@mkdir -p $(@D); $(P)gcc $(CPU) -g -c $< -o $@
$(B)/oepl2/%.o: %.c
	@mkdir -p $(@D); $(P)gcc $(CFLAGS) -c $< -o $@
$(B)/oepl2/%.o: %.cpp
	@mkdir -p $(@D); $(P)g++ $(CXXFLAGS) -c $< -o $@
$(B)/lib/%.o: ../%.cpp
	@mkdir -p $(@D); $(P)g++ $(CXXFLAGS) -c $< -o $@
$(B)/uz/%.o: ../../common/uzlib/src/%.c
	@mkdir -p $(@D); $(P)gcc $(CFLAGS) -c $< -o $@
$(B)/qrcode.o: ../../common/QRCode/src/qrcode.c
	@mkdir -p $(@D); $(P)gcc $(CFLAGS) -Wno-unknown-pragmas -c $< -o $@
$(B)/%.o: ../%.c
	@mkdir -p $(@D); $(P)gcc $(CFLAGS) -c $< -o $@
# what goes to flash or out as an update: code, then the file system with fonts and pictures
FS ?= ../build/fs.img
firmware: $(B).bin
	cat $(B).bin $(FS) > $(B)-fw.bin
clean:
	rm -rf build
-include $(OBJ:.o=.d)
