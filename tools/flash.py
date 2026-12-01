#!/usr/bin/env python3
"""Our own flasher for both Feathers: talks to their bootloaders directly,
in place of bossac and avrdude. Standard library only (termios), like
tools/link.py.

    tools/flash.py m0   m0/build/node.bin       SAM-BA (Arduino/Adafruit variant)
    tools/flash.py 32u4 32u4/build/node.hex     AVR109 (Caterina)

Options: --port /dev/ttyACMx (default: found under /dev/serial/by-id),
--no-reset (the board is already in its bootloader: double-tap / reset),
--verify (compare only, write nothing), --info (identify the chip and stop).

How each one works:

  M0, SAM-BA. The bootloader is a monitor driven by ASCII commands ending in
  '#', with hex arguments. "N#" switches it to binary replies; "V#" gives a
  version string, which must carry "[Arduino:XYZ]": the extensions used
  here. "X<addr>#" erases flash from addr to the end; "S<addr>,<n>#" then n
  raw bytes loads RAM; "Y<ram>,0#" names that RAM as the source and
  "Y<flash>,<n>#" copies n bytes of it into flash; "Z<addr>,<n>#" returns a
  CRC-16 (XMODEM) of flash, checked against our own; "w<addr>,4#" reads a
  word (the chip ID). A write to the Cortex-M0+'s AIRCR resets the board
  into the new program. The application starts at 0x2000; nothing below it
  (the bootloader) is ever erased or written.

  32u4, AVR109. Single-letter commands answered by '\\r': "S" reads the
  bootloader's name (CATERIN), "s" the chip signature, "b" the block size;
  "A" + a word address sets where to write, "B" + size + 'F' + data writes
  a flash page (Caterina erases each page as it writes it), "g" + size +
  'F' reads back; "E" leaves the bootloader and starts the program. The
  application must end below 0x7000, where Caterina lives.

Getting into the bootloader: open the program's serial port at 1200 baud
and close it (DTR low); both our USB code and the Arduino core take that
as "reset into the bootloader".
"""
import argparse, glob, os, select, sys, termios, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# ---------------------------------------------------------------- serial


class Port:
    def __init__(self, path):
        self.path = path
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        a = termios.tcgetattr(self.fd)
        a[0] = 0                                    # iflag: raw
        a[1] = 0                                    # oflag
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL | termios.HUPCL
        a[3] = 0                                    # lflag: no echo, no canonical
        a[4] = a[5] = termios.B115200               # ignored by USB CDC
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
        termios.tcflush(self.fd, termios.TCIOFLUSH)

    def write(self, data):
        if isinstance(data, str):
            data = data.encode()
        view = memoryview(data)
        while view:
            select.select([], [self.fd], [], 2.0)
            try:
                n = os.write(self.fd, view)
            except BlockingIOError:
                continue
            view = view[n:]

    def read(self, n, timeout=1.0):
        """Exactly n bytes, or raise."""
        out = b""
        end = time.time() + timeout
        while len(out) < n:
            left = end - time.time()
            if left <= 0:
                raise IOError(f"timeout: wanted {n} bytes, got {len(out)}: {out!r}")
            r, _, _ = select.select([self.fd], [], [], left)
            if r:
                try:
                    out += os.read(self.fd, n - len(out))
                except BlockingIOError:
                    pass
        return out

    def read_until(self, tail, timeout=1.0, limit=256):
        out = b""
        while not out.endswith(tail):
            out += self.read(1, timeout)
            if len(out) > limit:
                raise IOError(f"no {tail!r} in {out!r}")
        return out

    def drain(self, quiet=0.1):
        while select.select([self.fd], [], [], quiet)[0]:
            try:
                if not os.read(self.fd, 4096):
                    break
            except (BlockingIOError, OSError):
                break

    def close(self):
        os.close(self.fd)


def by_id():
    return sorted(glob.glob("/dev/serial/by-id/*"))


def touch_1200(path):
    """Open at 1200 baud and close with DTR dropping: reset to bootloader."""
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    a = termios.tcgetattr(fd)
    a[2] |= termios.HUPCL
    a[4] = a[5] = termios.B1200
    termios.tcsetattr(fd, termios.TCSANOW, a)
    os.close(fd)


def wait_for(pred, timeout):
    end = time.time() + timeout
    while time.time() < end:
        hits = [n for n in by_id() if pred(n)]
        if hits:
            return hits[0]
        time.sleep(0.1)
    return None

# ---------------------------------------------------------------- images


def load_bin(path):
    return 0, open(path, "rb").read()


def load_hex(path):
    """Intel HEX -> (start address, bytes); gaps filled with 0xFF."""
    mem, upper = {}, 0
    for no, line in enumerate(open(path), 1):
        line = line.strip()
        if not line:
            continue
        if line[0] != ":":
            sys.exit(f"{path}:{no}: not Intel HEX")
        rec = bytes.fromhex(line[1:])
        if sum(rec) & 0xFF:
            sys.exit(f"{path}:{no}: bad checksum")
        n, addr, typ, data = rec[0], (rec[1] << 8) | rec[2], rec[3], rec[4:4 + rec[0]]
        if typ == 0:
            for i, b in enumerate(data):
                mem[upper + addr + i] = b
        elif typ == 1:
            break
        elif typ == 2:
            upper = ((data[0] << 8) | data[1]) << 4
        elif typ == 4:
            upper = ((data[0] << 8) | data[1]) << 16
    if not mem:
        sys.exit(f"{path}: no data")
    lo, hi = min(mem), max(mem) + 1
    return lo, bytes(mem.get(a, 0xFF) for a in range(lo, hi))


def pad(data, unit):
    return data + b"\xff" * (-len(data) % unit)

# ---------------------------------------------------------------- SAM-BA (M0)

M0_APP = 0x2000                 # the application's start; the bootloader is below
M0_FLASH_END = 0x40000          # 256 KB
M0_RAM_BUF = 0x20004000         # where we stage data (bossac uses the same area)
M0_CHUNK = 4096
DSU_DID = 0x41002018


def crc16_xmodem(data, crc=0):
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else crc << 1
            crc &= 0xFFFF
    return crc


class SamBa:
    def __init__(self, port):
        self.p = port
        time.sleep(0.5)                     # as bossac does after opening
        self.p.drain()
        # "N#" selects binary replies. Its "\n\r" answer depends on the
        # bootloader's starting mode, so (like bossac) it isn't checked:
        # whatever comes back is drained, and "V#" is the real test.
        self.p.write("N#")
        self.p.drain(0.3)
        for attempt in range(3):
            self.p.write("V#")
            try:
                self.version = self.p.read_until(b"\n\r", 2.0).decode(errors="replace").strip()
                # The Arduino bootloader sends the string's terminating zero
                # after "\n\r"; left in, it shifts every later reply by a byte.
                self.p.drain(0.2)
                break
            except IOError:
                if attempt == 2:
                    raise IOError("no answer to V#: not a SAM-BA bootloader?")
                self.p.drain(0.5)
                self.p.write("N#")
                self.p.drain(0.3)

    def expect(self, cmd, reply, timeout=2.0):
        self.p.write(cmd)
        r = self.p.read(len(reply), timeout)
        if r != reply:
            raise IOError(f"{cmd!r} -> {r!r}, expected {reply!r}")

    def read_word(self, addr):
        self.p.write(f"w{addr:08X},4#")
        return int.from_bytes(self.p.read(4), "little")

    def erase_from(self, addr):
        assert addr >= M0_APP
        self.expect(f"X{addr:08X}#", b"X\n\r", timeout=20.0)

    def write(self, addr, data, progress):
        assert addr >= M0_APP and addr + len(data) <= M0_FLASH_END and len(data) % 64 == 0
        for off in range(0, len(data), M0_CHUNK):
            chunk = data[off:off + M0_CHUNK]
            self.p.write(f"S{M0_RAM_BUF:08X},{len(chunk):08X}#")
            self.p.write(chunk)
            self.expect(f"Y{M0_RAM_BUF:08X},0#", b"Y\n\r")
            self.expect(f"Y{addr + off:08X},{len(chunk):08X}#", b"Y\n\r", timeout=5.0)
            progress(off + len(chunk), len(data))

    def crc(self, addr, n):
        self.p.write(f"Z{addr:08X},{n:08X}#")
        r = self.p.read(12, 10.0)               # Z + 8 hex + '#' + "\n\r"
        if r[:1] != b"Z" or r[9:] != b"#\n\r":
            raise IOError(f"bad Z reply {r!r}")
        return int(r[1:9], 16)

    def reset(self):
        self.p.write("WE000ED0C,05FA0004#")     # AIRCR: VECTKEY | SYSRESETREQ


def m0_bootloader_port(args):
    if args.port:
        return args.port
    m0 = lambda n: "M0" in n
    app = wait_for(m0, 0.1)
    if not app:
        sys.exit("no M0 on USB: plug it in, or double-tap reset and use --no-reset")
    if args.no_reset:
        return os.path.realpath(app)
    print(f"== 1200-baud reset on {os.path.basename(app)}")
    touch_1200(app)
    # Our program's port vanishes and the bootloader's appears. If nothing
    # vanished, it may already be the bootloader: it gets probed either way.
    gone = time.time() + 3
    while time.time() < gone and app in by_id():
        time.sleep(0.05)
    boot = wait_for(m0, 10)
    if not boot:
        sys.exit("no M0 bootloader port: double-tap reset, then --no-reset")
    print(f"== bootloader port {os.path.basename(boot)}")
    return os.path.realpath(boot)


def flash_m0(args, start, image):
    if args.image:
        if start == 0 and args.image.endswith(".bin"):
            start = M0_APP                      # our .bin files are linked at 0x2000
        if start < M0_APP:
            sys.exit(f"image starts at 0x{start:X}: below 0x{M0_APP:X} is the bootloader, refusing")
        image = pad(image, 64)
        if start + len(image) > M0_FLASH_END:
            sys.exit(f"image too big: {len(image)} bytes from 0x{start:X}")
    path = m0_bootloader_port(args)
    print(f"== SAM-BA on {path}")
    sb = SamBa(Port(path))
    print(f"   bootloader: {sb.version}")
    if "[Arduino:XYZ]" not in sb.version:
        sys.exit("this bootloader lacks the X/Y/Z commands; use `make flash-bossac`")
    did = sb.read_word(DSU_DID)
    print(f"   chip id   : 0x{did:08X}" + ("  (SAMD21G18A)" if did & 0xFFFF00FF == 0x10010005 else ""))
    if args.info:
        return
    want = crc16_xmodem(image)
    if not args.verify:
        t0 = time.time()
        print(f"   erasing from 0x{start:X} (this also empties the handheld's walk log)")
        sb.erase_from(start)
        sb.write(start, image, bar(f"   writing {len(image)} bytes at 0x{start:X}"))
        print(f"   {time.time() - t0:.1f} s")
    got = sb.crc(start, len(image))
    print(f"   verify: crc 0x{got:04X}, image 0x{want:04X}: {'OK' if got == want else 'MISMATCH'}")
    if got != want:
        sys.exit(1)
    if not args.verify:
        print("   reset into the new program")
        sb.reset()

# ---------------------------------------------------------------- AVR109 (32u4)

AVR_BOOT = 0x7000               # Caterina, 4 KB at the top of the 32 KB flash
AVR_PAGE = 128
AVR_SIG = bytes([0x87, 0x95, 0x1E])     # 1E 95 87 = ATmega32U4, sent low byte first
BOOT_NAME = "Adafruit_In_Adafruit_Feather"


class Avr109:
    def __init__(self, port):
        self.p = port
        self.p.drain()
        self.p.write("S")
        self.name = self.p.read(7, 2.0).decode(errors="replace")
        if not self.name.startswith("CATERIN"):
            raise IOError(f"not Caterina (S -> {self.name!r})")
        self.p.write("b")
        r = self.p.read(3)
        self.block = (r[1] << 8) | r[2] if r[:1] == b"Y" else 0
        self.p.write("s")
        self.sig = self.p.read(3)

    def ok(self, cmd, timeout=2.0):
        self.p.write(cmd)
        r = self.p.read(1, timeout)
        if r != b"\r":
            raise IOError(f"{cmd!r} -> {r!r}")

    def address(self, byte_addr):
        w = byte_addr >> 1                      # flash addresses are in words
        self.ok(bytes([ord("A"), w >> 8, w & 0xFF]))

    def write_page(self, data):
        self.ok(bytes([ord("B"), len(data) >> 8, len(data) & 0xFF, ord("F")]) + data)

    def read_block(self, n):
        self.p.write(bytes([ord("g"), n >> 8, n & 0xFF, ord("F")]))
        return self.p.read(n, 2.0)


def avr_bootloader_port(args):
    if args.port:
        return args.port
    boot = lambda n: BOOT_NAME in n
    b = wait_for(boot, 0.1)
    if not b and not args.no_reset:
        app = wait_for(lambda n: "feather" in n.lower() and "M0" not in n and not boot(n), 0.1)
        if app:
            print(f"== 1200-baud reset on {os.path.basename(app)}")
            touch_1200(app)
    if not b:
        print("== waiting for the bootloader (press the 32u4's reset if nothing happens)")
        b = wait_for(boot, 15)
    if not b:
        sys.exit("no 32u4 bootloader port")
    print(f"== bootloader port {os.path.basename(b)}")
    time.sleep(0.3)
    return os.path.realpath(b)


def flash_32u4(args, start, image):
    if args.image and start != 0:
        sys.exit(f"image starts at 0x{start:X}; a 32u4 program starts at 0")
    image = pad(image, AVR_PAGE)
    if len(image) > AVR_BOOT:
        sys.exit(f"image is {len(image)} bytes: it would overwrite the bootloader at 0x{AVR_BOOT:X}, refusing")
    path = avr_bootloader_port(args)
    print(f"== AVR109 on {path}")
    av = Avr109(Port(path))
    print(f"   bootloader: {av.name}, block {av.block} bytes, signature {av.sig[::-1].hex(' ')}")
    if av.sig != AVR_SIG:
        sys.exit("not an ATmega32U4")
    if av.block and av.block < AVR_PAGE:
        sys.exit(f"block size {av.block} is smaller than a page")
    if args.info:
        av.ok("E")
        return
    av.ok("P")                                  # enter programming mode
    if not args.verify:
        t0 = time.time()
        progress = bar(f"   writing {len(image)} bytes")
        av.address(0)
        for off in range(0, len(image), AVR_PAGE):
            av.write_page(image[off:off + AVR_PAGE])   # the address steps on by itself
            progress(off + AVR_PAGE, len(image))
        print(f"   {time.time() - t0:.1f} s")
    av.address(0)
    back = b"".join(av.read_block(AVR_PAGE) for _ in range(0, len(image), AVR_PAGE))
    bad = next((i for i in range(len(image)) if back[i] != image[i]), None)
    if bad is None:
        print(f"   verify: {len(image)} bytes read back: OK")
    else:
        print(f"   verify: MISMATCH at 0x{bad:04X}: 0x{back[bad]:02X} != 0x{image[bad]:02X}")
    av.ok("L")                                  # leave programming mode
    av.ok("E")                                  # exit: Caterina starts the program
    if bad is not None:
        sys.exit(1)
    print("   started the new program")

# ---------------------------------------------------------------- main


def bar(label):
    def show(done, total):
        n = 30 * done // total
        end = "\n" if done >= total else ""
        print(f"\r{label} [{'#' * n}{'.' * (30 - n)}] {100 * done // total:3d}%", end=end, flush=True)
    return show


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("board", choices=["m0", "32u4"])
    ap.add_argument("image", nargs="?", help=".bin (M0, linked at 0x2000) or .hex")
    ap.add_argument("--port")
    ap.add_argument("--no-reset", action="store_true", help="already in the bootloader")
    ap.add_argument("--verify", action="store_true", help="compare only")
    ap.add_argument("--info", action="store_true", help="identify and stop")
    a = ap.parse_args()
    if not a.image and not a.info:
        ap.error("an image is needed unless --info")
    start, image = (0, b"")
    if a.image:
        start, image = load_hex(a.image) if a.image.endswith(".hex") else load_bin(a.image)
    try:
        (flash_m0 if a.board == "m0" else flash_32u4)(a, start, image)
    except IOError as e:
        sys.exit(f"error: {e}")


if __name__ == "__main__":
    main()
