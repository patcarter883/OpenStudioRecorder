#!/usr/bin/python3
"""List the index table segments of an MXF file: start position and duration.

A correct muxer writes segments whose positions are contiguous — each segment starts where
the previous one ended — unless the timeline genuinely jumped, in which case the new segment
starts at the position the jump landed on. Duplicate or zero start positions mean the
positions are being copied instead of advanced.

Reads only the KLV headers, so it works on partial/unfinalised files too.
"""
import sys

KEY = bytes([0x06, 0x0e, 0x2b, 0x34, 0x02, 0x53, 0x01, 0x01,
             0x0d, 0x01, 0x02, 0x01, 0x01, 0x10, 0x01, 0x00])

TAG_INDEX_START_POSITION = 0x3F0C
TAG_INDEX_DURATION = 0x3F0D


def segments(path):
    data = open(path, "rb").read()
    found = []
    pos = 0
    while True:
        pos = data.find(KEY, pos)
        if pos < 0:
            break
        cursor = pos + 16
        first = data[cursor]
        if first < 0x80:
            length = first
            cursor += 1
        else:
            count = first & 0x7F
            length = int.from_bytes(data[cursor + 1:cursor + 1 + count], "big")
            cursor += 1 + count
        end = cursor + length
        values = {}
        item = cursor
        while item + 4 <= end:
            tag = int.from_bytes(data[item:item + 2], "big")
            item_len = int.from_bytes(data[item + 2:item + 4], "big")
            if item + 4 + item_len > end:
                break
            if tag in (TAG_INDEX_START_POSITION, TAG_INDEX_DURATION):
                values[tag] = int.from_bytes(data[item + 4:item + 4 + item_len], "big")
            item += 4 + item_len
        found.append((values.get(TAG_INDEX_START_POSITION),
                      values.get(TAG_INDEX_DURATION)))
        pos = max(end, pos + 16)
    return found


def main():
    if len(sys.argv) < 2:
        sys.exit("usage: mxf-index-segments.py FILE [FILE...]")
    for path in sys.argv[1:]:
        print(path)
        for start, duration in segments(path):
            print("   start=%s duration=%s" % (start, duration))


if __name__ == "__main__":
    main()
