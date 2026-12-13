"""Check ScalerPhone INIs against the DLL's compiled string keys."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import sys


ROOT = Path(__file__).resolve().parents[2]
CATALOGS = ROOT / "distribution/ScalerPhone/Languages"
KEY_LINE = re.compile(r'SCALER_TEXT\(([a-z0-9_]+),\s*("(?:\\.|[^"\\])*")\)')
PLACEHOLDER = re.compile(r"\{([0-9]+)\}")


def builtin_english():
    strings = {}
    for number, line in enumerate((ROOT / "src/settings/LocalizationKeys.inc").read_text(encoding="ascii").splitlines(), 1):
        if not line or line.startswith("//"):
            continue
        match = KEY_LINE.fullmatch(line)
        if not match or match[1] in strings:
            raise ValueError(f"src/settings/LocalizationKeys.inc:{number}: invalid or duplicate key")
        strings[match[1]] = json.loads(match[2])
    if not strings:
        raise ValueError("The compiled English catalog is empty.")
    return strings


def load(path, official_name=None):
    raw = path.read_bytes()
    if len(raw) > 1 << 20:
        raise ValueError(f"{path}: file exceeds 1 MiB")
    if official_name is not None:
        if raw.startswith(b"\xef\xbb\xbf"):
            raise ValueError(f"{path}: official files must be UTF-8 without BOM")
        if b"\n" in raw.replace(b"\r\n", b"") or not raw.endswith(b"\r\n"):
            raise ValueError(f"{path}: official files must use CRLF")
    text = raw.decode("utf-8-sig")
    if any(ord(ch) < 32 and ch not in "\r\n\t" for ch in text):
        raise ValueError(f"{path}: invalid control character")

    sections = {}
    current = None
    for number, line in enumerate(text.split("\n"), 1):
        line = line.removesuffix("\r")
        stripped = line.strip(" \t")
        location = f"{path}:{number}"
        if "\r" in line:
            raise ValueError(f"{location}: unexpected carriage return")
        if not stripped or stripped.startswith(("#", ";")):
            continue
        if stripped.startswith("["):
            match = re.fullmatch(r"\[([^][\r\n]+)\]", stripped)
            if not match or not match[1].strip(" \t"):
                raise ValueError(f"{location}: malformed section header")
            current = match[1].strip(" \t")
            if current in sections:
                raise ValueError(f"{location}: duplicate section {current}")
            sections[current] = {}
            continue
        key, separator, value = line.partition("=")
        key = key.strip(" \t")
        if current is None or not separator or not key or any(ch in key for ch in " \t[]"):
            raise ValueError(f"{location}: malformed key/value line")
        if key in sections[current]:
            raise ValueError(f"{location}: duplicate key {key}")
        if len(value.encode("utf-8")) > 16384:
            raise ValueError(f"{location}: value exceeds 16 KiB")
        sections[current][key] = value

    name = sections.get("Language", {}).get("Name", "").strip(" \t")
    if not name or "Strings" not in sections:
        raise ValueError(f"{path}: expected [Language] Name and [Strings]")
    if official_name is not None and name != official_name:
        raise ValueError(f"{path}: expected Name={official_name}")
    return sections["Strings"]


def placeholders(value):
    remaining = PLACEHOLDER.sub("", value)
    if "{" in remaining or "}" in remaining:
        raise ValueError("malformed placeholder")
    return Counter(int(index) for index in PLACEHOLDER.findall(value))


def check(path, expected, name=None, allow_partial=False, check_values=False):
    strings = load(path, name)
    missing = sorted(expected.keys() - strings.keys())
    unknown = sorted(strings.keys() - expected.keys())
    errors = []
    if missing and not allow_partial:
        errors.append("missing keys: " + ", ".join(missing))
    if unknown:
        errors.append("unknown keys: " + ", ".join(unknown))
    for key in sorted(strings.keys() & expected.keys()):
        try:
            if placeholders(strings[key]) != placeholders(expected[key]):
                errors.append(f"{key}: placeholder counts differ from English")
            if check_values and strings[key] != expected[key]:
                errors.append(f"{key}: differs from compiled English")
        except ValueError as error:
            errors.append(f"{key}: {error}")
    if errors:
        raise ValueError(f"{path}\n  " + "\n  ".join(errors))
    print(f"PASS {path.name}: {len(strings)}/{len(expected)} keys, UTF-8, placeholders, no duplicates")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("translations", nargs="*", type=Path, help="also check these third-party INIs")
    parser.add_argument("--allow-partial", action="store_true", help="allow missing keys in third-party INIs")
    args = parser.parse_args()
    try:
        expected = builtin_english()
        check(CATALOGS / "en.ini", expected, "English", check_values=True)
        check(CATALOGS / "zh-CN.ini", expected, "简体中文")
        for translation in args.translations:
            check(translation, expected, allow_partial=args.allow_partial)
    except (OSError, ValueError) as error:
        print(f"FAIL {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
