"""Verify Windows exports and startup prerequisites without calling the Skyrim ABI."""

import argparse
import ctypes
import os
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "probes/m0"))
from verify_loader import PluginInfo, QueryInput, packed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("empty_dir", type=Path)
    parser.add_argument("--ae-probe", action="store_true", help="Label the build as the read-only AE probe")
    args = parser.parse_args()
    dll = ctypes.CDLL(str(args.dll.resolve(strict=True)))
    clean = args.empty_dir.resolve(strict=True)
    assert clean.is_dir() and not any(clean.iterdir()), "Pass an existing empty scratch directory"
    query = dll.SKSEPlugin_Query
    query.argtypes = (ctypes.POINTER(QueryInput), ctypes.POINTER(PluginInfo))
    query.restype = ctypes.c_bool
    load = dll.SKSEPlugin_Load
    load.argtypes = (ctypes.POINTER(QueryInput),)
    load.restype = ctypes.c_bool
    environment = ctypes.WinDLL("kernel32", use_last_error=True).SetEnvironmentVariableW
    environment.argtypes = (ctypes.c_wchar_p, ctypes.c_wchar_p)
    environment.restype = ctypes.c_int

    skse = packed(2, 0, 20)
    runtime = packed(1, 5, 97)
    ae_runtime = packed(1, 6, 1170)
    ae = QueryInput(packed(2, 2, 6), ae_runtime, 0, 0)
    # CommonLib's PluginVersionData::compatibleVersions starts at 0x30C.
    version_export = (ctypes.c_ubyte * (0x30C + 16 * 4)).in_dll(dll, "SKSEPlugin_Version")
    expected_version = packed(1, 0, 0, 0)
    assert ctypes.c_uint32.from_buffer(version_export, 4).value == expected_version, "incorrect SKSE version export"
    declared = (ctypes.c_uint32 * 16).from_buffer(version_export, 0x30C)
    advertised = [runtime, ae_runtime]
    assert list(declared) == advertised + [0] * (16 - len(advertised)), "advertised runtimes must agree with Query"
    assert version_export[0x304] & 1, "export must set noStructUse"
    variant = "AE probe" if args.ae_probe else "production"
    print(f"PASS {variant} v1.0.0 export advertises SE 1.5.97 and AE 1.6.1170 with noStructUse")
    supported = QueryInput(skse, runtime, 0, 0)
    checks = [
        ("SE 1.5.97 and SKSE 2.0.20", supported, True),
        ("AE 1.6.1170 and SKSE 2.2.6", ae, True),
        ("SE 1.5.97 and SKSE 2.0.19", QueryInput(packed(2, 0, 19), runtime, 0, 0), False),
        ("SE 1.5.97 and mismatched SKSE 2.0.21", QueryInput(packed(2, 0, 21), runtime, 0, 0), False),
        ("AE 1.6.1170 and SKSE 2.2.5", QueryInput(packed(2, 2, 5), ae_runtime, 0, 0), False),
        ("AE 1.6.1170 and SKSE 2.2.7", QueryInput(packed(2, 2, 7), ae_runtime, 0, 0), False),
        ("SE editor", QueryInput(skse, runtime, 0, 1), False),
        ("AE editor", QueryInput(ae.skse, ae_runtime, 0, 1), False),
        ("AE 1.6.640", QueryInput(packed(2, 2, 3), packed(1, 6, 640), 0, 0), False),
    ]
    for label, probe, expected in checks:
        info = PluginInfo()
        assert query(ctypes.byref(probe), ctypes.byref(info)) == expected, label
        assert (info.info_version, info.name, info.version) == (1, b"ScalerPhone", expected_version), label
        print(f"PASS Query {label}: {'accept' if expected else 'reject'}")
    assert not query(None, ctypes.byref(PluginInfo()))
    assert not query(ctypes.byref(supported), None)
    assert not query(None, None) and not load(None)
    print("PASS Query and Load reject null interfaces")

    key = "SCALERPHONE_LOG_DIR"
    original = os.environ.get(key)
    cwd = Path.cwd()
    try:
        os.chdir(clean)
        for label, value in (
            ("with no log override", None),
            ("with a relative override", "."),
            ("with a nonexistent override", str(clean / "missing")),
            ("with an existing absolute override", str(clean)),
        ):
            if not environment(key, value):
                raise ctypes.WinError(ctypes.get_last_error())
            for filename, probe in (
                ("version-1-5-97-0.bin", supported),
                ("versionlib-1-6-1170-0.bin", ae),
            ):
                case = f"missing {filename} {label}"
                assert not load(ctypes.byref(probe)), case
                assert not any(clean.iterdir()), case
                print(f"PASS Load rejects {case}")
    finally:
        os.chdir(cwd)
        environment(key, original)


if __name__ == "__main__":
    main()
