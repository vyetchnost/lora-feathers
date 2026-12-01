# Bare-metal builds for the Feather 32u4, no Arduino core: avr-libc's C
# start-up, our board code and register-level drivers, compiled with the
# pinned avr-gcc that tools/setup.sh installed.
#
#   make -C 32u4                     build build/responder.hex
#   make -C 32u4 APP=node flash       the bare-metal node, with our USB serial
#   make -C 32u4 APP=responder flash  upload with avrdude (AVR109 bootloader)
#
# The Caterina bootloader runs for about 8 s after a reset. While an Arduino
# sketch is on the board, `make flash` triggers that reset with a 1200-baud
# open; after a bare-metal build (no USB yet) press reset yourself and run
# `make flash` straight away.

APP   ?= responder
ROOT  := $(abspath ..)
TC    := $(ROOT)/.toolchain/data/packages
BIN   := $(lastword $(sort $(wildcard $(TC)/arduino/tools/avr-gcc/*/bin)))
AVRDUDE_DIR := $(lastword $(sort $(wildcard $(TC)/arduino/tools/avrdude/*)))
ifeq ($(BIN),)
$(error avr-gcc not found under .toolchain: run tools/setup.sh)
endif
CC      := $(BIN)/avr-gcc
OBJCOPY := $(BIN)/avr-objcopy
SIZE    := $(BIN)/avr-size
AVRDUDE := $(AVRDUDE_DIR)/bin/avrdude -C $(AVRDUDE_DIR)/etc/avrdude.conf

LIB   := $(ROOT)/lib/lf_radio/src
SRCS  := board.c usb_avr.c $(ROOT)/bare/usb_desc.c \
         $(LIB)/lf_radio.c $(LIB)/lf_hal_avr.c $(ROOT)/bare/$(APP).c
CFLAGS := -mmcu=atmega32u4 -DF_CPU=8000000UL -Os -g -std=gnu99 -Wall -Wextra \
          -ffunction-sections -fdata-sections -I$(LIB) -I$(ROOT)/bare
LDFLAGS := -mmcu=atmega32u4 -Wl,--gc-sections -Wl,-Map=build/$(APP).map

# Caterina's USB name (239a:000c), as seen on the Pi in part one; a running
# sketch shows up under a different name, so waiting for this one means the
# bootloader is listening.
BOOT_NAME := Adafruit_In_Adafruit_Feather
# a Feather that isn't the M0: the 32u4, under its sketch or bootloader name
find_port = $(shell ls /dev/serial/by-id/ 2>/dev/null | grep -i feather | grep -v M0 | head -1)

all: build/$(APP).hex

build/$(APP).elf: $(SRCS) $(wildcard $(LIB)/*.h) $(ROOT)/bare/board.h $(ROOT)/bare/usb_cdc.h
	@mkdir -p build
	$(CC) $(CFLAGS) $(SRCS) $(LDFLAGS) -o $@
	$(SIZE) $@

build/$(APP).hex: build/$(APP).elf
	$(OBJCOPY) -O ihex -R .eeprom $< $@

# our own flasher (tools/flash.py, AVR109); flash-avrdude is the old way
flash: build/$(APP).hex
	python3 $(ROOT)/tools/flash.py 32u4 $<

flash-avrdude: build/$(APP).hex
	@P="$(find_port)"; if [ -n "$$P" ]; then \
	    echo "== 1200-baud reset on $$P"; stty -F /dev/serial/by-id/$$P 1200 2>/dev/null || true; fi
	@echo "== waiting for the bootloader (press reset now if nothing happens)"; \
	 for i in $$(seq 1 60); do \
	    B=$$(ls /dev/serial/by-id/ 2>/dev/null | grep "$(BOOT_NAME)" | head -1); \
	    if [ -n "$$B" ]; then break; fi; sleep 0.25; done; \
	 test -n "$$B" || { echo "no 32u4 bootloader port"; exit 1; }; \
	 D=$$(readlink -f /dev/serial/by-id/$$B); echo "== avrdude on $$D"; \
	 $(AVRDUDE) -p atmega32u4 -c avr109 -P $$D -b 57600 -D -U flash:w:$<:i

clean:
	rm -rf build

.PHONY: all flash flash-avrdude clean
