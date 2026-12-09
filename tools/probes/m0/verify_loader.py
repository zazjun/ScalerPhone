"""Check ScalerPhone's Windows loader and query gates outside Skyrim."""
import ctypes
import os
from pathlib import Path
import sys


def packed(major, minor, patch, build=0):
    return (major << 24) | (minor << 16) | (patch << 4) | build


class QueryInput(ctypes.Structure):
    _fields_ = [
        ("skse", ctypes.c_uint32),
        ("runtime", ctypes.c_uint32),
        ("editor_version", ctypes.c_uint32),
        ("is_editor", ctypes.c_uint32),
    ]


class PluginInfo(ctypes.Structure):
    _fields_ = [
        ("info_version", ctypes.c_uint32),
        ("name", ctypes.c_char_p),
        ("version", ctypes.c_uint32),
    ]


def main():
    dll = ctypes.CDLL(str(Path(sys.argv[1]).resolve(strict=True)))
    query = dll.SKSEPlugin_Query
    query.argtypes = (ctypes.POINTER(QueryInput), ctypes.POINTER(PluginInfo))
    query.restype = ctypes.c_bool
    load = dll.SKSEPlugin_Load
    load.argtypes = (ctypes.POINTER(QueryInput),)
    load.restype = ctypes.c_bool
    version = packed(2, 0, 20)
    se = packed(1, 5, 97)
    checks = [
        ("SE 1.5.97 / SKSE 2.0.20", QueryInput(version, se, 0, 0), True),
        ("SE wrong SKSE", QueryInput(packed(2, 0, 19), se, 0, 0), False),
        ("editor", QueryInput(version, se, 0, 1), False),
        ("AE 1.6.640", QueryInput(version, packed(1, 6, 640), 0, 0), False),
        ("AE 1.6.1170", QueryInput(version, packed(1, 6, 1170), 0, 0), False),
        ("AE 1.7.104", QueryInput(version, packed(1, 7, 104), 0, 0), False),
    ]
    for label, fixture, expected in checks:
        info = PluginInfo()
        if query(ctypes.byref(fixture), ctypes.byref(info)) != expected:
            raise RuntimeError(f"Unexpected Query result: {label}")
        if (info.info_version, info.name, info.version) != (1, b"ScalerPhone", packed(0, 0, 1)):
            raise RuntimeError(f"Unexpected plugin identity: {label}")
        print(f"PASS Query {label}: {'accept' if expected else 'reject'}")

    os.environ.pop("SCALERPHONE_M0_LOG_DIR", None)
    if load(ctypes.byref(checks[0][1])):
        raise RuntimeError("Unexpected Load success without an opted-in log directory")
    print("PASS Load gate with no M0 log directory")


if __name__ == "__main__":
    main()
