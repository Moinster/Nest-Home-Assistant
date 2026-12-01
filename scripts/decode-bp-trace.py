#!/usr/bin/env python3
"""Decode a strace capture of nlclient's backplate UART traffic into frames.

Capture on the Nest (read-only, nlclient keeps running):
    strace -f -p $(pidof nlclient) -e trace=read,write -e read=FD -e write=FD \
           -x -s 2048 -tt -o /media/scratch/bp-trace.txt
where FD is nlclient's /dev/ttyO2 descriptor (ls -l /proc/$(pidof nlclient)/fd).

Usage: python3 decode-bp-trace.py bp-trace.txt [--fd 59] [--raw]

Frame: [d5] d5 aa 96 | type u16 LE | len u16 LE | payload | crc u16 LE
CRC-16/XMODEM over type+len+payload. See docs/backplate-protocol.md.
"""
import argparse
import re
import struct
import sys

NAMES = {
    # backplate -> display
    0x0001: "TEXT", 0x0002: "TEMP", 0x0004: "WIRES", 0x0005: "PIR", 0x0006: "ACK_SWITCH",
    0x0007: "NEAR_PIR", 0x0008: "PROX", 0x0009: "PINS", 0x000A: "ALS", 0x000B: "BP_STATUS",
    0x000C: "SENSOR", 0x000E: "POWER", 0x0010: "FW_ID", 0x0011: "UPDATE_ACK",
    0x0013: "WAKEUP", 0x0014: "WAKEUP_VEC", 0x0018: "FW_VERSION", 0x0019: "FW_INFO",
    0x001B: "BSL_VERSION", 0x001C: "BSL_INFO", 0x001D: "BSL_ID", 0x001E: "HW_VERSION",
    0x001F: "SERIAL", 0x0022: "TEMP_BUF", 0x0023: "TEMP2_BUF", 0x0025: "NEAR_PIR_BUF",
    0x0027: "PIR_BUF", 0x0029: "ALS_BUF", 0x002B: "PWR_BUF", 0x002F: "END_BUF",
    # display -> backplate
    0x0082: "SET_SWITCH(!)", 0x0083: "REQ_PERIODIC", 0x008F: "WIRES_ACK", 0x0090: "GET_FW_ID",
    0x0098: "GET_FW_VERSION", 0x0099: "GET_FW_INFO", 0x009B: "GET_BSL_VERSION",
    0x009C: "GET_BSL_INFO", 0x009D: "GET_BSL_ID", 0x009E: "GET_HW_VERSION",
    0x009F: "GET_SERIAL", 0x00A1: "QUIET", 0x00A2: "REQ_BUFFERS", 0x00A3: "END_BUF_ACK",
    0x00A4: "SET_WAKE_MASK", 0x00FF: "RESET",
}

PREAMBLE = b"\xd5\xaa\x96"


def crc_xmodem(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


PFX = r'^(?:(?P<pid>\d+)\s+)?(?P<ts>\d\d:\d\d:\d\d\.\d+)\s+'
LINE = re.compile(PFX + r'(?P<call>read|write)\((?P<fd>\d+),.*\)\s*=\s*(?P<ret>-?\d+)')
UNFINISHED = re.compile(PFX + r'(?P<call>read|write)\((?P<fd>\d+),.*<unfinished \.\.\.>')
RESUMED = re.compile(PFX + r'<\.\.\. (?P<call>read|write) resumed>.*\)\s*=\s*(?P<ret>-?\d+)')


# strace hexdump line: " | 00000  d5 aa 96 0b 00 10 00 01  56 0f ...  ascii |" (extra space after byte 8)
HEXDUMP = re.compile(r"^\s*\|\s*[0-9a-f]{5}\s+((?:[0-9a-f]{2}\s+){1,16})")


def parse_trace(path, fd):
    """Yield (timestamp, direction, bytes) chunks for the given fd.

    Uses strace's full hexdump lines (-e read=FD -e write=FD), which follow each
    call and are exact, unlike the quoted string, which strace truncates/escapes.
    """
    cur = None  # (ts, direction, ret, bytearray)
    pending = {}  # pid -> call, for "<unfinished ...>" / "<... resumed>" pairs (strace -f)
    with open(path, errors="replace") as f:
        for line in f:
            h = HEXDUMP.match(line)
            if h:
                if cur is not None:
                    cur[3].extend(bytes.fromhex(h.group(1)))
                continue
            if cur is not None:
                yield cur[0], cur[1], bytes(cur[3][: cur[2]])
                cur = None
            s = line.strip()
            u = UNFINISHED.match(s)
            if u:
                if int(u.group("fd")) == fd:
                    pending[u.group("pid")] = u.group("call")
                continue
            r = RESUMED.match(s)
            if r:
                call = pending.pop(r.group("pid"), None)
                if call != r.group("call"):
                    continue
                ts, ret = r.group("ts"), int(r.group("ret"))
            else:
                m = LINE.match(s)
                if not m or int(m.group("fd")) != fd:
                    continue
                call, ts, ret = m.group("call"), m.group("ts"), int(m.group("ret"))
            if ret <= 0:
                continue
            direction = "BP->D" if call == "read" else "D->BP"
            cur = (ts, direction, ret, bytearray())
    if cur is not None:
        yield cur[0], cur[1], bytes(cur[3][: cur[2]])


def frames(stream):
    """Split a byte stream into frames. Yields (offset, type, payload, crc_ok, raw)."""
    i = 0
    while True:
        j = stream.find(PREAMBLE, i)
        if j < 0 or j + 7 > len(stream):
            return
        hdr = j + 3
        mtype, mlen = struct.unpack_from("<HH", stream, hdr)
        end = hdr + 4 + mlen + 2
        if mlen > 4096 or end > len(stream):
            i = j + 1
            continue
        body = stream[hdr:hdr + 4 + mlen]
        (crc,) = struct.unpack_from("<H", stream, hdr + 4 + mlen)
        yield j, mtype, stream[hdr + 4:hdr + 4 + mlen], crc == crc_xmodem(body), stream[j:end]
        i = end


def describe(mtype, p):
    try:
        if mtype == 0x0001 or mtype in (0x0018, 0x0019, 0x001B, 0x001C, 0x001E):
            return repr(p.rstrip(b"\0").decode("ascii", "replace"))
        if mtype == 0x001F:
            return "<serial redacted>"
        if mtype == 0x0002 and len(p) >= 4:
            t, h = struct.unpack_from("<hH", p)
            return f"temp {t / 100:.2f} C, rh {h / 10:.1f} %"
        if mtype in (0x0004, 0x0009):
            return " ".join(f"{b:02x}" for b in p)
        if mtype == 0x0007 and len(p) >= 2:
            return f"near_pir {struct.unpack_from('<H', p)[0]}"
        if mtype == 0x000A and len(p) >= 4:
            return "als " + " ".join(str(v) for v in struct.unpack_from(f"<{len(p) // 2}H", p))
        if mtype == 0x0014 and len(p) >= 2:
            return f"wake 0x{struct.unpack_from('<H', p)[0]:04x}"
        if mtype == 0x00A4 and len(p) >= 2:
            return f"mask 0x{struct.unpack_from('<H', p)[0]:04x}"
        if mtype == 0x00A1 and len(p) >= 2:
            return f"max_sleep {struct.unpack_from('<H', p)[0]} s"
    except struct.error:
        pass
    return ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--fd", type=int, default=59)
    ap.add_argument("--raw", action="store_true", help="also print raw frame hex")
    a = ap.parse_args()

    # Reassemble each direction as a continuous stream, remembering chunk timestamps.
    streams = {"BP->D": bytearray(), "D->BP": bytearray()}
    stamps = {"BP->D": [], "D->BP": []}
    for ts, d, data in parse_trace(a.trace, a.fd):
        stamps[d].append((len(streams[d]), ts))
        streams[d] += data

    def ts_at(d, off):
        t = "?"
        for o, s in stamps[d]:
            if o > off:
                break
            t = s
        return t

    out = []
    stats = {}
    for d, s in streams.items():
        for off, mtype, p, ok, raw in frames(bytes(s)):
            name = NAMES.get(mtype, "?")
            stats[(d, mtype, name)] = stats.get((d, mtype, name), 0) + 1
            line = f"{ts_at(d, off)} {d} {mtype:04x} {name:<15} len={len(p):<3} {'ok ' if ok else 'BAD'} "
            line += describe(mtype, p) or " ".join(f"{b:02x}" for b in p[:48])
            if a.raw:
                line += "\n      raw " + raw.hex(" ")
            out.append(line)
    for line in sorted(out):
        print(line)
    print("\n== counts ==", file=sys.stderr)
    for (d, t, n), c in sorted(stats.items()):
        print(f"{d} {t:04x} {n:<15} {c}", file=sys.stderr)
    print(f"bytes: BP->D {len(streams['BP->D'])}, D->BP {len(streams['D->BP'])}", file=sys.stderr)


if __name__ == "__main__":
    main()
