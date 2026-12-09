"""Read calibration samples from Skyrim.esm without loading or editing the game."""
import hashlib
import os
from pathlib import Path
import struct
import sys

REPO = Path(__file__).resolve().parents[3]
WORKSPACE = Path(os.environ.get("SCALER_WORKSPACE", REPO.parents[1]))
sys.path.insert(0, str(WORKSPACE / "scripts"))
from skyrim_plugin_records import records


def main():
    path = Path(sys.argv[1])
    with path.open("rb") as source:
        print("Skyrim.esm SHA256", hashlib.file_digest(source, "sha256").hexdigest().upper())
    races = {0x13746, 0x13743, 0x13741}
    actors = {0x7, 0xA2C8E, 0x1C197, 0x1E7D7}
    for tag, form, _, fields in records(path):
        if tag == "RACE" and form in races:
            data = dict(fields)
            male, female = struct.unpack_from("<2f", data["DATA"], 16)
            print(f"{tag} {form:08X} {data['EDID'].rstrip(bytes(1)).decode()} male={male:.5f} female={female:.5f}")
        elif tag == "NPC_" and form in actors:
            data = dict(fields)
            height, = struct.unpack("<f", data["NAM6"])
            race, = struct.unpack("<I", data["RNAM"])
            sex = "female" if data["ACBS"][0] & 1 else "male"
            print(f"{tag} {form:08X} {data['EDID'].rstrip(bytes(1)).decode()} sex={sex} race={race:08X} NAM6={height:.5f}")
        elif tag == "ACHR":
            data = dict(fields)
            if "NAME" in data and len(data["NAME"]) == 4:
                base, = struct.unpack("<I", data["NAME"])
                if base in actors:
                    scale, = struct.unpack("<f", data["XSCL"]) if "XSCL" in data else (1.0,)
                    print(f"{tag} {form:08X} base={base:08X} XSCL={scale:.5f} stored={'XSCL' in data}")


if __name__ == "__main__":
    main()
