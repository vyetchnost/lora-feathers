#!/usr/bin/env python3
"""Drive both Feathers running sketches/node and measure the LoRa link.

    tools/link.py watch                       print everything both boards say
    tools/link.py send m0 "hello 32u4"        one DATA packet
    tools/link.py ping [--from m0] [-n 20] [--interval 1000] [--len 16]
    tools/link.py sweep [--sf 7,9,11] [--dbm 2,5,10] [-n 10]
    tools/link.py walk                        log the handheld's walk (base on USB)
    tools/link.py dump [--clear]              download the handheld's own walk log

With only one board plugged in (the other on a USB charger elsewhere, running
the same node sketch), ping and sweep still work: the far board answers
PINGs by itself, and sweep changes its settings over the air (rcfg). If a
change doesn't get through, both boards fall back to SF12 / 17 dBm after
20 s of silence, the tool brings them back to the defaults from there, and
the sweep goes on.

ping and sweep print a summary and write every line from both boards to
logs/<time>-<cmd>.log, plus logs/<time>-<cmd>.csv with one row per ping.
Only the standard library: ports are opened raw with termios, found by USB
name like tools/lf. Close any `tools/lf monitor` first.
"""
import argparse, glob, os, re, select, statistics, sys, termios, time, tty

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BW_HZ = [7800, 10400, 15600, 20800, 31250, 41700, 62500, 125000, 250000, 500000]


def find_port(board):
    names = sorted(glob.glob("/dev/serial/by-id/*"))
    if board == "m0":
        hits = [n for n in names if "M0" in n]
    else:
        hits = [n for n in names if "feather" in n.lower() and "M0" not in n]
    return os.path.realpath(hits[0]) if hits else None


class Board:
    def __init__(self, name, log):
        self.name, self.log = name, log
        self.fd = os.open(find_port(name), os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.fd)
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        self.buf = b""

    def send(self, line):
        os.write(self.fd, line.encode() + b"\n")
        self.log.write(f"{time.time():.3f} {self.name} << {line}\n")

    def lines(self):
        try:
            self.buf += os.read(self.fd, 4096)
        except BlockingIOError:
            pass
        out = []
        while b"\n" in self.buf:
            raw, self.buf = self.buf.split(b"\n", 1)
            s = raw.decode(errors="replace").strip()
            if s:
                self.log.write(f"{time.time():.3f} {self.name} >> {s}\n")
                out.append(s)
        return out


def kv(line):
    return dict(re.findall(r"(\w+)=(\S+)", line))


def pump(boards, until=None, timeout=10.0, echo=True):
    """Read both boards; return (board, line) when until(board, line) is true."""
    end = time.time() + timeout
    fds = {b.fd: b for b in boards}
    while time.time() < end:
        r, _, _ = select.select(list(fds), [], [], 0.1)
        for fd in r:
            b = fds[fd]
            for line in b.lines():
                if echo:
                    print(f"{b.name:>4} | {line}")
                if until and until(b.name, line):
                    return b.name, line
    return None, None


def airtime_ms(nbytes, sf, bw, cr, preamble=8):
    """Semtech AN1200.13 time on air, explicit header, CRC on."""
    ts = (1 << sf) / BW_HZ[bw] * 1000
    de = 1 if ts > 16 else 0
    n = 8 + max(-(-(8 * nbytes - 4 * sf + 28 + 16) // (4 * (sf - 2 * de))) * (cr + 4), 0)
    return (preamble + 4.25 + n) * ts


def open_all(cmd):
    os.makedirs(os.path.join(ROOT, "logs"), exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    base = os.path.join(ROOT, "logs", f"{stamp}-{cmd}")
    log = open(base + ".log", "w", buffering=1)
    boards = {n: Board(n, log) for n in ("m0", "32u4") if find_port(n)}
    if not boards:
        sys.exit("no Feathers on USB")
    print("connected: " + ", ".join(boards) + ("" if len(boards) == 2 else "  (the other one over the air only)"))
    return boards, base


REVERT_S = 20
FALLBACK = (12, 17)          # sf, dBm: lf_proto.h LF_FALLBACK_SF / _DBM


def set_cfg(boards, sf, bw, cr, dbm, src="m0"):
    """Both boards on USB: set each directly. One board: set the far one over
    the air first (rcfg), then ours. Returns False if the far board missed it."""
    if len(boards) == 2:
        for b in boards.values():
            b.send(f"cfg {sf} {bw} {cr} {dbm}")
            _, line = pump([b], lambda n, l: l.startswith(("cfg ", "err")), 3, echo=False)
            if not line or line.startswith("err"):
                sys.exit(f"{b.name}: cfg failed: {line}")
        return True
    b = boards[src]
    b.send(f"rcfg {sf} {bw} {cr} {dbm}")
    _, line = pump([b], lambda n, l: l.startswith(("cfg ", "err")), 15, echo=False)
    if line and line.startswith("cfg "):
        return True
    # The far board may or may not have switched. Either way, after REVERT_S
    # of silence anything off the defaults falls back to SF12 / 17 dBm (ours
    # too), so it's now on the defaults or on the fallback: try both.
    print(f"  far board didn't confirm ({line}); waiting {REVERT_S} s for the fallback")
    time.sleep(REVERT_S + 2)
    for start in ("7 7 1 5", f"{FALLBACK[0]} 7 1 {FALLBACK[1]}"):
        b.send(f"cfg {start}")
        pump([b], lambda n, l: l.startswith(("cfg ", "err")), 3, echo=False)
        b.send("rcfg 7 7 1 5")
        _, line = pump([b], lambda n, l: l.startswith(("cfg ", "err")), 20, echo=False)
        if line and line.startswith("cfg "):
            print("  both back on the defaults")
            return False
    b.send("cfg 7 7 1 5")
    pump([b], lambda n, l: l.startswith(("cfg ", "err")), 3, echo=False)
    print("  couldn't reach the far board on the defaults or the fallback")
    return False


def run_ping(boards, src, n, interval, length, csv=None, label="", cfg=None):
    b = boards[src]
    b.send(f"ping {n} {interval} {length}")
    rows = []
    done = False
    end = time.time() + n * (interval / 1000 + 6) + 5
    while not done and time.time() < end:
        name, line = pump(list(boards.values()),
                          lambda nm, l: nm == src and l.startswith(("pong ", "lost ", "done ")),
                          timeout=max(1.0, end - time.time()), echo=False)
        if line is None:
            break
        d = kv(line)
        if line.startswith("pong "):
            rows.append(("ok", d))
        elif line.startswith("lost "):
            rows.append(("lost", d))
        else:
            done = True
    ok = [d for s, d in rows if s == "ok"]
    res = {"sent": n, "got": len(ok), "loss": 100.0 * (n - len(ok)) / n if n else 0}
    for k in ("rtt", "rssi", "snr", "far_rssi", "far_snr", "air"):
        vals = [float(d[k]) for d in ok if k in d]
        res[k] = statistics.mean(vals) if vals else float("nan")
        res[k + "_min"] = min(vals) if vals else float("nan")
        res[k + "_max"] = max(vals) if vals else float("nan")
    if csv:
        for s, d in rows:
            csv.write(",".join([label, s, d.get("seq", ""), d.get("rtt", ""), d.get("air", ""),
                                d.get("rssi", ""), d.get("snr", ""), d.get("far_rssi", ""),
                                d.get("far_snr", "")]) + "\n")
    return res


def summary(src, res, cfg=None, length=16):
    other = "32u4" if src == "m0" else "m0"
    s = (f"{res['got']}/{res['sent']} pongs ({res['loss']:.0f}% lost)  "
         f"rtt {res['rtt']:.0f} ms  air {res['air']:.0f} ms")
    if cfg:
        s += f" (theory {airtime_ms(length, cfg[0], cfg[1], cfg[2]):.1f})"
    s += (f"\n    {other}->{src}: rssi {res['rssi']:.0f} dBm ({res['rssi_min']:.0f}..{res['rssi_max']:.0f}), "
          f"snr {res['snr']:.1f} dB"
          f"\n    {src}->{other}: rssi {res['far_rssi']:.0f} dBm ({res['far_rssi_min']:.0f}..{res['far_rssi_max']:.0f}), "
          f"snr {res['far_snr']:.1f} dB")
    return s


REC = re.compile(r"(?:^|[^A-Za-z_])r((?: -?\d+){14})\s*$")


def dump(boards, base, clear):
    """Download the handheld's flash log (bare/handheld.c, m0/flashlog.c) and
    write it as a CSV like walk's, both ends' view in every row."""
    if "m0" not in boards:
        sys.exit("dump: the handheld (M0) isn't on USB")
    b = boards["m0"]
    rows, end = [], {}
    def on_line(name, line):
        if name != "m0":
            return False
        m = REC.search(line)                    # also when a fragment is stuck on the front
        if m:
            rows.append([int(x) for x in m.group(1).split()])
            return False
        if line.startswith("log end"):
            end.update(kv(line))
            return True
        return False
    print("downloading the handheld's log...")
    for attempt in range(3):
        rows.clear()
        end.clear()
        t_dump = time.time()
        b.send("")                              # end whatever is in its command buffer
        b.send("log dump")                      # (e.g. a probe's "AT" when it just appeared)
        seen, idle = 0, 0
        # give up after 3 s if nothing at all comes back, 9 s once records flow
        while not end and idle < (9 if rows else 3):
            pump([b], on_line, timeout=1 if not rows else 3, echo=False)
            idle = 0 if len(rows) > seen else idle + (1 if not rows else 3)
            seen = len(rows)
        if end and len(rows) == int(end.get("n", -1)):
            break
        if end:
            print(f"  {int(end.get('n', 0)) - len(rows)} of {end.get('n')} records garbled; asking again")
        else:
            print(f"  the log stopped after {len(rows)} records; asking again")
    if not end:
        sys.exit(f"no end of log after {len(rows)} records (is the handheld running bare/handheld?)")
    n = int(end.get("n", -1))
    now_ms = int(end["now"]) if "now" in end else None
    missing = n - len(rows)

    # sessions start at a record with flags bit1; t_ms counts from that boot.
    # Only the last session is still running, so only it gets clock times.
    sessions, cur = [], None
    for r in rows:
        if r[3] & 2:                            # [i, t_ms, seq, flags, ...]
            cur = {"no": r[2], "recs": []}
            sessions.append(cur)
        else:
            if cur is None:                     # its session record was lost
                cur = {"no": "?", "recs": []}
                sessions.append(cur)
            cur["recs"].append(r)
    with open(base + ".csv", "w") as f:
        f.write("session,time,t_s,seq,ok,sf,dbm,base_rssi,base_snr,base_nf,base_v,"
                "hand_rssi,hand_snr,hand_nf,batt,mark\n")
        for si, se in enumerate(sessions):
            live = si == len(sessions) - 1 and now_ms is not None
            for r in se["recs"]:
                i, t_ms, seq, flags, dbm, hr, hs, br, bs, hnf, bnf, batt, mark, bv = r
                ok = flags & 1
                hs, bs = (hs - 256 if hs > 127 else hs), (bs - 256 if bs > 127 else bs)
                dbm = dbm - 256 if dbm > 127 else dbm
                clock = time.strftime("%H:%M:%S", time.localtime(t_dump - (now_ms - t_ms) / 1000)) if live else ""
                f.write(",".join(str(x) for x in [
                    se["no"], clock, f"{t_ms / 1000:.1f}", seq, ok, flags >> 4, dbm,
                    -br if ok else "", f"{bs / 4:.2f}" if ok else "", -bnf if ok and bnf else "",
                    f"{bv * 20 / 1000:.2f}" if ok and bv else "",
                    -hr if ok else "", f"{hs / 4:.2f}" if ok else "", -hnf if hnf else "",
                    "" if batt == 255 else batt, mark]) + "\n")
    for se in sessions:
        recs = se["recs"]
        if not recs:
            continue
        good = sum(r[3] & 1 for r in recs)
        mins = (recs[-1][1] - recs[0][1]) / 60000
        print(f"  session {se['no']}: {len(recs)} pings over {mins:.0f} min, {good} answered "
              f"({100 * good // len(recs)}%)")
    print(f"{len(rows)} records" + (f", {missing} MISSING (dropped on USB?)" if missing else "") +
          f"\ncsv: {base}.csv")
    if clear:
        if missing:
            print("not clearing: the download had gaps; run dump again")
            return
        b.send("log clear")
        _, line = pump([b], lambda nm, l: l.startswith(("log cleared", "err")), 15, echo=False)
        print(f"handheld: {line}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("watch")
    sub.add_parser("walk")
    p = sub.add_parser("dump"); p.add_argument("--clear", action="store_true",
                                               help="empty the handheld's log after a clean download")
    p = sub.add_parser("send"); p.add_argument("board", choices=["m0", "32u4"]); p.add_argument("text")
    for name in ("ping", "sweep"):
        p = sub.add_parser(name)
        p.add_argument("--from", dest="src", default="m0", choices=["m0", "32u4"])
        p.add_argument("-n", type=int, default=20 if name == "ping" else 10)
        p.add_argument("--interval", type=int, default=1000, help="ms between pings")
        p.add_argument("--len", type=int, default=16, help="ping packet bytes incl. 4-byte header")
        if name == "sweep":
            p.add_argument("--sf", default="7,9,11")
            p.add_argument("--bw", type=int, default=7, help="index: 7=125 kHz, 8=250, 9=500")
            p.add_argument("--cr", type=int, default=1)
            p.add_argument("--dbm", default="2,5,10")
    a = ap.parse_args()

    boards, base = open_all(a.cmd)
    if getattr(a, "src", None) and a.src not in boards:
        sys.exit(f"--from {a.src}: that board isn't on USB here")
    if a.cmd == "watch":
        print("watching both boards, Ctrl-C to stop")
        try:
            pump(list(boards.values()), timeout=1e9)
        except KeyboardInterrupt:
            pass
        return
    if a.cmd == "dump":
        dump(boards, base, a.clear)
        return
    if a.cmd == "walk":
        csv = open(base + ".csv", "w", buffering=1)
        csv.write("time,seq,sf,dbm,base_rssi,base_snr,base_nf,hand_rssi,hand_snr,hand_nf,batt,mark\n")
        print("logging the handheld's PINGs as the base hears them, Ctrl-C to stop")
        print("  time      seq   sf dBm  base hears      nf    handheld hears  nf    batt  mark")
        last_mark = None
        cur = {"sf": "", "dbm": ""}             # the base's settings, from its cfg lines
        def on_line(name, line):
            nonlocal last_mark
            d = kv(line)
            if line.startswith("rx type=1") and "h_rssi" in d:
                t = time.strftime("%H:%M:%S")
                csv.write(",".join([t, d["seq"], cur["sf"], cur["dbm"], d["rssi"], d["snr"],
                                    d.get("nf", ""), d["h_rssi"], d["h_snr"], d.get("h_nf", ""),
                                    d["batt"], d["mark"]]) + "\n")
                flag = "  <- marker" if d["mark"] != last_mark and last_mark is not None else ""
                last_mark = d["mark"]
                print(f"  {t}  {d['seq']:>3}  {cur['sf']:>3} {cur['dbm']:>3}  "
                      f"{d['rssi']:>4} dBm {float(d['snr']):+5.1f} {d.get('nf', ''):>4}   "
                      f"{d['h_rssi']:>4} dBm {float(d['h_snr']):+5.1f} {d.get('h_nf', ''):>4}  "
                      f"{d['batt']:>3}%  {d['mark']:>3}{flag}")
            elif line.startswith(("cfg ", "note ")):
                if line.startswith("cfg ") and "sf" in d:
                    cur["sf"], cur["dbm"] = d["sf"], d.get("dbm", "")
                print(f"  {line}")
            return False
        for b in boards.values():
            b.send("info")
        try:
            pump(list(boards.values()), on_line, timeout=1e9, echo=False)
        except KeyboardInterrupt:
            pass
        print(f"\nlog: {base}.log\ncsv: {base}.csv")
        return
    if a.cmd == "send":
        boards[a.board].send("send " + a.text)
        pump(list(boards.values()), lambda n, l: l.startswith("rx type=3"), 5)
        return

    csv = open(base + ".csv", "w", buffering=1)
    csv.write("label,status,seq,rtt_ms,air_ms,rssi,snr,far_rssi,far_snr\n")
    if a.cmd == "ping":
        for b in boards.values():
            b.send("info")
        pump(list(boards.values()), timeout=1.0, echo=True)
        res = run_ping(boards, a.src, a.n, a.interval, a.len, csv, "ping")
        print(summary(a.src, res))
    else:
        table = []
        for sf in [int(x) for x in a.sf.split(",")]:
            for dbm in [int(x) for x in a.dbm.split(",")]:
                label = f"sf{sf}-bw{a.bw}-cr{a.cr}-{dbm}dBm"
                if not set_cfg(boards, sf, a.bw, a.cr, dbm, a.src):
                    print(f"{label}: skipped (far board unreachable at these settings)")
                    continue
                iv = max(a.interval, int(3 * airtime_ms(a.len, sf, a.bw, a.cr)) + 300)
                res = run_ping(boards, a.src, a.n, iv, a.len, csv, label)
                print(f"{label}: " + summary(a.src, res, (sf, a.bw, a.cr), a.len))
                table.append((label, res))
        set_cfg(boards, 7, 7, 1, 5, a.src)     # back to the default
        print("\nlabel                     got   rtt   air  theory  rssi->  snr->  rssi<-  snr<-")
        for label, r in table:
            sf = int(label.split("-")[0][2:])
            print(f"{label:24} {r['got']:2}/{r['sent']:<2} {r['rtt']:5.0f} {r['air']:5.0f} "
                  f"{airtime_ms(a.len, sf, a.bw, a.cr):7.1f} {r['far_rssi']:6.0f} {r['far_snr']:6.1f} "
                  f"{r['rssi']:6.0f} {r['snr']:6.1f}")
    print(f"\nlog: {base}.log\ncsv: {base}.csv")


if __name__ == "__main__":
    main()
