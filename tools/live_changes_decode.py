"""Decode a dump of mlLog written by tools/live_changes_log.cea (see that file for the entry layout).

usage: python live_changes_decode.py <dump.bin>
"""
import struct
import sys


def main(path):
    data = open(path, "rb").read()
    count = struct.unpack_from("<I", data, 0)[0]
    session, live, client = struct.unpack_from("<QQQ", data, 8)
    visible, viewer, target = struct.unpack_from("<QQI", data, 0x20)
    print(f"entries {count}  session {session:#x}  session match {live:#x}  client {client:#x}  "
          f"visible {visible:#x}  viewer {viewer:#x}  last target tick {target}")
    first_tsc = None
    for i in range(max(0, count - 4096), count):
        tag, tick, rcx, a, b, c, d, tsc, e = struct.unpack_from("<IIQQQQQQQ", data, 0x40 + (i & 0xFFF) * 0x40)
        first_tsc = first_tsc or tsc
        t = f"{i:4} +{(tsc - first_tsc) / 3e9:8.2f}s tick {tick:6} ({tick // 240:3}:{tick // 4 % 60:02})"
        if tag == 1:
            print(f"{t} SESSION apply  session {rcx:#x} visible clock {a} record tick {b & 0xFFFFFFFF} "
                  f"+4 {b >> 32} kind {c & 0xFF} +9 {c >> 8 & 0xFF} +10 {c >> 16 & 0xFF} "
                  f"pending {d // 8} server {e // 8}")
        elif tag == 2:
            print(f"{t} CLIENT queue   client {rcx:#x} visible clock {a} last change tick {b & 0xFFFFFFFF} "
                  f"type {b >> 40 & 0xFF} side {b >> 48 & 0xFF} vt {c:#x} record tick {d & 0xFFFFFFFF} "
                  f"+4 {d >> 32} kind {e & 0xFF}")
        elif tag == 3:
            print(f"{t} MATCH queue    match {rcx:#x} clock {a} n {b // 8} first tick {c & 0xFFFFFFFF} "
                  f"type {c >> 40 & 0xFF} side {c >> 48 & 0xFF} vt {d:#x} last tick {e & 0xFFFFFFFF} "
                  f"type {e >> 40 & 0xFF}")
        else:
            print(f"{t} tag {tag}?")


if __name__ == "__main__":
    main(sys.argv[1])
