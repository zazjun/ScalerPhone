"""Build or verify ScalerPhone ESPs from a read-only Skyrim.esm."""

import argparse
import os
from pathlib import Path
import struct
import sys
import zlib

REPO = Path(__file__).resolve().parents[3]
WORKSPACE = Path(os.environ.get("SCALER_WORKSPACE", REPO.parents[1]))
sys.path.insert(0, str(WORKSPACE / "scripts"))
from skyrim_plugin_records import records


HANDSET = 0x01000800
POWER = 0x01000801
EFFECT = 0x01000802
FIRST_PERSON_MODEL = 0x01000803
EITHER_HAND = 0x00013F44
VOICE = 0x00025BEE
PLACEHOLDER_WEAPON = 0x0001397E
WEAP_TYPE_DAGGER = 0x0001E713
DAGGER_ANIMATION_TYPE = 2
VANILLA_LESSER_POWER = 0x000AA01D
POWER_SCRIPT = b"ScalerPhonePowerEffect"
POWER_VMAD = struct.pack("<4H", 5, 2, 1, len(POWER_SCRIPT)) + POWER_SCRIPT + bytes(3)
HANDSET_DATA = (1999, 1.0, 0)
ESP_NAMES = ("ScalerPhone.esp", "ScalerPhone.espENG")
LOCALIZED_TEXT = {
    (HANDSET, "FULL"): ("体型控制手机", "Size Scaler Smartphone"),
    (HANDSET, "DESC"): ("使用 Size Scaler 特殊能力切换手机界面。",
                        "Use the Size Scaler power to toggle the phone interface."),
    (POWER, "FULL"): ("Size Scaler", "Size Scaler"),
    (POWER, "DESC"): ("持握手机时打开或关闭 Size Scaler 界面。",
                      "Open or close the Size Scaler interface while holding the phone."),
    (EFFECT, "FULL"): ("切换 Size Scaler 界面", "Toggle Size Scaler Interface"),
}


def z(value):
    return value.encode("utf-8") + b"\0"


def u32(value):
    return struct.pack("<I", value)


def record(tag, form, fields, flags=0):
    body = b"".join(key + struct.pack("<H", len(value)) + value for key, value in fields)
    return struct.pack("<4sIIIIHH", tag, len(body), flags, form, 0, 44, 0) + body


def group(tag, body):
    return struct.pack("<4sI4sIIHH", b"GRUP", 24 + len(body), tag, 0, 0, 0, 0) + body


def build(master, use_handset_model=False, use_power_script=False, third_person_fit=False,
          light=False, *, english=False):
    def localized(form, field):
        return z(LOCALIZED_TEXT[form, field][english])

    wanted = {EITHER_HAND, VOICE, PLACEHOLDER_WEAPON, VANILLA_LESSER_POWER, 0x00036BAD, WEAP_TYPE_DAGGER}
    stock = {form: (tag, dict(fields)) for tag, form, _, fields in records(master) if form in wanted}
    assert stock[EITHER_HAND][0] == stock[VOICE][0] == "EQUP"
    assert stock[EITHER_HAND][1]["EDID"] == z("EitherHand")
    assert stock[VOICE][1]["EDID"] == z("Voice")
    stock_type, dagger = stock[PLACEHOLDER_WEAPON]
    assert stock_type == "WEAP" and dagger["EDID"] == z("IronDagger")
    assert dagger["WNAM"] == u32(0x00036BAD) and stock[0x00036BAD][0] == "STAT"
    stock_type, dagger_keyword = stock[WEAP_TYPE_DAGGER]
    assert stock_type == "KYWD" and dagger_keyword["EDID"] == z("WeapTypeDagger")
    stock_type, night_eye = stock[VANILLA_LESSER_POWER]
    assert stock_type == "SPEL" and night_eye["ETYP"] == u32(VOICE)
    assert struct.unpack_from("<IfII", night_eye["SPIT"], 8) == (3, 0.5, 1, 0)

    animation = bytearray(dagger["DNAM"])
    assert len(animation) == 100 and animation[0] == DAGGER_ANIMATION_TYPE
    struct.pack_into("<f", animation, 8, 0.0)       # Reach
    struct.pack_into("<I", animation, 44, 0x1041)    # Player only, out of combat AI, non-hostile
    struct.pack_into("<3f", animation, 56, 0.0, 0.0, 0.0)
    struct.pack_into("<f", animation, 96, 0.0)       # Stagger
    first_person_bounds = struct.pack("<6h", -3, -2, -1, 3, 9, 1)
    bounds = dagger["OBND"]
    if use_handset_model:
        bounds = struct.pack("<6h", -3, -8, -1, 3, 3, 1) if third_person_fit else first_person_bounds
    third_person = z(r"ScalerPhone\Handset.nif") if use_handset_model else dagger["MODL"]
    first_person = u32(FIRST_PERSON_MODEL) if use_handset_model else dagger["WNAM"]
    weapon = record(b"WEAP", HANDSET, [
        (b"EDID", z("ScalerPhone_Handset")), (b"OBND", bounds),
        (b"FULL", localized(HANDSET, "FULL")), (b"MODL", third_person), (b"ETYP", u32(EITHER_HAND)),
        (b"KSIZ", u32(1)), (b"KWDA", u32(WEAP_TYPE_DAGGER)),
        (b"DESC", localized(HANDSET, "DESC")),
        (b"WNAM", first_person), (b"DATA", struct.pack("<IfH", *HANDSET_DATA)),
        (b"DNAM", animation), (b"CRDT", bytes(24)), (b"VNAM", u32(2)),
    ])

    # Inert self effect to give the lesser power an ordinary fire-and-forget cast.
    magic = bytearray(152)
    struct.pack_into("<I", magic, 0, 0x0C008C10 if use_power_script else 0x0C008E10)
    struct.pack_into("<ii", magic, 12, -1, -1)
    struct.pack_into("<Ii", magic, 64, 1, -1)        # Script archetype, no primary AV
    struct.pack_into("<IIi", magic, 80, 1, 0, -1)   # Fire and Forget, Self, no secondary AV
    struct.pack_into("<I", magic, 140, 2)           # Silent
    effect_fields = [(b"EDID", z("ScalerPhone_ToggleEffect"))]
    if use_power_script:
        effect_fields.append((b"VMAD", POWER_VMAD))
    effect = record(b"MGEF", EFFECT, effect_fields + [(b"FULL", localized(EFFECT, "FULL")), (b"DATA", magic)])
    power = record(b"SPEL", POWER, [
        (b"EDID", z("ScalerPhone_ToggleHUD")), (b"OBND", bytes(12)), (b"FULL", localized(POWER, "FULL")),
        (b"ETYP", u32(VOICE)), (b"DESC", localized(POWER, "DESC")),
        (b"SPIT", struct.pack("<IIIfIIffI", 0, 0x00200001, 3, 0.0, 1, 0, 0.0, 0.0, 0)),
        (b"EFID", u32(EFFECT)), (b"EFIT", struct.pack("<fII", 0.0, 0, int(use_power_script))),
    ])

    stat_group = b""
    if use_handset_model:
        stat_group = group(b"STAT", record(b"STAT", FIRST_PERSON_MODEL, [
            (b"EDID", z("ScalerPhone_FirstPerson")), (b"OBND", first_person_bounds),
            (b"MODL", z(r"ScalerPhone\Handset1stPerson.nif")), (b"DNAM", struct.pack("<fI", 90.0, 0)),
        ]))
    header = record(b"TES4", 0, [
        (b"HEDR", struct.pack("<fII", 1.7, 8, 0x804) if use_handset_model else struct.pack("<fII", 1.7, 6, 0x803)),
        (b"CNAM", z("ScalerPhone")),
        (b"MAST", z("Skyrim.esm")), (b"DATA", bytes(8)),
    ], flags=0x200 if light else 0)
    return header + group(b"MGEF", effect) + group(b"SPEL", power) + stat_group + group(b"WEAP", weapon)


def verify(path, use_handset_model=False, use_power_script=False, third_person_fit=False,
           light=False, *, check_assets=True):
    catalog = {(tag, form): (flags, fields) for tag, form, flags, fields in records(path)}
    expected = {("TES4", 0), ("MGEF", EFFECT), ("SPEL", POWER), ("WEAP", HANDSET)}
    if use_handset_model:
        expected.add(("STAT", FIRST_PERSON_MODEL))
    assert set(catalog) == expected
    assert all(flags == (0x200 if light and key == ("TES4", 0) else 0) for key, (flags, _) in catalog.items())
    _, header = catalog["TES4", 0]
    assert [data for key, data in header if key == "MAST"] == [b"Skyrim.esm\0"]
    assert struct.unpack("<fII", dict(header)["HEDR"])[1:] == ((8, 0x804) if use_handset_model else (6, 0x803))
    weapon = dict(catalog["WEAP", 0x01000800][1])
    assert weapon["EDID"] == b"ScalerPhone_Handset\0" and weapon["ETYP"] == bytes.fromhex("443f0100")
    assert struct.unpack("<IfH", weapon["DATA"]) == HANDSET_DATA, "handset DATA (value, weight, damage)"
    animation = weapon["DNAM"]
    assert len(animation) == 100 and animation[0] == DAGGER_ANIMATION_TYPE, "handset animation type must be Dagger"
    assert weapon["KSIZ"] == u32(1) and weapon["KWDA"] == u32(WEAP_TYPE_DAGGER), "handset keyword must be WeapTypeDagger"
    assert struct.unpack_from("<I", animation, 44) == (0x1041,)
    assert struct.unpack_from("<f", animation, 8) == struct.unpack_from("<f", animation, 96) == (0.0,)
    assert weapon["CRDT"] == bytes(24) and "EITM" not in weapon and "CNAM" not in weapon
    power = dict(catalog["SPEL", 0x01000801][1])
    assert power["EDID"] == b"ScalerPhone_ToggleHUD\0" and power["ETYP"] == bytes.fromhex("ee5b0200")
    assert struct.unpack("<IIIfIIffI", power["SPIT"]) == (0, 0x00200001, 3, 0.0, 1, 0, 0.0, 0.0, 0)
    assert power["EFID"] == bytes.fromhex("02080001")
    assert struct.unpack("<fII", power["EFIT"]) == (0.0, 0, int(use_power_script))
    effect = dict(catalog["MGEF", 0x01000802][1])
    assert set(effect) == ({"EDID", "FULL", "DATA", "VMAD"} if use_power_script else {"EDID", "FULL", "DATA"})
    assert len(effect["DATA"]) == 152
    if use_power_script:
        assert effect["VMAD"] == POWER_VMAD and not struct.unpack_from("<I", effect["DATA"])[0] & 0x200
        if check_assets:
            assert all((path.parent / "Scripts" / script).is_file()
                       for script in ("ScalerPhonePowerEffect.pex", "ScalerPhoneNative.pex"))
    assert struct.unpack_from("<IiII", effect["DATA"], 64) == (1, -1, 0, 0)
    assert struct.unpack_from("<IIi", effect["DATA"], 80) == (1, 0, -1)
    if use_handset_model:
        static = dict(catalog["STAT", FIRST_PERSON_MODEL][1])
        assert static["EDID"] == z("ScalerPhone_FirstPerson")
        assert struct.unpack("<6h", static["OBND"]) == (-3, -2, -1, 3, 9, 1)
        assert struct.unpack("<6h", weapon["OBND"]) == ((-3, -8, -1, 3, 3, 1) if third_person_fit else (-3, -2, -1, 3, 9, 1))
        assert static["MODL"] == z(r"ScalerPhone\Handset1stPerson.nif")
        assert weapon["MODL"] == z(r"ScalerPhone\Handset.nif") and weapon["WNAM"] == u32(FIRST_PERSON_MODEL)
        if check_assets:
            assert all((path.parent / "meshes" / model).is_file() for model in
                       ("ScalerPhone/Handset.nif", "ScalerPhone/Handset1stPerson.nif"))
    script = "with OnEffectStart bridge" if use_power_script else "without scripts"
    print(f"PASS {path.name}: Skyrim.esm only, {len(expected) - 1} additive forms, "
          f"dagger handset value 1999 / weight 1.0 / damage 0 / EitherHand, voice-slot lesser power {script}, "
          "no spell audiovisual FX")


def verify_dual(chinese, english):
    """Verify the two production ESPs, including headers omitted by the master reader."""
    if not __debug__:
        raise RuntimeError("ESP verification requires Python assertions enabled")

    layouts = []
    for language, path in enumerate((chinese, english)):
        try:
            verify(path, use_handset_model=True, use_power_script=True, third_person_fit=True,
                   check_assets=False)
            layout = []
            chunks = []
            seen_text = set()
            for tag, form, flags, fields in records(path):
                if len(dict(fields)) != len(fields):
                    raise ValueError(f"{tag} {form:08X} contains duplicate subrecords")
                tag_bytes = tag.encode("ascii")
                packed = record(tag_bytes, form, [(key.encode("ascii"), data) for key, data in fields], flags)
                chunks.append(packed if tag == "TES4" else group(tag_bytes, packed))

                normalized = []
                for key, data in fields:
                    text_key = (form, key)
                    if text_key in LOCALIZED_TEXT:
                        if data != z(LOCALIZED_TEXT[text_key][language]):
                            raise ValueError(f"{tag} {form:08X} {key} has unexpected display text")
                        seen_text.add(text_key)
                        data = z(LOCALIZED_TEXT[text_key][0])
                    normalized.append((key, data))
                layout.append((tag, form, flags, normalized))

            if seen_text != set(LOCALIZED_TEXT):
                raise ValueError("missing display text subrecord")
            if path.read_bytes() != b"".join(chunks):
                raise ValueError("unexpected record or group headers")
            if len(layout) != 5 or layout[0][:3] != ("TES4", 0, 0):
                raise ValueError("expected TES4 followed by four additive records")
            layouts.append(layout)
        except (AssertionError, KeyError, struct.error, UnicodeError, ValueError) as error:
            raise ValueError(f"{path}: {error or 'invalid ESP record data'}") from error

    if layouts[0] != layouts[1]:
        raise ValueError("ESP records differ outside the approved display text")
    differences = sum(chinese_text != english_text for chinese_text, english_text in LOCALIZED_TEXT.values())
    print(f"PASS dual ESP: {differences} differing FULL/DESC fields, "
          "all non-text fields (including binary DNAM and VMAD) and non-size headers match")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("master", type=Path, nargs="?")
    parser.add_argument("output", type=Path, nargs="?")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--dual", action="store_true", help="build and verify both production ESPs in output directory")
    mode.add_argument("--verify-dual", type=Path, metavar="DIRECTORY", help="verify the production ESP pair without writing")
    parser.add_argument("--handset-model", action="store_true", help="attach the generated M4 NIFs")
    parser.add_argument("--power-script", action="store_true", help="attach the 0.4.1 power effect bridge")
    parser.add_argument("--third-person-fit", action="store_true", help="use the 0.4.2 third-person model bounds")
    parser.add_argument("--light", action="store_true", help="ESL-flagged fixture for new test saves only")
    args = parser.parse_args()
    if (args.dual or args.verify_dual) and any((args.handset_model, args.power_script, args.third_person_fit, args.light)):
        parser.error("dual ESP modes use the normal production ESP options")
    try:
        if args.verify_dual:
            if args.master or args.output:
                parser.error("--verify-dual takes only the ESP directory")
            verify_dual(*(args.verify_dual / name for name in ESP_NAMES))
        else:
            if args.master is None or args.output is None:
                parser.error("master and output are required to build")
            if args.dual:
                args.output.mkdir(parents=True, exist_ok=True)
                paths = tuple(args.output / name for name in ESP_NAMES)
                for english, path in enumerate(paths):
                    path.write_bytes(build(args.master, use_handset_model=True, use_power_script=True,
                                           third_person_fit=True, english=bool(english)))
                verify_dual(*paths)
            else:
                if args.third_person_fit and not args.handset_model:
                    parser.error("--third-person-fit requires --handset-model")
                options = (args.handset_model, args.power_script, args.third_person_fit, args.light)
                args.output.write_bytes(build(args.master, *options))
                verify(args.output, *options)
    except (OSError, ValueError, RuntimeError, zlib.error) as error:
        parser.exit(1, f"error: {error}\n")
