# lora-feathers: the journey

A running log of building a LoRa link between two Adafruit Feathers with our
own toolchain set-up and our own radio driver, in the spirit of the Qomu
Scheme Journey doc. Newest part last.

---

## Part one · Sunday 29 November: from empty folder to first packets

**Goal.** Generate, send, receive and decode LoRa traffic between two
different boards, with everything from toolchain to radio registers under
our control, built and flashed from the Pi.

| | Feather 32u4 RFM95 (3078) | Feather M0 RFM95 (3178) |
|---|---|---|
| MCU | ATmega32u4, 8 MHz, 3.3 V | ATSAMD21G18 Cortex-M0+, 48 MHz |
| Memory | 32 KB flash (28 KB usable), 2.5 KB RAM | 256 KB flash, 32 KB RAM |
| Radio | RFM95 = Semtech SX1276 on SPI | same |
| Radio pins CS / RST / DIO0 | 8 / 4 / 7 | 8 / 4 / 3 |
| Bootloader | Caterina, `239a:000c`, avrdude AVR109 | SAM-BA, bossac, app at 0x2000 |

**Plan: Arduino first, then bare-metal.** The Arduino core gives us SPI,
pins and USB serial on day one; the radio driver is ours from the first
line. `lf_radio` is plain C over a seven-function hardware layer (`lf_hal`),
so replacing Arduino later means writing new `lf_hal` files, not touching
the driver.

### Timeline

| Time | What happened |
|---|---|
| 05:34 | Qomu parked at `qomu_scheme_v0.3`; boards picked; plan agreed. |
| 05:44 | Repo skeleton: pinned toolchain script, `tools/lf`, `lf_radio`, `regcheck`. Repo on GitHub as `vyetchnost/lora-feathers`. |
| 06:02 | `tools/lf ports`: no boards. Cables were fine on the second try. |
| 06:08 | `tools/lf`: *Input/output error*. A knocked USB plug had dropped the Pi's SSD, where the repo lives. |
| 06:14 | Board cores missing: `setup.sh` had never finished. The 32u4's by-id name turned out to be its bootloader's. |
| 06:18 | `adafruit:samd@1.7.18` not in the board index. |
| 06:24 – 06:37 | The M0's bossac download kept failing over IPv6. Fetched by hand over IPv4 into the cache. Toolchain complete. |
| 06:39 | **regcheck: `RegVersion=0x12` on both boards.** SPI, chip select, reset and the radio confirmed. |
| 06:45 | **First LoRa packets**, 32u4 → M0, every CRC good. |

### What broke, and why

**The board index lags GitHub.** Adafruit's latest GitHub release of the
SAMD core was 1.7.18; the board index, which is what `arduino-cli`
installs from, stopped at 1.7.17. *Fix:* pin from
`arduino-cli core search <core> --all`, never from a releases page.
`setup.sh` now prints the available versions when a pin is missing.

**IPv6 with nowhere to go.** The Pi has no IPv6 route at all (`ip -6 route`
is empty), yet `arduino-cli` dialled `downloads.arduino.cc` over IPv6 and
never fell back to IPv4 for that one file. *Fix:* `curl -4` the archive by
hand. It has to go into `.toolchain/downloads/packages/`; the first try in
`tools/` was the wrong cache folder.

**A USB serial name that changes.** The 32u4 enumerates as
`usb-Adafruit_In_Adafruit_Feather-if00` in its bootloader and under another
name running a sketch, and ttyACM numbers follow plug-in order.
*Fix:* `tools/lf` finds boards by name: "M0" for one, "any other Feather"
for the other.

**The SSD dropped off the bus.** Not a project bug, but it looked like one:
`Input/output error` reading a script. The repo lives on a USB SATA SSD
next to a hub full of boards; a knocked plug reset it.

### Measurements

| Check | Result | Reading |
|---|---|---|
| `RegVersion` | `0x12` on both | SX1276 silicon; our SPI and reset code are right |
| Power-on defaults | OpMode `0x09`, Frf `0x6C8000` | FSK standby with the low-frequency bit; 434 MHz until we set 915 |
| Carrier after `lf_radio_lora` | Frf `0xE4C000` | 915 MHz × 2¹⁹ / 32 MHz |
| Time on air, 16 B, SF7 / 125 kHz / CR 4/5 | 51 ms measured | 51.46 ms from Semtech's formula |
| RSSI / SNR, boards a metre apart, 5 dBm | −31 dBm, +9 to +9.5 dB | Strong signal; SF7's SNR tops out around +10 |
| Packet spacing | 2,053 ms | 2 s delay + 51 ms on air + printing |
| Sizes, beacon | 32u4: 7.0 KB flash, 174 B RAM; M0: 28.5 KB | The M0 build carries the core's USB stack and float printing |

### How the driver sets up LoRa (`lf_radio_lora`)

1. SLEEP, then SLEEP with the LoRa bit: the mode can only change in SLEEP.
2. Frf = f × 2¹⁹ / 32 MHz. Writing OpMode without bit 3 selects the
   high-frequency port.
3. Whole 256-byte FIFO for each direction (both base addresses 0), LNA boost on.
4. ModemConfig1/2/3: bandwidth, coding rate, explicit header, spreading
   factor, payload CRC on, AGC on, and LowDataRateOptimize when a symbol
   lasts over 16 ms (SF11 and SF12 at 125 kHz).
5. Preamble 8, sync word `0x12` (private network; LoRaWAN uses `0x34`).
6. PA_BOOST (the only amplifier wired on the RFM95): Pout = 2 + OutputPower
   dBm, 2–17 dBm, over-current trip at 100 mA.

These match RadioHead's defaults, so a stock Adafruit example can talk to us.

---

## Part two · Sunday: a two-way link and host tools (milestone 3)

**Our header.** Four bytes on top of LoRa's own length and CRC:
`dst, src, seq, type`. Types: PING, PONG, DATA. A PONG carries the RSSI and
SNR with which the responder heard the PING, so one exchange measures both
directions. Node ids: 32u4 = 1, M0 = 2.

**`sketches/node`** runs on both boards: always listening, answers PINGs,
prints every packet as `word key=value ...`, and takes commands over USB
serial: `ping <n> <ms> [len]`, `send <text>`, `cfg <sf> <bw> <cr> <dbm>`,
`info`.

**`tools/link.py`** on the Pi drives both boards at once (standard library
only): `watch`, `send`, `ping`, and `sweep`, which steps both boards through
spreading factors and power levels and tabulates loss, round-trip time,
measured versus theoretical time on air, and RSSI/SNR each way. Every line
from both boards goes to `logs/`, with a CSV row per ping.

*Results: to come.*

---

## Next steps

1. **Bare-metal, one layer at a time:** SPI first (SERCOM4 on the M0, the
   SPI peripheral on the 32u4) behind the same `lf_hal`, then pins and
   timing, then USB serial, then startup code and our own linker scripts.
2. Our own flashing: drive the bootloaders' protocols (SAM-BA, AVR109) from
   a Python tool instead of bossac/avrdude.
3. Range and settings: take one board outside and sweep SF and power.
4. Decoding beyond our own packets: listen for other LoRa traffic around
   915 MHz (LoRaWAN uses sync word `0x34`).
