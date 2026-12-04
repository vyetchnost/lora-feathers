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

### Results (09:34–09:40, boards about a metre apart on the desk)

**Delivery: 140 of 140.** Two 20-ping runs (one from each board) and a
nine-step sweep of 10 pings each: no lost packets and no bad CRCs.

| SF | dBm | Time on air, measured | Theory (Semtech) | RTT | RSSI M0→32u4 | SNR | RSSI 32u4→M0 | SNR |
|---|---|---|---|---|---|---|---|---|
| 7 | 2 | 52 ms | 51.5 | 93 ms | −32 | 9.4 | −29 | 9.4 |
| 7 | 5 | 52 | 51.5 | 93 | −30 | 9.6 | −26 | 9.5 |
| 7 | 10 | 52 | 51.5 | 93 | −26 | 9.4 | −22 | 9.4 |
| 9 | 2 | 165 | 164.9 | 299 | −30 | 13.4 | −23 | 12.7 |
| 9 | 5 | 165 | 164.9 | 299 | −28 | 12.9 | −21 | 9.7 |
| 9 | 10 | 165 | 164.9 | 299 | −23 | 9.8 | −18 | 11.7 |
| 11 | 2 | 660 | 659.5 | 1186 | −30 | 14.8 | −23 | 13.3 |
| 11 | 5 | 660 | 659.5 | 1186 | −28 | 12.3 | −21 | 10.5 |
| 11 | 10 | 660 | 659.5 | 1186 | −24 | 11.3 | −18 | 10.8 |

16-byte PINGs, 7-byte PONGs, 125 kHz, CR 4/5, M0 pinging. Time on air is
the pinging board's wait from TX to TxDone; the round trip runs from the
start of the PING to the PONG's RxDone, on the same board's clock.

**Time on air matches the formula to the millisecond at every SF.** That
includes SF11, where the formula only fits with LowDataRateOptimize on
(a symbol lasts 16.4 ms there), so the driver sets it correctly.

**Round trip = PING + PONG on air + 3.7 ms + 1.7 symbols.** PING plus PONG
on air is 87.6, 288.8 and 1155.1 ms at SF7, 9 and 11. What's left over
(5.4, 10.2 and 30.9 ms) fits a fixed 3.7 ms (printing the received
line, switching modes, SPI at 1 MHz) plus about 1.7 symbol times, which
grows with SF. That second part is the radio: RxDone arrives a little
after the last symbol, and the responder's transmitter needs time to start.
Printing before answering is a cheap thing to move later.

**Too close to judge power.** Going from 2 to 10 dBm (8 dB more) raised
RSSI by only 5–6 dB, and SNR doesn't improve with power at all: the
receivers sit near −20 to −30 dBm, close to the top of their range, and
SNR readings stop meaning much above about +10 dB. The higher SNR at SF9
and SF11 is the spreading gain showing in the reading. Real power and SF
comparisons need distance: across the house, or outside.

**One direction is consistently stronger.** 32u4→M0 reads 5–7 dB higher
than M0→32u4 at every setting. The path is the same both ways, so that is
the two boards differing: transmit power, receiver gain, or antenna. A
swap test (exchanging antennas, or rotating the boards) would tell which.

The first PING after each settings change often reads several dB weaker
(the −36 and −38 minimums), as if the receiver's gain control was still
settling.


---

### Taking one board away

To measure across the house, the 32u4 has to work on a USB charger with no
host, and its settings still have to follow the sweep. `node` already
runs without a host: it waits 3 s for one, and the core drops output when
no port is open. Two additions:

- **CFG over the air.** `rcfg <sf> <bw> <cr> <dbm>` on the M0 sends a CFG
  packet; the 32u4 answers CFG_ACK with the old settings, then switches,
  and so does the M0. Three tries before giving up.
- **A way back.** A board on non-default settings that hears nothing for
  20 s returns to the defaults. Both boards do this, so after a failed
  change (or an ACK lost on the way back) they meet again on SF7.

`link.py` now works with whichever boards are on USB: with only the M0,
`sweep` uses `rcfg`, waits out the 20 s after a failed step and skips it.
The 32u4 also answers a PING before printing it now, which takes the fixed
part of the round trip down.

### Two rooms away (10:01, 32u4 on a wall plug)

A power bank was the first try. It switched itself off within a minute:
an idle Feather listening on the radio draws too little current to keep
many banks awake. The first ten pings before it cut out read −77 dBm.

| SF | dBm | RTT | RSSI M0→32u4 | SNR | RSSI 32u4→M0 | SNR |
|---|---|---|---|---|---|---|
| 7 | 2 | 91 ms | −78 | 9.4 | −82 | 9.3 |
| 7 | 10 | 91 | −70 | 9.5 | −74 | 9.1 |
| 7 | 17 | 91 | −66 | 9.4 | −69 | 9.2 |
| 9 | 2 | 297 | −80 | 12.7 | −86 | 11.7 |
| 9 | 10 | 297 | −72 | 11.2 | −78 | 11.5 |
| 9 | 17 | 297 | −68 | 10.9 | −74 | 11.6 |
| 11 | 2 | 1183 | −81 | 13.8 | −87 | 10.8 |
| 11 | 10 | 1183 | −74 | 13.0 | −80 | 12.3 |
| 11 | 17 | 1183 | −69 | 11.8 | −74 | 12.6 |

90 of 90 plus a 20-ping run at the defaults (−79 / −75 dBm): nothing lost.
The sweep ran entirely over the air: every settings change went through
`rcfg` at the first try.

- **About 48 dB of walls and distance.** Same settings, desk versus two
  rooms: −30 → −78 dBm one way, −26 → −82 the other.
- **Now power shows.** 2 → 10 dBm adds exactly 8 dB at the receiver, as it
  should. 10 → 17 dBm adds only 4–5 dB of the 7: the RFM95's amplifier
  gives a little less than its setting near the top.
- **The asymmetry flipped,** so it isn't the boards. On the desk the M0
  heard the 32u4 5–7 dB louder; here it hears it 4–6 dB quieter. A
  difference that changes sign when a board moves comes from the antennas'
  orientation and reflections, not from one radio being weaker.
- **Plenty of margin.** SF7 at 2 dBm still has +9 dB SNR at −82 dBm. The
  datasheet's SF7/125 kHz sensitivity is about −123 dBm, some 40 dB below.
- Answering before printing took 2–3 ms off every round trip
  (93 → 91, 299 → 297, 1186 → 1183 ms).

### The backyard shed (10:12, through the house's outside wall)

| SF | dBm | RTT | RSSI M0→32u4 | SNR | RSSI 32u4→M0 | SNR |
|---|---|---|---|---|---|---|
| 7 | 2 | 91 ms | −92 | 9.2 | −95 | 7.3 |
| 7 | 10 | 91 | −84 | 9.6 | −88 | 8.9 |
| 7 | 17 | 91 | −80 | 9.7 | −83 | 9.2 |
| 9 | 2 | 297 | −94 | 11.5 | −99 | 9.3 |
| 9 | 10 | 297 | −86 | 13.1 | −91 | 9.9 |
| 9 | 17 | 297 | −83 | 10.9 | −87 | 9.7 |
| 11 | 2 | 1183 | −93 | 12.4 | −97 | 10.6 |
| 11 | 10 | 1183 | −86 | 13.9 | −91 | 10.7 |
| 11 | 17 | 1183 | −82 | 11.5 | −86 | 10.8 |

The sweep got 90 of 90. A 50-ping run at the defaults lost one (−92 / −90 dBm).

- **About 14 dB below two rooms,** 62 dB below the desk, and still roughly
  28 dB above SF7's sensitivity at the lowest power. The single lost ping
  was the first loss of the day: 1 of 400 pings (260 with a board away).
- **SNR has started to move,** and on the M0's side first: 7.3 dB at SF7
  and 2 dBm, while the 32u4 reads 9.2 at a similar level. The M0 sits next
  to the Pi, its SSD and a USB hub; a noisier spot raises the floor its
  receiver works against. Worth checking with the M0 on a long USB cable.
- **The asymmetry stays at 3–5 dB** in the 32u4's favour, as at two rooms.

| Where | RSSI at SF7, 5 dBm (or 2 dBm*) | Loss |
|---|---|---|
| Desk, about 1 m | −26 / −30 dBm | 0 / 140 |
| Two rooms | −79 / −75 | 0 / 110 |
| Shed | −92 / −90 (−95 / −92*) | 1 / 140 |

---

## Part three · Sunday: a handheld to walk the link

The M0 gets a 128×64 OLED FeatherWing (SH1107) and an LC709203F fuel gauge
on STEMMA QT, with the LiPo running through the gauge; the 32u4 stays at
the Pi as the base station, running `node`.

**Our own drivers again**, next to `lf_radio` and behind a second hardware
layer, `lf_i2c` (Wire today):

- `sh1107`: the panel is natively 64 columns × 128 rows; we draw landscape
  into a 1 KB framebuffer (native column = 63 − y, row = x) and send it as
  16 pages of 64 bytes. Init sequence from the datasheet, with this
  panel's display offset and multiplex as Adafruit's library sets them.
  Text is a 5×8 font generated from the X11 misc bitmap font.
- `lc709203f`: SMBus words with CRC-8 (polynomial 0x07) over every byte
  including the address bytes. Set up as: operational, pack size 2500 mAh
  (APA 0x32, between the datasheet's 2000 and 3000 mAh values), the
  4.2 V LiPo profile, and 25 °C sent over I2C since there's no thermistor.
  It gauges from voltage alone, so time left is our estimate from how fast
  the percentage falls.

**`sketches/handheld`** pings every second (longer at high SF), shows what
it hears in big digits, what the base hears, success over the last 20,
round trip, and battery %, volts and time left. Buttons: A steps the
spreading factor (7, 9, 11, 12), B the power (2, 10, 17 dBm), both ends
via CFG over the air; C drops a numbered marker. Each PING carries the
handheld's view, so `tools/link.py walk` on the Pi logs the walk from the
base station's side.

### The first walk (11:19–11:39, about a block, 5 dBm throughout)

The handheld worked first time: display the right way up, the fuel gauge
answering (56 % at 3.86 V), PING 46 ms on air as the formula says for
14 bytes, round trip 85 ms. Then a 20-minute walk with the base station
logging (`tools/link.py walk`), all of it at 5 dBm: B never got pressed.

| Stretch | Minutes | Base heard | Weakest RSSI / SNR the base decoded |
|---|---|---|---|
| SF7, walking out | 0 – 9.5 | 562 / 573 (98 %) | −112 dBm / −7.25 dB |
| SF9 | 9.5 – 10.7 | 53 / 74 (72 %) | −120 / −14.75 |
| SF11 | 10.8 – 16.4 | 133 / 147 (90 %) | −122 / −17.75 |
| SF12 | 16.5 – 17.3 | 9 / 12 (75 %) | −125 / −18.75 |
| SF7 again, walking back | 17.3 – 19.8 | 130 / 148 (88 %) | −114 / −9.75 |

Markers: #1 at 8 min (−83 dBm), #2 at 9 min (−99, SNR dropping to +5),
#3 just after switching to SF9 (−99), #4 and #5 on SF11 at −115 dBm and
about −10 dB SNR, #6 at 16 min (−111).

- **Each spreading factor gave out where the datasheet says.** The
  weakest packets decoded sit right at each SF's demodulation floor:
  −7.5 dB for SF7, −12.5 for SF9, −17.5 for SF11, −20 for SF12 (we saw
  −7.25, −14.75, −17.75, −18.75). That's the processing gain of LoRa:
  every step of SF buys about 2.5 dB of SNR below the noise.
- **The reading of "a hard time on SF12"** is that 12 pings in 50 s are too
  few to say much: at SF12 each PING is a second on air and the cycle is
  almost 4 s, so a bad patch costs a large share. The base still decoded
  down to −125 dBm.
- **Button A wraps from SF12 back to SF7.** The last stretch ran at SF7 from
  −109 dBm on the way home, with 12 % lost: the walk's one UX trap.
  *Fixed:* A and B now step up and stop at the top (SF12, 17 dBm); holding
  either for 0.7 s steps back down. Buttons are also watched while waiting
  for a PONG, so a press during a slow SF12 exchange isn't missed.
- Two CRC-bad frames of 62 bytes at SF7 near the end weren't ours (we send
  14): noise decoded as a header, or someone else's LoRa.
- The battery went from 56 % to 54 % in 20 minutes of pinging every second.

### The second walk (13:33–13:52, about 400 yards, over a slight hill)

New firmware: A and B stop at the ends, and holding them steps down. This
time B went to 17 dBm before leaving, then A up to SF11 and later SF12.

| Stretch | Minutes | Base heard | RSSI range / weakest SNR |
|---|---|---|---|
| SF7, 5 → 17 dBm, at the house | 0 – 1.7 | 101 / 101 | −56 … −35 dBm |
| SF11, 17 dBm, walking out | 1.8 – 8.4 | 167 / 174 (96 %) | down to −116 dBm / −15.0 dB |
| SF12, 17 dBm, to ~400 yd and over the rise | 8.5 – 12.0 | 51 / 55 (93 %) | down to −120 dBm / −17.0 dB |
| *nothing heard; both ends fall back to SF7 / 5 dBm* | 12.0 – 14.4 | — | — |
| SF7, 5 dBm, walking back | 14.4 – 14.8 | 10 / 26 (38 %) | −109 … −104 / −9.0 |
| SF11, 17 dBm | 15.0 – 16.4 | 37 / 38 (97 %) | −108 … −92 |
| trying the new buttons, then SF11, 10 dBm home | 16.5 – 19.3 | 72 / 72 | −118 … −59 |

- **The furthest point: ~400 yards over a rise, SF12 at 17 dBm,** decoding
  down to −120 dBm at −17 dB SNR, 3 dB above SF12's −20 dB floor. Past that
  the link went quiet.
- **The fallback did its job on its own.** After 20 s of silence on SF12 /
  17 dBm, the base logged `reverting to default settings`; the handheld did
  the same, and when the walk back brought the signal up to −109 dBm they
  found each other on SF7 again, without a button press.
- **The path loss is mostly terrain.** 17 dBm out and −120 dBm in is 137 dB
  of path loss. Free space at 915 MHz over 365 m accounts for about 83 dB;
  the other ~54 dB is the ground, the rise, houses in the way and antennas
  at hand and desk height. That's why LoRa range figures depend so much
  on antenna height.
- **Power, measured again in the field:** at the same spot, SF11 at 5, 10
  and 17 dBm read −105, −99 and −95 dBm at the base: +6 and +4 dB, about
  10 dB for the full 12 dB of setting, as indoors.
- **The new buttons worked:** holding A stepped SF12 → SF11 and SF11 → SF9,
  holding B stepped 17 → 10 dBm, each confirmed by the base.

---

## Part four · going bare-metal

The plan from part one, one layer at a time, so the boards stay usable
(and flashable over USB) at every step:

1. **The radio's SPI and pins, register-level**, still inside the Arduino
   build. *(this step)*
2. **Our own startup:** vector table, reset handler, clock setup (DFLL48M
   locked to the 32 kHz crystal on the M0), linker scripts that leave the
   bootloaders alone (M0 app at 0x2000; 32u4 below the bootloader at
   0x7000), a timer tick for `millis`, built with plain Makefiles calling
   the same pinned compilers.
3. **Our own USB CDC serial** on both chips. The biggest piece: until it
   exists, a bare-metal build has no serial port, and no 1200-baud reset
   into the bootloader either (double-tap reset to flash).
4. **I2C** for the handheld's display and fuel gauge.
5. **Our own flashing**, talking SAM-BA and AVR109 to the bootloaders.

### Step 1: SPI and pins

`lf_hal_samd21.c` and `lf_hal_avr.c` replace the Arduino `SPI` library,
`pinMode` and `digitalWrite` for the radio. Timing still comes from the
Arduino core. `HAL=arduino tools/lf ...` builds the old way, for comparison.

- **M0:** SERCOM4 as SPI master, MISO PA12 on pad 0, MOSI PB10 on pad 2, SCK
  PB11 on pad 3, all peripheral function D; CS PA06, RST PA08, DIO0 PA09.
  Clock = 48 MHz / (2 × (BAUD + 1)), BAUD 23 for 1 MHz as before. The
  registers are spelled out in our own `samd21_regs.h`, from the datasheet,
  rather than the vendor's CMSIS headers.
- **32u4:** the SPI unit at f/8 with SPI2X (1 MHz from 8 MHz); CS PB4, RST
  PD4, DIO0 PE6. SS (PB0) has to stay an output: as an input, a low level
  on it would drop the SPI unit into slave mode.
- Pin assignments checked against Adafruit's board variants (`feather_m0`
  `variant.cpp`, `feather32u4` `pins_arduino.h`).

**Result (17:41):** 20/20 pings and 90/90 in the sweep; time on air still
within 0.5 ms of the formula at SF7, 9 and 11; round trips 90, 296 and
1182 ms, a millisecond quicker than through the Arduino SPI library (no
transaction bookkeeping). The radio now runs on our register code on both
chips.

The first attempt failed to link: the three new files had never been
committed (`git commit -a` skips untracked files), so the Pi built the new
`lf_hal_arduino.cpp`, which hands SPI to files that weren't there.

### Step 2: our own startup (M0 first)

`m0/` now builds without the Arduino core, with a plain Makefile and the
pinned `arm-none-eabi-gcc`:

- **`samd21.ld`**: flash from 0x2000 (the bootloader keeps its 8 KB),
  32 KB RAM, initialised data copied from flash, stack at the top of RAM.
- **`startup.c`**: the vector table (16 Cortex-M0+ entries and the SAMD21's
  28 interrupts) and a reset handler that copies `.data`, zeroes `.bss`,
  points VTOR at our table and calls `main`.
- **`board.c`**: clocks (the 32.768 kHz crystal on generator 1, DFLL48M
  locked to it at ×1465, generator 0 from the DFLL, one flash wait state),
  SysTick at 1 ms for `lf_hal_millis` and `lf_hal_delay_ms`, the LED on PA17.
  The GCLK block is reset first, which puts generator 0 back on the 8 MHz
  RC oscillator so the DFLL the bootloader left running can be reprogrammed
  safely.
- **`bare/responder.c`**: the first program, portable C over `lf_radio`,
  `lf_hal` and a two-function `board.h`. It does what `node` does when
  nobody types at it: answers PINGs, follows CFG, falls back after 20 s of
  silence. With no USB yet, the 32u4 running `node` tests it:
  `tools/link.py ping --from 32u4`.

**Result (17:56):** first build, first flash, first try. The whole program
is **2,864 bytes** of code (12 data, 8 bss), against 28.5 KB for the Arduino
`node` on the same board. 40/40 pings from the 32u4, 51 ms on air, the LED
flashing for each answer and every 4 s. Reset handler, crystal-locked
48 MHz, SysTick, SERCOM4 SPI and the radio, with no vendor code but the
compiler's libgcc.

### Step 2 on the 32u4

`32u4/` builds the same `bare/responder.c` with the pinned avr-gcc and no
Arduino core. The C runtime start-up (vectors, stack, `.data`/`.bss`) is
avr-libc's, which comes with the compiler. `32u4/board.c` adds:

- **The watchdog, first:** Caterina leaves the program by a watchdog
  reset, and after one the watchdog stays enabled with a short timeout. A
  function in `.init3` clears MCUSR and disables it before `.data` is even
  copied, or the board would reset itself in a loop.
- **Clock and tick:** prescaler off (8 MHz), Timer0 in CTC mode,
  8 MHz / 64 / 125 = 1 kHz, `millis` read with interrupts off (a 32-bit
  value on an 8-bit CPU).
- **USB frozen** (no stack yet) and the LED on PC7.

Flashing goes through avrdude and Caterina's AVR109 protocol; `make flash`
waits for Caterina's own USB name, `Adafruit_In_Adafruit_Feather`.

**Result (18:10):** 20/20 pings from the M0 (back on `node`), 51 ms on air,
the LED flashing per answer and every 4 s. Both chips now run our own
start-up, clock, tick and SPI, with no Arduino underneath.

### Step 3: our own USB serial (M0 first)

`m0/usb_samd21.c` is a CDC-ACM device on the SAMD21's USB controller,
interrupt driven, about 300 lines; `bare/usb_desc.c` holds the descriptors
both chips will share.

- **How the controller works:** packets move by DMA between RAM buffers
  named in an endpoint descriptor table. Bank 0 of an endpoint is OUT, bank
  1 is IN. *Clearing* BK0RDY hands an empty OUT buffer to the hardware;
  *setting* BK1RDY hands it a full IN buffer. EP0 IN uses multi-packet
  mode, so the 67-byte configuration descriptor goes out as 64 + 3 by
  itself.
- **Enumeration:** device, configuration and string descriptors, SET_ADDRESS
  (applied after its status stage), SET_CONFIGURATION, and the CDC class
  requests (line coding, control line state). Anything else stalls, which
  includes the device-qualifier request a full-speed device must refuse.
- **Endpoints:** 1 interrupt IN (notifications, never sent), 2 bulk OUT,
  3 bulk IN, a layout that also suits the 32u4's single-direction endpoints.
- **Flow control:** when the 512-byte receive ring can't take another
  packet, the OUT bank stays full and the controller NAKs the host until the
  program reads, the same trick as Qomu's gateware.
- **The 1200-baud reset:** line coding 1200 followed by DTR low erases the
  application's first flash row (our vector table) and resets; finding no
  valid program, the bootloader stays. That's how Adafruit's core does it on
  the SAMD21. The function runs from RAM, with interrupts off, since the
  table it would jump through is being erased. The first try wrote the
  double-tap magic word to the top of RAM instead, which didn't survive
  the reset.
- **Pad calibration** comes from the factory values in the NVM software
  calibration row, with the datasheet defaults if it's blank.
- **Identity:** Adafruit's VID with the PID their core uses for this board
  (0x239A:0x800B), but our own strings, so the port shows up as
  `/dev/serial/by-id/usb-lora-feathers_Feather_M0_bare_0001-if00`.

`bare/node.c` is `sketches/node` in plain C on top of it, output
line for line the same, so `tools/link.py` works unchanged.

**Result (18:27–18:36):** enumerated on the first flash (`New USB device
found, idVendor=239a, idProduct=800b ... Product: Feather M0 bare`,
`cdc_acm ... ttyACM0`), and `tools/link.py ping` ran 20/20 between the
bare-metal `node` on the M0 and the bare-metal responder on the 32u4:
both ends of the link, and the M0's USB, all our own code. The 1200-baud
reset needed one fix (the erase instead of the magic word); after it,
`make -C m0 APP=node flash` works hands-off again.

### Step 3 on the 32u4

`32u4/usb_avr.c` is the same CDC-ACM device on a very different
controller. Endpoints are FIFOs in the controller's own 832-byte memory,
selected through UENUM and read or written a byte at a time through UEDATX;
status bits in UEINTX clear when written with 0. The selected endpoint is
shared, so the interrupt handler saves and restores UENUM.

- Clocks: the USB pads' regulator on, the PLL from the 8 MHz crystal at
  96 MHz, USB at PLL/2 = 48 MHz.
- Endpoints 0 (control, 64), 1 (interrupt IN, 8), 2 (bulk OUT, 64) and
  3 (bulk IN, 64), configured in ascending order as the DPRAM allocator
  requires.
- SET_ADDRESS by the datasheet's recipe: address in UDADDR, zero-length
  status packet, then ADDEN.
- Flow control: a full receive ring leaves the OUT bank unread and its
  interrupt off, and the host gets NAKs until the program catches up.
- 1200-baud reset: 0x7777 at RAM 0x0800 (and at the top of RAM, for newer
  bootloaders) and a 120 ms watchdog reset, Caterina's convention.

It passed on its first build: the 32u4 enumerated as
`usb-lora-feathers_Feather_32u4_bare_0001-if00`, pings ran clean in both
directions, the SF/power sweep completed, and `make -C 32u4 APP=node flash`
reflashed it hands-off through the 1200-baud reset.

With that, the link runs entirely on our own code on both boards: startup,
clocks, timers, SPI, the radio driver, USB serial and the bootloader reset.
Arduino is out of the picture; only the vendors' bootloaders and the
compilers remain.

### Step 4: the handheld

The handheld's last Arduino layers were Wire (I2C), `digitalRead` for the
buttons and the core's start-up. `lf_hal_i2c_samd21.c` is an I2C master on
SERCOM3 (SDA PA22, SCL PA23, function C) at 100 kHz, polled, with smart
mode off: every received byte is acknowledged with an explicit READ
command and the last gets NACK and STOP. A write without STOP leaves the
bus owned, so the next address write becomes the repeated start the fuel
gauge's register reads need. Every wait has a 5 ms limit.

Like SPI before it, the driver goes in under the Arduino sketch first (the
default on the M0; `HAL=arduino` brings Wire back), then `bare/handheld.c`
runs the same program on our start-up, clocks, USB serial and the buttons
read straight from PORT (pull-ups via PINCFG.PULLEN plus OUT set).


**First try under the Arduino sketch:** the screen worked (it only ever
receives) but the fuel gauge didn't. Its set-up is writes only, so the gauge
was refusing writes the OLED accepted. Two changes brought it back, both
what SMBus asks for: an SDA hold time of 300-600 ns (it was zero, legal for
I2C), and waits of up to 30 ms instead of 5 (SMBus lets a device hold SCL
for 25). The screen now shows which gauge step failed and how, if one does.

**Bare handheld:** passed. Splash, gauge (100.0 %, 4.19 V), every SF and
power step with both buttons, markers in the base's log, and the fallback.

**One leftover:** off USB, the buttons got sluggish. Neither USB driver
notices a pulled cable, so the debug lines filled the send buffer and every
character then waited its 50 ms before being dropped, about 2.5 s per line.
Now one such wait marks output stalled and the rest is dropped at once
until the host takes a packet; configuring the port empties the buffer.

And an old one: B stepped 2/10/17 dBm, but the default (and the fallback)
is 5, so 5 could never be chosen again, and holding B at 5 did nothing.
The steps are now 2/5/10/17.


## Part five: the third walk, from the window

The base went up into a corner window on a 5 m USB cable, and the bare
handheld walked the same route: about 600 yd before contact was lost,
against about 400 with the base on the desk. The walk ran SF7 to about
12:42, SF11 to 12:48, then SF12 until 12:51, with the base still decoding
at -133 dBm, -15.5 dB SNR. (The CSV didn't record settings; they come from
the ping spacing, 1 s, 2.3 s and 3.7 s.)

**Who hears better.** Wherever both boards measured the same signal
strength (both below -95 dBm, within 2 dB), the difference in SNR is the
difference in noise at the two ends:

| walk | base SNR minus handheld SNR |
|---|---|
| yesterday, both walks, base on the desk | about -6 dB: the base was noisier |
| today, base in the window | about +8.5 dB: the handheld is noisier |

Off the desk the base hears about 14 dB more quietly, presumably away from
the Pi and its USB SSD. The handheld is now the weaker listener.

**Why it couldn't reconnect.** When the link dropped, both ends went back
to the defaults, SF7 at 5 dBm, as designed. Walking back, the base heard
the handheld's PINGs at SF7 for four minutes (SNR -2 to -10 dB) and
answered them all, but its PONGs reached the handheld about 8 dB weaker
in SNR terms, below SF7's floor, so the handheld never heard one and
couldn't ask the base for a stronger setting until it was close. The
fallback put both ends on the weakest setting exactly when the link was
weakest.

**The fix:** a board off the defaults that hears nothing for 20 s now goes
to the strongest setting, SF12 at 17 dBm, and stays there. The handheld
does the same and, after 40 s of silence there, takes a 15 s turn on the
defaults in case the base was restarted. You step down again once the
link is back. `tools/link.py` recovers a failed `rcfg` from either state.

**Measuring instead of inferring:** both radios now sample their noise
floor between packets (RegRssiValue when no packet is arriving, averaged
over about 0.3 s). The base prints `nf` and the handheld's `h_nf` with
every PING, the walk CSV logs both plus the settings, and the handheld
shows its own on screen.

**First noise readings** (desk, SF7 at 2 dBm, the base in the window at
about -116 dBm throughout):

| handheld | its noise floor |
|---|---|
| on USB, next to the Pi | -101 to -102 dBm |
| on battery, set down | -115 dBm |
| on battery, held as on a walk | -117 to -118 dBm |

The handheld itself is quiet, display and all: on battery it matches the
base, close to the receiver's own floor (about -117 dBm at 125 kHz). A USB
cable to the Pi adds about 14 dB of noise, the same amount the base gained
by leaving the desk. So the walk's 8.5 dB difference isn't the handheld's
own noise; it must be out on the route (other 915 MHz transmitters near the
street, such as utility meters, would do it). The next walk logs both noise
floors and should say.

### Step 5: our own flasher

`tools/flash.py` replaces bossac and avrdude, standard library only. On
the M0 it drives the SAM-BA monitor in the bootloader: `N#` for binary
replies, `V#` (which must say `[Arduino:XYZ]`), `X` to erase from 0x2000,
`S` to load 4 KB at a time into RAM at 0x20004000, `Y` to copy it to flash,
`Z` for a CRC-16 of what landed, and a write to AIRCR to reset. On the
32u4 it speaks AVR109 to Caterina: `S`, `s`, `b` to identify, `A` and `B`
to write 128-byte pages (Caterina erases each as it goes), `g` to read
back, `E` to start the program. It refuses images that would reach either
bootloader (below 0x2000 on the M0, from 0x7000 on the 32u4).

Before the boards saw it, it was run against two small bootloader
simulators on pseudo-terminals, written from the same reading of the
protocols, which checks the tool's own framing and bookkeeping but not
that reading.

The real M0 bootloader (`v1.1 [Arduino:XYZ] Jan 15 2021`) differed from that
reading twice. It didn't answer `N#` at first, so, like bossac, the tool now
drains whatever comes back and uses `V#` as the real test. And it sends the
version string's terminating zero after the `\n\r`: left in the buffer, it
shifted every later reply by one byte, which showed as a chip ID of
0x01030500 (a stray 00 and three bytes of 0x10010305) and an erase reply
starting with the ID's last byte, 0x10. With both fixed: 13 KB written and
CRC-checked in about a second, and the handheld back up.

The 32u4 side worked on its first run against the real Caterina: 11 KB in
87 pages written and read back in 0.9 s, and the node straight back on the
air. bossac and avrdude are now only fallbacks (`make flash-bossac`,
`flash-avrdude`). What runs on the boards and what puts it there is all
ours; the compilers and the two vendor bootloaders are what's left.


## Part six: the base up a tree

The 32u4 went into a zip bag on its LiPo, running the bare node, and up a
paracord line thrown over a high branch (with a second line on the bottom
to pull it down and stop it spinning): above the roof and the mound the
window only just cleared. No Pi, so no log; readings from the handheld's
screen.

| where | setting | handheld hears | ok |
|---|---|---|---|
| where the link died the day before (~600 yd) | SF11, 10 dBm | -121 dBm, nf -111 | 20/20 |
| 0.6 mi, the link fell back by itself | SF12, 17 dBm | -123 to -127 dBm | 20/20 |
| ~0.7 mi, past the busy bridge | SF12, 17 dBm | -124 dBm, SNR -13 (base: -116, +4.2), nf -113 | 15/20 |
| 0.8 mi, up out of a dip | SF12, 17 dBm | -111 to -114 dBm | 20/20 |
| 0.9 mi | SF12, 17 dBm | -120 dBm | 19/20 |
| 1.1 mi, top of a hill | SF12, 17 dBm | -123 to -128 dBm | 20/20 |

Over the hilltop, about a body height down, everything was lost: the
ground itself was in the way. 1.1 mi, against 600 yd from the window and
400 from the desk, on the same radios and settings: height is what pays.

What else it showed:
- The new fallback did its job in the field: the link dropped, both ends
  went to SF12 / 17 dBm on their own and found each other.
- The handheld is now the weak end. Near the bridge the base heard it at
  +4 dB SNR while it heard the base at -13: its noise floor out by the
  roads (-111 to -113 dBm) is well above the desk's -115 to -117, and the
  base up the tree is quieter still. (Part of the 8 dB gap in signal is
  how the chip estimates RSSI below 0 dB SNR: from noise plus SNR.)
- At the edge the walker's own body matters: 915 MHz is absorbed well by
  people, and turning so the body was between the boards cost packets.
  Held out and up, facing the base, antenna vertical, is the fair reading.
- Terrain, not distance: 0.8 mi up out of a dip was 10 dB stronger than
  0.7 mi down by the bridge.

## Part seven: walks without the Pi

The tree walk had no log: the base was off the Pi. So the handheld now
keeps its own, and the base reports on itself.

- **The base's telemetry.** The bare node and responder add their noise
  floor and battery voltage to every PONG (bytes 4-7; a reader that only
  knows the first three still works). The Feather 32u4 has a divider from
  the LiPo to D9 (PB5, ADC12), read every 10 s with the AVcc reference.
  The M0 has the same divider on D9, but the OLED wing's button A is there,
  and the handheld has its fuel gauge instead.
- **The handheld's log** (`m0/flashlog.c`): 16-byte records in the top
  128 KB of the M0's flash, 8192 of them, one per ping: time, seq, settings,
  both ends' RSSI and SNR, both noise floors, both batteries, the marker.
  Records are gathered four to a 64-byte page and each page is programmed
  once (NVMCTRL manual page writes: clear the page buffer, fill it by
  writing to the flash addresses, WP, then invalidate the read cache). At
  start-up the first unused page marks the end, and a session record
  starts the new walk. The linker script now stops the program below
  0x20000.
- **A ring, not a fill-and-stop:** whenever the write position finishes
  a 256-byte row, the next row is erased, dropping the oldest 16 records
  once the log has wrapped. The erased row is always just ahead of the
  newest page, which is how a restart finds its place: newest just before
  the gap, oldest just after. Tested on the host first against a fake
  NVM controller (wrapping, restarts, early page writes, upgrading from a
  full old-style log, never programming a page twice without an erase);
  the first version lost the oldest pointer when the write position
  reached its row and briefly read "empty".
- **Download**: `log dump` over USB prints one line per record;
  `tools/link.py dump` turns it into a CSV with walk's columns plus the
  base's noise floor and voltage, and clock times for the session still
  running (the handheld reports its uptime at the end of the dump).

Also: opening a port used to show lines saved up while it was closed, cut
off mid-line where the buffer had filled. Both USB drivers now empty
their send buffer when a terminal raises DTR.

## Part eight: the scanner

`bare/scan.c` turns the handheld into a listener that never transmits:
a spectrum sweep of 902-928 MHz (RSSI per 200 kHz column, with falling
peaks), our own channel, three Meshtastic presets (LongFast, Long Turbo,
MediumFast), and LoRaWAN uplinks and downlinks, which are hunted with
channel activity detection over 32 and 48 channel/SF pairs because a
single receiver parked on one channel misses most of them.

- **The spectrum** showed a pair of columns at 924.5 MHz, a LoRaWAN
  downlink channel (500 kHz wide), so a gateway nearby; staircases of
  falling peaks from something hopping across the band; and how much
  noise a phone held close adds.
- **Meshtastic's header** is sent in the clear for relaying: destination,
  sender, packet id, hop limit and hop start, channel hash, next hop,
  relay node. Damaged packets often keep an intact header (it comes
  first), so those are shown too, marked `?`.
- **The default channel's key is published** ("AQ==", expanded to a fixed
  16-byte key), so `bare/meshtastic.c` decrypts it: AES-128 in counter
  mode (encryption only, ~1.5 KB, table S-box), counter block = packet id
  (64-bit), sender, block counter; then a small protobuf reader for the
  `Data` message and its port. It was checked first on the host against
  six packets from the first capture (decrypted with Python's
  `cryptography`) and four made-up ones. Positions are reported only as
  "position".

From the window, on USB, 09:15-11:00 on LongFast: 226 packets, 174 clean
(-129 to -110 dBm, -19 to -3 dB SNR), about 80 nodes, 125 clean packets
on the default channel and the rest over some 18 others. Everything came
through two relays, whose relay bytes match decoded node names: a solar
node ending 0x0e (the one node heard directly) and another ending 0xfa;
behind them, 48 packets had come 5-7 hops. Decrypted: 67 positions, 20
telemetry reports (four outdoor temperatures of 4.7-10.2 C, one indoor
at 20.4 C, batteries from flat to mains), 20 node infos, 10 routing and
5 store-and-forward packets, no text messages.

## Next steps

1. A logged walk with the base up the tree; then how long the base lasts
   on its LiPo (the log has its voltage), and letting it sleep between
   packets.
2. Range and settings: take one board outside and sweep SF and power.
3. Decoding beyond our own packets: listen for other LoRa traffic around
   915 MHz (LoRaWAN uses sync word `0x34`).
