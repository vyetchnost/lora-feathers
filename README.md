# lora-feathers

A LoRa link between two Adafruit Feathers, with our own toolchain set-up,
our own SX1276 driver, and (eventually) no Arduino underneath.

| Board | MCU | Radio pins (CS / RST / DIO0) | Flashing |
|---|---|---|---|
| [Feather 32u4 RFM95](https://www.adafruit.com/product/3078) (`32u4/`) | ATmega32u4, 8 MHz, 32 KB flash, 2.5 KB RAM | 8 / 4 / 7 | Caterina bootloader (avrdude, AVR109) |
| [Feather M0 RFM95](https://www.adafruit.com/product/3178) (`m0/`) | ATSAMD21G18, 48 MHz, 256 KB flash, 32 KB RAM | 8 / 4 / 3 | SAM-BA bootloader (bossac) |

Both radios are RFM95 modules (Semtech SX1276), run at 915 MHz (US 902–928 MHz ISM band).
Antennas must be fitted before anything transmits.

## Layout

```
32u4/board.env, m0/board.env   board settings: FQBN and radio pins
lib/lf_radio/                  our SX1276 driver: plain C core + hardware layer (lf_hal)
sketches/<name>/               programs; each builds for either board
tools/setup.sh                 installs the pinned toolchain into .toolchain/
tools/lf                       build / flash / monitor
```

## Toolchain

Everything lives in `.toolchain/` inside the repo (git-ignored): arduino-cli,
its board cores, and the compilers and flash tools they bring
(avr-gcc + avrdude, arm-none-eabi-gcc + bossac). Versions are pinned at the
top of `tools/setup.sh`; `.toolchain/versions.txt` records what was installed.
Same script on the Pi (where the boards are plugged in) and on the Mac.

```
tools/setup.sh                       # once
tools/lf ports                       # which board is on which port
tools/lf flash regcheck m0           # port found by USB name; or add /dev/ttyACMn
tools/lf flash regcheck 32u4
tools/lf monitor m0                  # Ctrl-C to quit
```

`flash` opens the port at 1200 baud to drop the board into its bootloader,
then uploads. If a board stops answering on USB, double-tap its reset
button: the bootloader starts and waits (the M0's red LED pulses).

## Two-way link (milestone 3)

```
tools/lf flash node m0 && tools/lf flash node 32u4
tools/link.py ping -n 20                 # M0 pings the 32u4, summary + logs/
tools/link.py ping --from 32u4 -n 20
tools/link.py sweep --sf 7,9,11 --dbm 2,5,10 -n 10
tools/link.py send m0 "hello"
tools/link.py watch                      # everything both boards print
```

Range tests with one board away: leave `node` on the 32u4, power it from any
USB charger elsewhere, and keep the M0 on the Pi. `ping` and `sweep` then run
against the far board over the air; `sweep` changes its settings with `rcfg`,
and after 20 s without hearing each other, both boards off the defaults
fall back to the strongest setting, SF12 at 17 dBm, so a failed step never
strands the far board (the tool then returns both to the defaults).

`walk` logs the settings and both radios' noise floor (`nf`, dBm) with
every ping; the handheld shows its own noise floor as `nf` on its screen.

## The handheld (M0 + OLED wing + LC709203F)

```
tools/lf flash handheld m0               # then unplug it: it runs on its LiPo
tools/lf flash node 32u4                 # the base station, stays on the Pi
tools/link.py walk                       # log the walk as the base hears it
```

## Bare metal (no Arduino)

Both boards run the same link on our own startup code, clocks, SPI, radio
driver and USB serial port. Only the vendor bootloaders stay.

```
make -C m0 APP=node flash                # node with USB serial; APP=responder: radio only
make -C 32u4 APP=node flash
make -C m0 APP=handheld flash            # the handheld, also Arduino-free
tools/link.py ping -n 20                 # same host tools as the Arduino builds
tools/link.py sweep --sf 7,9,11 --dbm 2,10 -n 5
```

`flash` uses our own flasher, `tools/flash.py`, which talks to the
bootloaders directly (SAM-BA on the M0, AVR109 on the 32u4) instead of
bossac and avrdude; `make flash-bossac` / `flash-avrdude` are the old way.
`tools/flash.py m0 --info` identifies a board without writing anything.
It uses the 1200-baud reset, so no buttons are needed while a `node`
build is running. After a `responder` build (no USB), press reset once
(32u4) or double-tap it (M0) and flash straight away.

## Walks without the Pi

The bare handheld logs every ping to its own flash: both ends' signal and
SNR, both noise floors, both batteries (the base reads its LiPo through the
Feather 32u4's divider on D9), settings and markers. The base can be
anywhere on a battery. Back home, with the handheld on USB:

```
tools/link.py dump            # logs/<time>-dump.csv, one row per ping
tools/link.py dump --clear    # the same, then empty the log
```

The log is a ring of about 8000 pings (2.3 h at SF7, 9 h at SF12): when it
wraps, the oldest go first, so it always holds the latest walk. The
screen's bottom line shows the count ("log rolling" once it has wrapped).
Reflashing the M0 empties the log, so download first.

## Scanner (listen only)

`make -C m0 APP=scan flash` turns the handheld into a 915 MHz listener; it
never transmits. Button A steps through the views:

| view | what it does |
|---|---|
| SPECTRUM | RSSI across 902.2-927.6 MHz, 200 kHz a column, with falling peaks (B clears) |
| OURS | our own link: 915.0 MHz, SF7, 125 kHz, sync 0x12 |
| MESH LF / LT / MF | Meshtastic LongFast 906.875 / Long Turbo 908.750 / MediumFast 913.125 MHz; sender, destination, hops; on the default channel (published key) also decrypted: text, node names, telemetry, message kind (positions without coordinates) |
| LW UP | LoRaWAN US915 sub-band 2 uplinks, hunted with channel activity detection over 8 channels x SF7-10; type, device address, frame counter |
| LW DOWN | LoRaWAN downlinks from gateways: 923.3-927.5 MHz, 500 kHz, SF7-12, inverted chirps, hunted the same way |

In the listening views B clears the list and C pauses. Every packet also
goes out over USB as a `pkt ...` line with the raw bytes in hex
(`tools/lf monitor m0`). `make -C m0 APP=handheld flash` puts the handheld
back (and empties its walk log).

## Docs

`docs/journey.md`: how it went, what broke, measurements.

## Milestones

1. **regcheck**: reset the radio and read `RegVersion` (expect `0x12`), no transmitting.
2. First packet: board A sends, board B receives at 915 MHz; print RSSI, SNR, CRC.
3. Host tools on the Pi: scripted ping-pong, logs, decoding.
4. Replace the Arduino layers one at a time, ending bare-metal. **Done** for the link; the handheld is next.
