"""Extract the local Skyrim SE reference skeletons and locomotion used by author_grip.py."""

import argparse
from pathlib import Path
import struct


def decode_lz4_block(block):
    result = bytearray()
    offset = 0

    def length(value):
        nonlocal offset
        if value == 15:
            while True:
                part = block[offset]
                offset += 1
                value += part
                if part != 255:
                    break
        return value

    while offset < len(block):
        token = block[offset]
        offset += 1
        literals = length(token >> 4)
        result.extend(block[offset:offset + literals])
        offset += literals
        if offset == len(block):
            break
        distance, = struct.unpack_from("<H", block, offset)
        offset += 2
        if not 0 < distance <= len(result):
            raise ValueError("Invalid LZ4 match distance")
        for _ in range(length(token & 15) + 4):
            result.append(result[-distance])
    return result


def decode_lz4_frame(data):
    expected, = struct.unpack_from("<I", data)
    if data[4:9] != bytes.fromhex("04224d1860"):
        raise ValueError("Expected an independent-block Skyrim SE LZ4 frame")
    offset = 11
    result = bytearray()
    while True:
        size, = struct.unpack_from("<I", data, offset)
        offset += 4
        if size == 0:
            break
        end = offset + (size & 0x7FFFFFFF)
        part = data[offset:end]
        result.extend(part if size & 0x80000000 else decode_lz4_block(part))
        offset = end
    if len(result) != expected:
        raise ValueError("Unexpected Skyrim SE member size")
    return result


def clips_for(first_person):
    directions = ("forward", "backward", "left", "right", "forwardleft", "forwardright", "backwardleft", "backwardright")
    names = ["1hm_idle.hkx", "dw1hm1hmidle.hkx"]
    names += [f"1hm_{gait}{direction}.hkx" for gait in ("walk", "run") for direction in directions]
    if first_person:
        names += [f"{prefix}_1stp_{gait}.hkx" for prefix in ("1hm", "1hmlefthand") for gait in ("walk", "run")]
    return names


def extract(archive, output):
    data = archive.read_bytes()
    magic, version, header, flags, folders, files, _, names_size, _ = struct.unpack_from("<4s8I", data)
    if (magic, version) != (b"BSA\0", 105) or flags & 0x103 != 3:
        raise ValueError("Expected the Skyrim SE animation archive with file and folder names")
    records = []
    for index in range(folders):
        _, count, _, stored = struct.unpack_from("<QIIQ", data, header + index * 24)
        offset = stored - names_size
        name_size = data[offset]
        folder = data[offset + 1:offset + name_size].decode().lower()
        offset += 1 + name_size
        for number in range(count):
            _, size, position = struct.unpack_from("<QII", data, offset + number * 16)
            records.append((folder, size, position))
        end = offset + count * 16
    names = data[end:end + names_size].split(b"\0")
    if len(records) != files or len(names) != files + 1:
        raise ValueError("Invalid BSA folder or member table")

    character = r"meshes\actors\character"
    wanted = {}
    for view, base, skeleton in (
        ("1p", character + r"\_1stperson", r"characterassets\skeletonfirst.hkx"),
        ("3p", character, r"character assets\skeleton.hkx"),
    ):
        wanted[base + "\\" + skeleton] = output / view / skeleton.split("\\")[-1]
        for name in clips_for(view == "1p"):
            wanted[base + r"\animations" + "\\" + name] = output / view / name
    for encoded, (folder, size, position) in zip(names, records):
        logical_path = folder + "\\" + encoded.decode().lower()
        destination = wanted.pop(logical_path, None)
        if destination is None:
            continue
        payload = data[position:position + (size & 0x3FFFFFFF)]
        if bool(flags & 4) != bool(size & (1 << 30)):
            payload = decode_lz4_frame(payload)
        if payload[:8] != bytes.fromhex("57e0e05710c0c010") or payload[0x10] != 8:
            raise ValueError(f"Not a 64-bit HKX member: {logical_path}")
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_bytes(payload)
    if wanted:
        raise FileNotFoundError(", ".join(wanted))
    print("PASS 42 Skyrim SE reference HKX files extracted")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("output", type=Path)
    options = parser.parse_args()
    extract(options.archive, options.output)
