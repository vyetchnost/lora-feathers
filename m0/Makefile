# Bare-metal builds for the Feather M0, no Arduino core: our startup, clock
# set-up, linker script and register-level drivers, compiled with the same
# pinned arm-none-eabi-gcc that tools/setup.sh installed.
#
#   make -C m0                     build build/responder.bin
#   make -C m0 APP=node flash       the bare-metal node, with our USB serial
#   make -C m0 APP=handheld flash   the handheld (OLED wing + fuel gauge)
#   make -C m0 APP=responder flash  upload with tools/flash.py (1200-baud reset first)
#   make -C m0 flash-bossac         the same with bossac
#
# Once a bare-metal build is on the board it has no USB serial port, so
# there's nothing to send the 1200-baud reset to: double-tap the reset
# button (red LED pulses), then `make flash` within the bootloader's wait.

APP   ?= responder
ROOT  := $(abspath ..)
TC    := $(ROOT)/.toolchain/data/packages
GCC   := $(lastword $(sort $(wildcard $(TC)/*/tools/arm-none-eabi-gcc/*/bin)))
BOSSAC := $(lastword $(sort $(wildcard $(TC)/adafruit/tools/bossac/*/bossac)))
ifeq ($(GCC),)
$(error arm-none-eabi-gcc not found under .toolchain: run tools/setup.sh)
endif
CC    := $(GCC)/arm-none-eabi-gcc
OBJCOPY := $(GCC)/arm-none-eabi-objcopy
SIZE  := $(GCC)/arm-none-eabi-size
PORT  ?= $(shell ls /dev/serial/by-id/ 2>/dev/null | grep M0 | head -1 | sed 's|^|/dev/serial/by-id/|')

LIB   := $(ROOT)/lib/lf_radio/src
SRCS  := startup.c board.c usb_samd21.c $(ROOT)/bare/usb_desc.c \
         $(LIB)/lf_radio.c $(LIB)/lf_hal_samd21.c $(ROOT)/bare/$(APP).c
# the handheld's I2C, OLED and fuel gauge drivers (unused code is dropped
# by --gc-sections in the other apps)
SRCS  += $(LIB)/lf_hal_i2c_samd21.c $(LIB)/sh1107.c $(LIB)/lc709203f.c flashlog.c $(ROOT)/bare/meshtastic.c
CFLAGS := -mcpu=cortex-m0plus -mthumb -Os -g -std=gnu99 -Wall -Wextra \
          -ffunction-sections -fdata-sections -I$(LIB) -I$(ROOT)/bare
LDFLAGS := -nostartfiles -T samd21.ld -Wl,--gc-sections -Wl,-Map=build/$(APP).map \
           --specs=nano.specs --specs=nosys.specs -lgcc

all: build/$(APP).bin

build/$(APP).elf: $(SRCS) samd21.ld $(wildcard $(LIB)/*.h) $(ROOT)/bare/board.h $(ROOT)/bare/usb_cdc.h $(ROOT)/bare/flashlog.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(SRCS) $(LDFLAGS) -o $@
	$(SIZE) $@

build/$(APP).bin: build/$(APP).elf
	$(OBJCOPY) -O binary $< $@

# our own flasher (tools/flash.py, SAM-BA); flash-bossac is the old way
flash: build/$(APP).bin
	python3 $(ROOT)/tools/flash.py m0 $<

flash-bossac: build/$(APP).bin
	@test -n "$(BOSSAC)" || { echo "bossac not found: run tools/setup.sh"; exit 1; }
	@if [ -n "$(PORT)" ] && [ -e "$(PORT)" ]; then \
	    echo "== 1200-baud reset on $(PORT)"; stty -F $(PORT) 1200 2>/dev/null || true; sleep 2; fi
	@P=$$(ls /dev/serial/by-id/ 2>/dev/null | grep M0 | head -1); \
	 test -n "$$P" || { echo "no M0 bootloader port: double-tap reset and run make flash again"; exit 1; }; \
	 D=$$(basename $$(readlink -f /dev/serial/by-id/$$P)); echo "== bossac on $$D"; \
	 $(BOSSAC) -i -d --port=$$D -U -i --offset=0x2000 -w -v $< -R

clean:
	rm -rf build

.PHONY: all flash flash-bossac clean
