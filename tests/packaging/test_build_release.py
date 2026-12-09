"""Exercise the packaging version gate against a current and a stale DLL."""
import argparse
from pathlib import Path
import sys

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools/packaging"))
sys.path.insert(0, str(REPO / "tools/verification"))

from audit_runtime import PeImage
from build_release import FULL, HOTFIX, VERSION, check_dll_version


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("current", type=Path)
    parser.add_argument("stale", type=Path)
    args = parser.parse_args()

    assert VERSION == "1.0.0"
    assert FULL == "Size_Scaler_Smartphone_v1.0.0_SE1597_AE161170_Full.zip"
    assert HOTFIX == "Size_Scaler_Smartphone_v0.6.11_to_v1.0.0_Hotfix.zip"
    print(f"PASS release archive names: {FULL}, {HOTFIX}", flush=True)
    check_dll_version(PeImage(args.current.read_bytes()))
    try:
        check_dll_version(PeImage(args.stale.read_bytes()))
    except ValueError as error:
        if not str(error).startswith(f"expected SKSEPlugin_Version {VERSION} (schema 1), found "):
            raise
        print(f"PASS release version gate accepts v{VERSION} and rejects stale input ({error})")
    else:
        raise AssertionError("release version gate accepted the stale DLL")


if __name__ == "__main__":
    main()
