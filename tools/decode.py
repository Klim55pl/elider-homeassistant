#!/usr/bin/env python3
"""Dekoder zrzutów HEX magistrali eLider (dumps/u3-hw-*.txt). Sprawdza CRC każdej ramki.

Użycie: python tools/decode.py dumps/u3-hw-60s.txt
"""
import re
import sys


def crc8_maxim(data):
    crc = 0
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8C if crc & 1 else crc >> 1
    return crc


def parse(frame):
    """Zwraca (rekordy, crc_ok) albo None, gdy to nie jest kompletna ramka."""
    i = 0
    while i < len(frame) and frame[i] == 0xEA:
        i += 1
    if i < 3 or len(frame) < i + 9 or frame[i] != 0x11:
        return None
    length, n = frame[i + 1], frame[i + 7]
    if length != 5 + 3 * n or len(frame) < i + 9 + 3 * n:
        return None
    body = frame[i + 2:i + 8 + 3 * n]
    records = [(body[k], int.from_bytes(body[k + 1:k + 3], "little", signed=True))
               for k in range(6, len(body), 3)]
    return records, crc8_maxim(body) == frame[i + 8 + 3 * n]


def main():
    good = bad = 0
    for path in sys.argv[1:]:
        for line in open(path, encoding="utf-8-sig", errors="replace"):
            m = re.match(r"\[(\d+)\] \(\+\d+\) \d+: (.*)", line)
            if not m:
                continue
            result = parse(bytes(int(x, 16) for x in re.findall(r"[0-9A-F]{2}", m[2])))
            if result is None:
                continue
            records, ok = result
            good, bad = good + ok, bad + (not ok)
            if records or not ok:
                print(f"{int(m[1]) / 1000:9.3f}s", " ".join(f"{i:02X}={v}" for i, v in records),
                      "" if ok else "ZŁE CRC")
    print(f"Ramki z dobrym CRC: {good}, ze złym: {bad}")


if __name__ == "__main__":
    main()
