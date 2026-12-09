"""Audit Address Library IDs, PE metadata, and plaintext SE signatures without loading Skyrim."""

import argparse
import ctypes
from ctypes import wintypes
from hashlib import sha256
from pathlib import Path
import re
import struct


SE_IDS = {"SetScale": 19239, "PollInputDevices": 67315, "MousePoll": 67491,
          "DirectInputRead": 67375, "HUDMenuVtable": 268816, "MouseVtable": 285450,
          "MainDrawCaller": 35559, "MainDrawTarget": 35560, "BSRenderManagerSingleton": 524907}
AE_IDS = {"SetScale": 19665, "PollInputDevices": 68617, "InputDispatcher": 68655,
          "MousePoll": 68802, "DirectInputRead": 68677, "HUDMenuVtable": 215362,
          "HUDProcessMessage": 51612, "MouseVtable": 236810, "MainDrawCaller": 36558, "MainDrawTarget": 36559,
          "BSRenderManagerSingleton": 411393}
SE = (1, 5, 97, 0)
AE_1170 = (1, 6, 1170, 0)
AE_CANDIDATES = {(1, 6, 640, 0), AE_1170}
RENDER_SINGLETON_RVAS = {SE: 0x3028490, AE_1170: 0x32887C0}
AE_1170_RANGES = {
    "SetScale": (0x2E0A10, 0x4F), "PollInputDevices": (0xCD8F40, 0xC9),
    "InputDispatcher": (0xCD9E00, 0x29E), "MousePoll": (0xCDE920, 0x3A),
    "DirectInputRead": (0xCDA670, 0x71), "HUDProcessMessage": (0x91CE90, 0x18C4),
    "MainDrawCaller": (0x644360, 0x147), "MainDrawTarget": (0x6444B0, 0xAA2),
}


def address_map(data):
    file_format, *version, name_length = struct.unpack_from("<6I", data)
    if file_format not in (1, 2) or name_length > 512:
        raise ValueError("unsupported Address Library header")
    pointer_size, count = struct.unpack_from("<2I", data, 24 + name_length)
    if pointer_size != 8 or count > len(data) or count > 2_000_000:
        raise ValueError("invalid Address Library dimensions")
    at = 32 + name_length

    def read(code):
        nonlocal at
        value, = struct.unpack_from("<" + code, data, at)
        at += struct.calcsize("<" + code)
        return value

    def unpack(kind, previous):
        if kind == 1:
            return previous + 1
        value = read({0: "Q", 2: "B", 3: "B", 4: "H", 5: "H", 6: "H", 7: "I"}[kind])
        if kind in (2, 4):
            return previous + value
        if kind in (3, 5):
            return previous - value
        return value

    version = tuple(version)
    if version not in {*AE_CANDIDATES, SE}:
        raise ValueError(f"no ScalerPhone audit profile for {version}")
    ids = SE_IDS if version == SE else AE_IDS
    if version not in RENDER_SINGLETON_RVAS:
        ids = {name: number for name, number in ids.items() if name != "BSRenderManagerSingleton"}
    selected = {}
    form = offset = 0
    for _ in range(count):
        tag = read("B")
        form = unpack(tag & 15, form)
        scaled = tag & 128
        offset = unpack((tag >> 4) & 7, offset // 8 if scaled else offset)
        if scaled:
            offset *= 8
        if form in ids.values():
            selected[form] = offset
    if at != len(data):
        raise ValueError("unexpected data following Address Library records")
    return version, {name: selected.get(number) for name, number in ids.items()}


class PeImage:
    def __init__(self, data):
        self.data = data
        pe, = struct.unpack_from("<I", data, 0x3C)
        if data[:2] != b"MZ" or data[pe:pe + 4] != b"PE\0\0":
            raise ValueError("invalid PE signature")
        machine, section_count = struct.unpack_from("<HH", data, pe + 4)
        optional_size, = struct.unpack_from("<H", data, pe + 20)
        optional = pe + 24
        magic, = struct.unpack_from("<H", data, optional)
        if machine != 0x8664 or magic != 0x20B or optional_size < 144:
            raise ValueError("expected an x64 PE32+ executable with an exception directory")
        self.base, = struct.unpack_from("<Q", data, optional + 24)
        self.optional = optional
        self.optional_size = optional_size
        self.sections = {}
        for index in range(section_count):
            section = optional + optional_size + 40 * index
            name, _, virtual, raw_size, raw = struct.unpack_from("<8s4I", data, section)
            flags, = struct.unpack_from("<I", data, section + 36)
            self.sections[name.rstrip(b"\0")] = (virtual, raw_size, raw, flags)

    def data_directory(self, index):
        entry = 112 + index * 8
        count, = struct.unpack_from("<I", self.data, self.optional + 108)
        if index >= count or entry + 8 > self.optional_size:
            raise ValueError(f"missing PE data directory {index}")
        return struct.unpack_from("<2I", self.data, self.optional + entry)

    def read(self, rva, count, *, executable=False, section=None):
        for name, (virtual, raw_size, raw, flags) in self.sections.items():
            if virtual <= rva and rva + count <= virtual + raw_size:
                start = raw + rva - virtual
                if (start + count > len(self.data) or (executable and not flags & 0x20000000)
                        or (section is not None and section != name)):
                    raise ValueError(f"invalid section for RVA {rva:#x}")
                return self.data[start:start + count]
        raise ValueError(f"unmapped RVA {rva:#x}")

    def vtable_target(self, table, slot):
        method, = struct.unpack("<Q", self.read(table + slot * 8, 8, section=b".rdata"))
        return method - self.base

    def function_ranges(self):
        rva, size = self.data_directory(3)
        if not rva or not size or size % 12:
            raise ValueError("invalid PE exception directory")
        pdata = self.read(rva, size, section=b".pdata")
        return {start: end for start, end, _ in struct.iter_unpack("<3I", pdata) if end > start}


def audit_packed_image(image, version, candidates):
    if version == AE_1170 and (
        candidates["HUDMenuVtable"] != 0x18F7EA8 or candidates["MouseVtable"] != 0x19A4D30
    ):
        raise ValueError("AE 1.6.1170 vtable RVA mismatch")
    expected_hud = 0x87D580 if version == SE else candidates["HUDProcessMessage"]
    for table, slot, target in (
        ("HUDMenuVtable", 4, expected_hud),
        ("MouseVtable", 2, candidates["MousePoll"]),
    ):
        actual = image.vtable_target(candidates[table], slot)
        if actual != target:
            raise ValueError(f"{table}[{slot}] targets {actual:#x}, expected {target:#x}")
        print(f"PASS .rdata {table}[{slot}] -> RVA {actual:#x}")

    ranges = image.function_ranges()
    for name, start in {**candidates, "HUDProcessMessage": expected_hud}.items():
        if name.endswith(("Vtable", "Singleton")):
            continue
        end = ranges.get(start)
        if end is None:
            raise ValueError(f"{name}: no .pdata function starting at {start:#x}")
        size = end - start
        if version == AE_1170 and (start, size) != AE_1170_RANGES[name]:
            raise ValueError(f"{name}: unexpected .pdata RVA {start:#x}, size {size:#x}")
        print(f"PASS .pdata {name}: [{start:#x}, {end:#x}), size {size:#x}")


def executable_version(path):
    version = ctypes.WinDLL("version", use_last_error=True)
    size_of = version.GetFileVersionInfoSizeW
    size_of.argtypes = (wintypes.LPCWSTR, wintypes.LPDWORD)
    size_of.restype = wintypes.DWORD
    read = version.GetFileVersionInfoW
    read.argtypes = (wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID)
    query = version.VerQueryValueW
    query.argtypes = (wintypes.LPCVOID, wintypes.LPCWSTR, ctypes.POINTER(wintypes.LPVOID), ctypes.POINTER(wintypes.UINT))
    name = str(path.resolve(strict=True))
    size = size_of(name, None)
    if not size:
        raise ValueError("executable lacks a Windows file version")
    data = ctypes.create_string_buffer(size)
    values, length = wintypes.LPVOID(), wintypes.UINT()
    if not read(name, 0, size, data) or not query(data, "\\", ctypes.byref(values), ctypes.byref(length)) or length.value < 16:
        raise ValueError("invalid executable version resource")
    signature, _, high, low = struct.unpack("<4I", ctypes.string_at(values, 16))
    if signature != 0xFEEF04BD:
        raise ValueError("invalid executable version signature")
    fixed = high >> 16, high & 0xFFFF, low >> 16, low & 0xFFFF
    # Bethesda's fixed resource can be 1.0.0.0 while the localized strings
    # carry the real runtime version used to identify the executable.
    translations = []
    if query(data, r"\VarFileInfo\Translation", ctypes.byref(values), ctypes.byref(length)):
        raw = ctypes.string_at(values, length.value)
        translations = [f"{lang:04x}{page:04x}" for lang, page in struct.iter_unpack("<HH", raw)]
    versions = set()
    for tag in translations:
        for field in ("FileVersion", "ProductVersion"):
            field_path = f"\\StringFileInfo\\{tag}\\{field}"
            if query(data, field_path, ctypes.byref(values), ctypes.byref(length)):
                version_text = ctypes.wstring_at(values, length.value).rstrip("\0").strip()
                if re.fullmatch(r"\d+(?:[.,]\s*\d+){3}", version_text):
                    versions.add(tuple(map(int, re.split(r"[.,]\s*", version_text))))
    if len(versions) > 1:
        raise ValueError("conflicting executable version strings")
    return next(iter(versions), fixed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("database", type=Path)
    parser.add_argument("--exe", type=Path)
    args = parser.parse_args()
    db = args.database.read_bytes()
    version, candidates = address_map(db)
    print(f"Address Library {'.'.join(map(str, version))}  SHA-256 {sha256(db).hexdigest()}")
    for name, rva in candidates.items():
        print(f"{name}: {hex(rva) if rva is not None else 'unresolved'}")
    if any(rva is None for rva in candidates.values()):
        raise ValueError("missing required Address Library IDs")
    manager = RENDER_SINGLETON_RVAS.get(version)
    if manager is not None:
        if candidates["BSRenderManagerSingleton"] != manager:
            raise ValueError(f"BSRenderManager singleton RVA mismatch, expected {manager:#x}")
        print("PASS BSRenderManager singleton Address Library RVA")
    if not args.exe:
        print("Database candidates only. Supply the matching Skyrim executable for binary checks.")
        return
    actual_version = executable_version(args.exe)
    if actual_version != version:
        raise ValueError(f"executable version {actual_version} differs from database version {version}")
    exe = args.exe.read_bytes()
    print(f"Skyrim executable SHA-256 {sha256(exe).hexdigest()}")
    image = PeImage(exe)
    if b".bind" in image.sections:
        print("SteamStub .bind detected. Auditing .rdata and .pdata only.")
        audit_packed_image(image, version, candidates)
        if version == AE_1170:
            print("AE 1.6.1170 offline .rdata/.pdata checks passed. The .text call-site signatures were "
                  "verified in memory via SCALERPHONE_AE_PROBE and locked in src/core/RuntimeProfile.h.")
        return
    if version != SE:
        for name, rva in candidates.items():
            code = not name.endswith(("Vtable", "Singleton"))
            preview = image.read(rva, 24, executable=code)
            print(f"{name} candidate bytes: {preview.hex(' ')}")
        print("Candidate section and version evidence only. AE call sites and ABI still need independent verification.")
        return
    for name, offset, expected in (
        ("SetScale", 0, "40 53 48 83 EC 50 48 8B D9 0F 29 74 24 40 48 8B 49 40 0F 28 F1"),
        ("PollInputDevices", 0x7B, "E8 D0 0C 00 00"),
        ("MousePoll", 0x5F, "E8 2C BD FF FF"),
        ("DirectInputRead", 0x5B, "48 8B CB FF 50 48"),
        ("MainDrawCaller", 0x11D, "E8 2E 00 00 00"),
    ):
        signature = bytes.fromhex(expected)
        actual = image.read(candidates[name] + offset, len(signature), executable=True)
        if actual != signature:
            raise ValueError(f"{name}: executable signature mismatch")
        print(f"PASS SE {name} signature")
    hud_rva = image.vtable_target(candidates["HUDMenuVtable"], 4)
    if hud_rva != 0x87D580 or image.read(hud_rva, 13, executable=True) != bytes.fromhex("40 55 53 56 57 41 54 41 55 41 56 41 57"):
        raise ValueError("HUDMenu::ProcessMessage signature mismatch")
    print("PASS SE HUDMenu::ProcessMessage slot and signature")
    print("Static byte checks only. The game and plugin were not started.")


if __name__ == "__main__":
    main()
