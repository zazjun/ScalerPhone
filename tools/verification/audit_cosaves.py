"""Report save sizes and ScalerPhone records without writing to the saves."""

import argparse
from pathlib import Path
import struct


def summarize(ess):
    cosave = ess.with_suffix(".skse")
    data = cosave.read_bytes()
    magic, version, _, _, plugins = struct.unpack_from("<4s4I", data)
    if magic != b"SKSE" or version != 1:
        raise ValueError("unsupported SKSE co-save")
    at = 20
    records = {}
    plugin_bytes = 0
    seen = False
    for _ in range(plugins):
        owner, count, size = struct.unpack_from("<III", data, at)
        end = at + 12 + size
        if end > len(data):
            raise ValueError("truncated co-save")
        if owner == 0x5350484E:
            if seen:
                raise ValueError("duplicate ScalerPhone section")
            seen = True
            plugin_bytes = 12 + size
            pos = at + 12
            for _ in range(count):
                if pos + 12 > end:
                    raise ValueError("truncated ScalerPhone record")
                tag, _, length = struct.unpack_from("<III", data, pos)
                pos += 12 + length
                if pos > end:
                    raise ValueError("invalid ScalerPhone record size")
                name = {0x47524E54: "GRNT", 0x54415247: "TARG", 0x4F524947: "ORIG"}.get(tag, hex(tag))
                records[name] = records.get(name, 0) + 1
            if pos != end:
                raise ValueError("unexpected data in ScalerPhone section")
        at = end
    if at != len(data):
        raise ValueError("unexpected co-save footer")
    return ess.stat().st_size, len(data), plugin_bytes, records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("saves", type=Path, nargs=2, metavar=("BEFORE.ess", "AFTER.ess"))
    args = parser.parse_args()
    measured = [summarize(path) for path in args.saves]
    for path, (ess, skse, plugin, records) in zip(args.saves, measured):
        print(f"{path.name}: ESS {ess}, SKSE {skse}, ScalerPhone block {plugin} bytes; {records or 'no records'}")
    print("After minus before (ESS, SKSE, ScalerPhone bytes):",
          *(after - before for before, after in zip(measured[0][:3], measured[1][:3])))


if __name__ == "__main__":
    main()
