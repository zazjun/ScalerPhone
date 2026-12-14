"""Verify Windows exports and startup prerequisites without calling the Skyrim ABI."""

import argparse
import ctypes
import os
from pathlib import Path
import sys
import tempfile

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
    skse = packed(2, 0, 20)
    runtime = packed(1, 5, 97)
    ae_runtime = packed(1, 6, 1170)
    ae = QueryInput(packed(2, 2, 6), ae_runtime, 0, 0)
    # CommonLib's PluginVersionData::compatibleVersions starts at 0x30C.
    version_export = (ctypes.c_ubyte * (0x30C + 16 * 4)).in_dll(dll, "SKSEPlugin_Version")
    expected_version = packed(1, 0, 2, 0)
    assert ctypes.c_uint32.from_buffer(version_export, 4).value == expected_version, "incorrect SKSE version export"
    declared = (ctypes.c_uint32 * 16).from_buffer(version_export, 0x30C)
    advertised = [runtime, ae_runtime]
    assert list(declared) == advertised + [0] * (16 - len(advertised)), "advertised runtimes must agree with Query"
    assert version_export[0x304] & 1, "export must set noStructUse"
    variant = "AE probe" if args.ae_probe else "production"
    print(f"PASS {variant} v1.0.2 export advertises SE 1.5.97 and AE 1.6.1170 with noStructUse")
    supported = QueryInput(skse, runtime, 0, 0)
    # Keep negative checks entirely separate from a real Data tree. This is
    # not a simulated successful load: accepted tuples stop at the AL gate.
    checks = [
        *[(f"SE 1.5.97 + 2.0.{p}", QueryInput(packed(2, 0, p), runtime, 0, 0),
           p in (18, 19, 20)) for p in range(16, 22)],
        *[(f"AE 1.6.1170 + 2.2.{p}", QueryInput(packed(2, 2, p), ae_runtime, 0, 0),
           p in (6, 8)) for p in range(5, 10)],
        ("SE editor", QueryInput(skse, runtime, 0, 1), False),
        ("AE editor", QueryInput(ae.skse, ae_runtime, 0, 1), False),
        ("AE 1.6.640", QueryInput(ae.skse, packed(1, 6, 640), 0, 0), False),
        ("AE 1.6.1179", QueryInput(ae.skse, packed(1, 6, 1179), 0, 0), False),
        ("GOG suffix", QueryInput(ae.skse, packed(1, 6, 1170, 1), 0, 0), False),
        ("VR", QueryInput(skse, packed(1, 4, 15), 0, 0), False),
        ("SE with AE SKSE", QueryInput(ae.skse, runtime, 0, 0), False),
        ("AE with SE SKSE", QueryInput(skse, ae_runtime, 0, 0), False),
        ("SKSE suffix", QueryInput(packed(2, 2, 8, 1), ae_runtime, 0, 0), False),
    ]
    key = "SCALERPHONE_LOG_DIR"
    previous = os.environ.get(key)
    cwd = Path.cwd()
    try:
        with tempfile.TemporaryDirectory(dir=clean) as scratch:
            folder = Path(scratch)
            os.environ[key] = str(folder)
            os.chdir(folder)
            log = folder / "ScalerPhone-startup.log"
            try:
                for label, probe, accepted in checks:
                    info = PluginInfo()
                    size = log.stat().st_size if log.exists() else 0
                    assert query(ctypes.byref(probe), ctypes.byref(info)) == accepted, label
                    assert (info.info_version, info.name, info.version) == (1, b"ScalerPhone", expected_version), label
                    assert not load(ctypes.byref(probe)), label
                    lines = log.read_bytes()[size:].decode("ascii").splitlines()
                    assert len(lines) == (1 if accepted else 2), label
                    stage = "Load/AddressLibrary" if accepted else "Query"
                    assert all(f"stage={stage} " in line and "ScalerPhone 1.0.2 " in line for line in lines), label
                    if accepted:
                        assert "file missing" in lines[-1]
                        assert f"SKSE=2.{(probe.skse >> 16) & 255}.{(probe.skse >> 4) & 4095}.0 " in lines[-1]
                    if label.endswith("2.2.7"):
                        assert "update SKSE to 2.2.8" in lines[-1]
                    print(f"PASS {label}: Query={accepted}; Load=false; {lines[-1]}")
                assert not query(None, ctypes.byref(PluginInfo()))
                assert not query(ctypes.byref(supported), None)
                assert not query(None, None) and not load(None)
                assert set(folder.iterdir()) == {log}
                plugins = folder / "Data" / "SKSE" / "Plugins"
                plugins.mkdir(parents=True)
                for probe, filename in ((supported, "version-1-5-97-0.bin"),
                                        (ae, "versionlib-1-6-1170-0.bin"),
                                        (QueryInput(packed(2, 2, 8), ae_runtime, 0, 0), "versionlib-1-6-1170-0.bin")):
                    (plugins / filename).write_bytes(bytes(64))
                    before = log.stat().st_size
                    assert not load(ctypes.byref(probe))
                    assert b"format invalid" in log.read_bytes()[before:]
                print("PASS null inputs and bad database guards")
                for value in (None, ".", str(folder / "missing")):
                    if value is None:
                        os.environ.pop(key, None)
                    else:
                        os.environ[key] = value
                    before = log.stat().st_size
                    assert not load(ctypes.byref(ae))
                    assert log.stat().st_size == before
                assert not (folder / "missing").exists()
                assert not (folder / "ScalerPhone.log").exists()
                print("PASS invalid log overrides do not change the decision or create the main log")
            finally:
                os.chdir(cwd)
    finally:
        if previous is None:
            os.environ.pop(key, None)
        else:
            os.environ[key] = previous


if __name__ == "__main__":
    main()
