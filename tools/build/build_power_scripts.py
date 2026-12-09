"""Compile and verify the Skyrim Papyrus bridge for Size Scaler."""

import argparse
import os
from pathlib import Path
import struct
import subprocess
import sys

REPO = Path(__file__).resolve().parents[2]
ROOT = Path(os.environ.get("SCALER_WORKSPACE", REPO.parents[1]))
SOURCE = REPO / "src/integration/papyrus"
sys.path.insert(0, str(ROOT / "scripts"))
from verify_size_spell_pex import parse


def normalize(path, source):
    data = path.read_bytes()
    offset = 16
    for _ in range(3):
        length, = struct.unpack_from(">H", data, offset)
        offset += 2 + length
    name = source.encode("ascii")
    # Use only the source basename and omit Caprica's machine, user and timestamp.
    path.write_bytes(data[:8] + bytes(8) + struct.pack(">H", len(name)) + name + bytes(4) + data[offset:])
    parse(path, normalize=True)
    script, = parse(path)
    return script


def build(output):
    build_dir = ROOT / "work/ScalerPhone/power-scripts"
    build_dir.mkdir(parents=True, exist_ok=True)
    imports = ROOT / "work/spell-prototype/imports"
    subprocess.run([
        str(ROOT / "work/tools/caprica/Caprica.exe"), "--ignorecwd", "--game", "skyrim",
        "--import", str(imports), "--flags", str(imports / "TESV_Papyrus_Flags.flg"),
        "--output", str(build_dir), "--dump-asm", str(SOURCE),
    ], check=True)
    output.mkdir(parents=True, exist_ok=True)
    scripts = {}
    for name in ("ScalerPhonePowerEffect", "ScalerPhoneNative"):
        path = output / (name + ".pex")
        path.write_bytes((build_dir / path.name).read_bytes())
        scripts[name] = normalize(path, name + ".psc")

    effect = scripts["ScalerPhonePowerEffect"]
    assert effect["name"] == "ScalerPhonePowerEffect" and effect["parent"].lower() == "activemagiceffect"
    start, = (function for function in effect["functions"] if function["name"] == "OnEffectStart")
    assert start["parameters"] == [("akTarget", "actor"), ("akCaster", "actor")]
    native = scripts["ScalerPhoneNative"]
    assert native["name"] == "ScalerPhoneNative"
    toggle, = (function for function in native["functions"] if function["name"] == "RequestToggle")
    assert toggle["flags"] == 3 and toggle["parameters"] == [("akCaster", "actor"), ("akTarget", "actor")]
    assembly = (build_dir / "ScalerPhonePowerEffect.pas").read_text(encoding="utf-8").lower()
    assert assembly.index("callstatic scalerphonenative requesttoggle ::nonevar akcaster aktarget") < assembly.index("callmethod dispel self")
    print("PASS Skyrim PEX: effect start calls the player power native, then dispels")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scripts_directory", type=Path)
    build(parser.parse_args().scripts_directory.resolve())
