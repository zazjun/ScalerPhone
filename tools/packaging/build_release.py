"""Assemble or verify the reproducible ScalerPhone MO2 release."""
import argparse
import os
import configparser
import hashlib
import json
from pathlib import Path
import struct
import sys
import uuid
import zipfile
import zlib

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools/verification"))
sys.path.insert(0, str(REPO / "tools/asset_pipeline/records"))
from audit_runtime import PeImage
from check_languages import builtin_english, check as check_language
from build_records import ESP_NAMES, verify_dual

WORKSPACE = Path(os.environ.get("SCALER_WORKSPACE", REPO.parent.parent))
OUTPUTS = WORKSPACE / "outputs" / "ScalerPhone"
VERSION = "1.0.0"
HOTFIX_BASE = "0.6.11"
ESP_STAGE = REPO / "assets/records/phase-b"
OUT_DIR = OUTPUTS / f"Release-v{VERSION}"
POWER_SCRIPTS = OUTPUTS / "M4e/GameTest-v0.6.9/Scripts"
DEFAULTS = "ScalerPhone.defaults.ini"
FULL = f"Size_Scaler_Smartphone_v{VERSION}_SE1597_AE161170_Full.zip"
HOTFIX = f"Size_Scaler_Smartphone_v{HOTFIX_BASE}_to_v{VERSION}_Hotfix.zip"
CHINESE = f"Size_Scaler_Smartphone_v{VERSION}_Chinese_ESP.zip"
SYMBOLS = f"Size_Scaler_Smartphone_v{VERSION}_DebugSymbols.zip"
PRIOR_FULL = OUTPUTS / f"Release-v{HOTFIX_BASE}" / f"Size_Scaler_Smartphone_v{HOTFIX_BASE}_SE1597_AE161170_Full.zip"
SUMS = "SHA256SUMS.txt"
HOTFIX_README = "Hotfix_README.md"
HOTFIX_ONLY = frozenset((HOTFIX_README, SUMS))
USER_GUIDE = "使用指南.md"
PLUGINS = "SKSE/Plugins"
USER_INI = f"{PLUGINS}/ScalerPhone/ScalerPhone.ini"
MESHES = "meshes/ScalerPhone"
OAR_1P = "meshes/actors/character/_1stperson/animations/OpenAnimationReplacer/ScalerPhone_Handheld_AnimationPack_v1"
OAR_3P = "meshes/actors/character/animations/OpenAnimationReplacer"
DAGGER_CONFIG_HANDS = {
    f"{OAR_1P}/1P_{side}_{pose}/config.json": side == "L"
    for side in ("L", "R") for pose in ("Idle", "Walk", "Run")
}
DAGGER_OAR_FILES = (
    f"{OAR_1P}/config.json",
    *DAGGER_CONFIG_HANDS,
    f"{OAR_1P}/1P_L_Idle/dw1hm1hmidle.hkx",
    f"{OAR_1P}/1P_R_Idle/1hm_idle.hkx",
    f"{OAR_1P}/1P_R_Idle/dw1hm1hmidle.hkx",
    *(f"{OAR_1P}/1P_{side}_{gait.title()}/{clip}_1stp_{gait}.hkx"
      for side, clip in (("L", "1hmlefthand"), ("R", "1hm")) for gait in ("walk", "run")),
)
TEXTURES = "textures/ScalerPhone"
SCREEN = f"{TEXTURES}/Screen.dds"
CHINESE_SCREEN = REPO / "assets/HandsetRedesign" / TEXTURES / "Screen.zh-CN.dds"
LANGUAGES = ("ScalerPhone/Languages/en.ini", "ScalerPhone/Languages/zh-CN.ini")
HUD = tuple(f"PrismaUI/views/ScalerPhone/{name}" for name in ("SizeScaler.html", "PhoneView.js", "PhonePresentation.js"))
HANDSETS = ("Handset.nif", "Handset1stPerson.nif")
REQUIRED_NOTICES = (
    "commonlibsse-ng-gts.txt", "fmt.txt", "GTS-Apache-2.0.txt",
    "rapidcsv.txt", "spdlog.txt", "xbyak.txt", "zlib.txt",
)
KEY_BINARIES = (
    f"{PLUGINS}/ScalerPhone.dll",
    "ScalerPhone.esp",
    *(f"{MESHES}/{name}" for name in HANDSETS),
    DEFAULTS,
    *LANGUAGES,
)
# The player archive ships the English plugin under the canonical name. The
# Chinese plugin travels as its own overlay so swapping languages never means
# renaming files inside a mod that MO2 has already deployed.
SHIPPED_PLUGIN = "ScalerPhone.esp"
SHIPPED_PLUGIN_SOURCE = "ScalerPhone.espENG"
CHINESE_PLUGIN = "ScalerPhone.esp"
CHINESE_README = "Chinese_ESP_README.md"
SYMBOLS_README = "DebugSymbols_README.md"
SYMBOLS_ENTRY = f"{PLUGINS}/ScalerPhone.pdb"


def pe_rsds(image):
    """Read the CodeView record referenced by the PE debug directory."""
    data = image.data
    debug_rva, debug_size = image.data_directory(6)
    if not debug_rva or not debug_size or debug_size % 28:
        raise ValueError("invalid PE debug directory")
    for _, _, _, _, kind, length, _, raw in struct.iter_unpack("<IIHHIIII", image.read(debug_rva, debug_size)):
        if kind == 2 and length >= 24 and raw and raw + length <= len(data) and data[raw:raw + 4] == b"RSDS":
            guid, age = struct.unpack_from("<16sI", data, raw + 4)
            return uuid.UUID(bytes_le=guid), age
    raise ValueError("missing PE CodeView RSDS record")


def check_dll_version(image):
    """Validate the named SKSE version data export without loading the DLL."""
    export_rva, export_size = image.data_directory(0)
    if not export_rva or export_size < 40:
        raise ValueError("invalid PE export directory")
    functions, names, addresses, name_addresses, ordinals = struct.unpack("<5I", image.read(export_rva + 20, 20))
    name = b"SKSEPlugin_Version\0"
    name_table = image.read(name_addresses, names * 4)
    for index, (name_rva,) in enumerate(struct.iter_unpack("<I", name_table)):
        if image.read(name_rva, len(name)) != name:
            continue
        ordinal, = struct.unpack("<H", image.read(ordinals + index * 2, 2))
        if ordinal >= functions:
            raise ValueError("invalid SKSEPlugin_Version export ordinal")
        version_rva, = struct.unpack("<I", image.read(addresses + ordinal * 4, 4))
        if export_rva <= version_rva < export_rva + export_size:
            raise ValueError("SKSEPlugin_Version must be a data export")
        schema, packed = struct.unpack("<II", image.read(version_rva, 8))
        parts = (packed >> 24, (packed >> 16) & 0xFF, (packed >> 4) & 0xFFF, packed & 0xF)
        version = ".".join(map(str, parts if parts[-1] else parts[:3]))
        if schema != 1 or version != VERSION:
            raise ValueError(f"expected SKSEPlugin_Version {VERSION} (schema 1), found {version} (schema {schema})")
        return
    raise ValueError("missing SKSEPlugin_Version data export")


def pdb_rsds(data):
    """Read GUID and Age from info stream 1 of a Microsoft MSF 7 PDB."""
    if not data.startswith(b"Microsoft C/C++ MSF 7.00\r\n\x1aDS\0\0\0"):
        raise ValueError("expected an MSF 7 PDB")
    block_size, _, block_count, directory_size, _, block_map = struct.unpack_from("<6I", data, 32)
    if (block_size not in (512, 1024, 2048, 4096, 8192, 16384, 32768)
            or block_count * block_size != len(data) or block_map >= block_count):
        raise ValueError("invalid PDB block layout")

    def blocks_for(size):
        return (size + block_size - 1) // block_size

    def read_blocks(indices):
        if any(index >= block_count for index in indices):
            raise ValueError("invalid PDB block index")
        return b"".join(data[index * block_size:(index + 1) * block_size] for index in indices)

    directory_blocks = blocks_for(directory_size)
    if not directory_blocks or directory_blocks * 4 > block_size:
        raise ValueError("invalid PDB stream directory size")
    block_indices = struct.unpack_from(f"<{directory_blocks}I", data, block_map * block_size)
    directory = read_blocks(block_indices)[:directory_size]
    stream_count, = struct.unpack_from("<I", directory)
    if not 2 <= stream_count <= (len(directory) - 4) // 4:
        raise ValueError("invalid PDB stream count")
    first_size, info_size = struct.unpack_from("<II", directory, 4)
    first_blocks = 0 if first_size == 0xFFFFFFFF else blocks_for(first_size)
    if not 28 <= info_size <= len(data):
        raise ValueError("missing PDB info stream")
    info_blocks = struct.unpack_from(
        f"<{blocks_for(info_size)}I", directory, (1 + stream_count + first_blocks) * 4
    )
    age, guid = struct.unpack_from("<I16s", read_blocks(info_blocks), 8)
    return uuid.UUID(bytes_le=guid), age


def sha256_stream(stream):
    digest = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        digest.update(block)
    return digest.hexdigest()


def sha256_file(path):
    with path.open("rb") as stream:
        return sha256_stream(stream)


def input_files(build_dir, esp_dir, scripts_dir=POWER_SCRIPTS):
    assets = REPO / "assets/HandsetRedesign"
    notices = REPO / "distribution/notices"
    return {
        f"{PLUGINS}/ScalerPhone.dll": build_dir / "ScalerPhone.dll",
        DEFAULTS: REPO / "distribution" / DEFAULTS,
        **{f"{MESHES}/{name}": assets / MESHES / name for name in HANDSETS},
        **{name: REPO / "assets/animations/1p_dagger" / name for name in DAGGER_OAR_FILES},
        USER_GUIDE: REPO / "docs/User_Guide.md",
        "LICENSE": REPO / "LICENSE",
        "NOTICE": REPO / "NOTICE",
        "Translation_Guide.md": REPO / "docs/Translation_Guide.md",
        "CHANGELOG.md": REPO / "CHANGELOG.md",
        "THIRD_PARTY_NOTICES.md": REPO / "THIRD_PARTY_NOTICES.md",
        "AI_DISCLOSURE.md": REPO / "AI_DISCLOSURE.md",
        **{name: REPO / "distribution" / name for name in LANGUAGES},
        SHIPPED_PLUGIN: esp_dir / SHIPPED_PLUGIN_SOURCE,
        **{f"Scripts/{name}": scripts_dir / name
           for name in ("ScalerPhoneNative.pex", "ScalerPhonePowerEffect.pex")},
        **{name: REPO / "src/ui/hud" / Path(name).name for name in HUD},
        **{f"{TEXTURES}/{name}": assets / TEXTURES / name
           for name in ("Case.dds", "Case_n.dds", "Flat_n.dds", "Screen.dds", "ScreenPreview.png")},
        **{f"Notices/{path.relative_to(notices).as_posix()}": path
           for path in notices.rglob("*") if path.is_file()},
        **{f"Notices/{name}": notices / name for name in REQUIRED_NOTICES},
        "Notices/HandsetRedesign.md": REPO / "docs/Handset_Asset_Notice.md",
        "README.md": REPO / "docs/Package_README.md",
    }


def verify_dagger_package(names, read_entry):
    user_ini = USER_INI.casefold()
    third_person = OAR_3P.casefold()
    for name in names:
        lower = name.rstrip("/").casefold()
        if lower in (user_ini, third_person) or lower.startswith(third_person + "/") or "staff" in lower and "/openanimationreplacer/" in lower:
            raise ValueError(f"forbidden release entry: {name}")

    missing = set(DAGGER_OAR_FILES) - set(names)
    if missing:
        raise ValueError(f"missing first-person Dagger OAR files: {sorted(missing)}")

    def reject_json_constant(value):
        raise ValueError(f"invalid JSON constant: {value}")

    for name in (f"{OAR_1P}/config.json", *DAGGER_CONFIG_HANDS):
        try:
            config = json.loads(read_entry(name).decode("utf-8"), parse_constant=reject_json_constant)
        except ValueError as error:
            raise ValueError(f"{name}: invalid UTF-8 JSON: {error}") from error
        if not isinstance(config, dict):
            raise ValueError(f"{name}: expected an OAR config object")
        if name not in DAGGER_CONFIG_HANDS:
            if config.get("name") != "ScalerPhone_Handheld_AnimationPack_v1":
                raise ValueError(f"{name}: expected ScalerPhone package metadata")
            continue
        conditions = config.get("conditions")
        if not isinstance(conditions, list):
            raise ValueError(f"{name}: expected a list of OAR conditions")
        equipped = [condition for condition in conditions
                    if isinstance(condition, dict) and condition.get("condition") == "IsEquipped"]
        hand = DAGGER_CONFIG_HANDS[name]
        if (len(equipped) != 2
                or any(c.get("Form") != {"pluginName": "ScalerPhone.esp", "formID": "800"} for c in equipped)
                or {(c.get("Left hand"), c.get("negated", False)) for c in equipped} != {(hand, False), (not hand, True)}
                or not any(c.get("condition") == "IsWeaponDrawn" for c in conditions)
                or not any(c.get("condition") == "IsForm" and c.get("Form") ==
                           {"pluginName": "Skyrim.esm", "formID": "14"} for c in conditions)):
            raise ValueError(f"{name}: expected drawn single-hand handset on the player")
    print("PASS first-person Dagger OAR: 7 HKX and 7 configs, no Staff/3P OAR or user INI")


def validate_inputs(files, build_dir, esp_dir):
    """Validate the release map and the build products it was assembled from.

    The PDB is validated for RSDS pairing with the DLL even though it no longer
    ships in the player archive.
    """
    missing = [str(path) for path in files.values() if not path.is_file()]
    if missing:
        raise FileNotFoundError("missing release inputs:\n  " + "\n  ".join(missing))

    verify_dagger_package(files, lambda name: files[name].read_bytes())

    dll = build_dir / "ScalerPhone.dll"
    pdb = build_dir / "ScalerPhone.pdb"
    if not pdb.is_file():
        raise FileNotFoundError(f"missing debug symbols for pairing check: {pdb}")
    try:
        image = PeImage(dll.read_bytes())
        check_dll_version(image)
        dll_id = pe_rsds(image)
    except (ValueError, struct.error) as error:
        raise ValueError(f"{dll}: {error}") from error
    try:
        pdb_id = pdb_rsds(pdb.read_bytes())
    except (ValueError, struct.error) as error:
        raise ValueError(f"{pdb}: {error}") from error
    if dll_id != pdb_id:
        raise ValueError(f"DLL/PDB RSDS GUID+Age mismatch: {dll} {dll_id}, {pdb} {pdb_id}")

    for name in HANDSETS:
        path = files[f"{MESHES}/{name}"]
        data = path.read_bytes()
        if b"ScalerPhoneScreen" not in data or b"BSInvMarker" not in data:
            raise ValueError(f"{path}: expected both ScalerPhoneScreen and BSInvMarker")

    verify_dual(*(esp_dir / name for name in ESP_NAMES))

    path = files[DEFAULTS]
    ini = configparser.ConfigParser(interpolation=None)
    with path.open(encoding="utf-8-sig") as stream:
        ini.read_file(stream)
    if ini.get("Config", "Version", fallback=None) != "2":
        raise ValueError(f"{path}: expected [Config] Version=2")
    for key, expected in (("DynamicScreen", "1"), ("DynamicScreenMaxHz", "15"), ("Language", "en"), ("LengthUnit", "0"), ("TimeFormat", "0")):
        if not ini.has_section("Display") or ini["Display"].get(key) != expected:
            raise ValueError(f"{path}: expected [Display] {key}={expected}")
    for key, expected in (("Mode", "1"), ("Minimum", "0.10"), ("Maximum", "100.00")):
        if not ini.has_section("Scale") or ini["Scale"].get(key) != expected:
            raise ValueError(f"{path}: expected [Scale] {key}={expected}")
    forbidden_suffixes = (".ess", ".skse", ".obj", ".lib", ".tmp")
    for entry in files:
        lower = entry.lower()
        if lower.endswith("/scalerphone.ini") or lower == "scalerphone.ini" or lower.endswith(forbidden_suffixes):
            raise ValueError(f"forbidden release entry: {entry}")
        if lower.startswith("scalerphone/languages/") and entry not in LANGUAGES:
            raise ValueError(f"unexpected language entry in release: {entry}")
    print(f"PASS {DEFAULTS}: config version 2, default language en, metric, delayed, min 0.10, max 100.00, dynamic screen 15 Hz")
    expected = builtin_english()
    check_language(files[LANGUAGES[0]], expected, "English", check_values=True)
    check_language(files[LANGUAGES[1]], expected, "简体中文")
    return dll_id


def write_zip(path, files):
    with zipfile.ZipFile(path, "w") as archive:
        for name, source in sorted(files.items()):
            info = zipfile.ZipInfo(name)  # Fixed ZIP epoch and permissions.
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            content = source if isinstance(source, bytes) else source.read_bytes()
            archive.writestr(info, content, zipfile.ZIP_DEFLATED, compresslevel=6)


def verify_archive(path, source_hashes, *, full=False):
    with zipfile.ZipFile(path) as archive:
        if full:
            verify_dagger_package(archive.namelist(), archive.read)
        # Exact entry hashes also bind both archived ESPs to the validated dagger pair.
        if sorted(archive.namelist()) != sorted(source_hashes):
            raise ValueError(f"{path}: unexpected ZIP entries")
        for name, digest in source_hashes.items():
            with archive.open(name) as stream:
                if sha256_stream(stream) != digest:
                    raise ValueError(f"{path}: input hash mismatch for {name}")


def manifest_bytes(hashes):
    return "".join(f"{digest}  {name}\n" for name, digest in sorted(hashes.items())).encode("utf-8")


def hotfix_files(full, full_hashes):
    overlay = (f"{PLUGINS}/ScalerPhone.dll", SHIPPED_PLUGIN, DEFAULTS, *LANGUAGES, *HUD, *DAGGER_OAR_FILES,
               USER_GUIDE, "Translation_Guide.md", "CHANGELOG.md", "THIRD_PARTY_NOTICES.md",
               "AI_DISCLOSURE.md")
    readme = (
        f"# ScalerPhone v{VERSION} hotfix\n\n"
        f"Install this ZIP as a separate MO2 mod above the v{HOTFIX_BASE} base in conflict priority. "
        "In MO2 Conflicts, confirm the ESP, DLL, defaults, language INIs and Prisma UI view files win. "
        f"User preferences are stored in {USER_INI}. "
        "Exit Skyrim and disable the overlay to roll back to the base files.\n\n"
        "This release includes Chinese and English ESPs. See Translation_Guide.md to switch. "
        "Applies to SE 1.5.97 and AE 1.6.1170.\n"
    )
    return {
        **{name: full[name] for name in overlay},
        HOTFIX_README: readme.encode("utf-8"),
        SUMS: manifest_bytes({name: full_hashes[name] for name in overlay}),
    }


def hash_entry(value):
    """Hash a release entry, which may be a path or in-memory bytes."""
    return hashlib.sha256(value).hexdigest() if isinstance(value, bytes) else sha256_file(value)


def chinese_files(esp_dir):
    """Install the Chinese plugin and static preview together."""
    readme = (
        "Install this MO2 overlay below the English main mod so both "
        "`ScalerPhone.esp` and `textures/ScalerPhone/Screen.dds` win their conflicts. "
        "The phone interface language stays an independent setting.\n\n"
        "请将覆盖包作为独立 MO2 模组放在主包下方，使中文 ESP 和中文静态 Screen.dds 同时获胜。"
        "手机界面及动态预览仍按菜单语言设置显示。停用覆盖包即可恢复英文静态资源。\n"
    )
    return {
        CHINESE_PLUGIN: esp_dir / "ScalerPhone.esp",
        SCREEN: CHINESE_SCREEN,
        CHINESE_README: readme.encode("utf-8"),
    }

def verify_static_previews(english, chinese):
    def validate(data):
        if (len(data) != 2796332 or data[:4] != b"DDS " or
                struct.unpack_from("<7I", data, 4) != (124, 0x2100F, 1024, 512, 2048, 0, 11) or
                struct.unpack_from("<8I", data, 76) != (32, 0x41, 0, 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000)):
            raise ValueError("expected 512x1024 BGRA Screen.dds with all 11 mips")
        return data[:128]

    if validate(english) != validate(chinese) or english == chinese:
        raise ValueError("static previews must share the DDS layout and differ in language pixels")
    print("PASS English/Chinese static preview DDS specifications")


def symbols_files(build_dir):
    """Debug symbols kept out of the player archive."""
    readme = (
        "# Debug symbols for Size Scaler - Smartphone\n\n"
        f"`{SYMBOLS_ENTRY}` matches `SKSE/Plugins/ScalerPhone.dll` from the v{VERSION} main archive.\n"
        "Its RSDS GUID and age are verified against that DLL when this package is built.\n\n"
        "It is not needed to play. Copy it next to `ScalerPhone.dll` inside your mod folder only\n"
        "if a tool asks for it while producing a crash log. Never load it as a mod on its own.\n"
    )
    return {
        SYMBOLS_ENTRY: build_dir / "ScalerPhone.pdb",
        SYMBOLS_README: readme.encode("utf-8"),
    }


def archive_files(archive):
    files = set()
    folded = set()
    for info in archive.infolist():
        name = info.filename
        parts = name.removesuffix("/").split("/")
        if any(part in ("", ".", "..") or part.endswith((" ", ".")) for part in parts) or "\\" in name or ":" in name:
            raise ValueError(f"{archive.filename}: invalid ZIP path: {name!r}")
        if not info.is_dir():
            if name.casefold() in folded:
                raise ValueError(f"{archive.filename}: duplicate ZIP path: {name}")
            files.add(name)
            folded.add(name.casefold())
    return files


def verify_hotfix_overlay(prior_path, hotfix_path, full_path):
    """Compare the effective MO2 file tree without extracting any archives."""
    with (zipfile.ZipFile(prior_path) as prior, zipfile.ZipFile(hotfix_path) as hotfix,
          zipfile.ZipFile(full_path) as full):
        hotfix_paths = archive_files(hotfix)
        if USER_INI.casefold() in {name.casefold() for name in hotfix_paths}:
            raise ValueError(f"{hotfix_path}: forbidden user INI: {USER_INI}")
        full_paths = archive_files(full)
        if HOTFIX_ONLY & full_paths:
            raise ValueError(f"{full_path}: reserved Hotfix-only path in Full ZIP")
        overlay_paths = hotfix_paths - HOTFIX_ONLY
        effective_paths = archive_files(prior) | overlay_paths
        missing = full_paths - effective_paths
        extra = effective_paths - full_paths
        if missing or extra:
            raise ValueError(f"Hotfix overlay file set differs from Full ZIP: "
                             f"missing={sorted(missing)}, extra={sorted(extra)}")
        for name in sorted(full_paths):
            source = hotfix if name in overlay_paths else prior
            with source.open(name) as actual, full.open(name) as expected:
                for block in iter(lambda: expected.read(1024 * 1024), b""):
                    if actual.read(len(block)) != block:
                        raise ValueError(f"Hotfix overlay differs from Full ZIP: {name} (from {source.filename})")
                if actual.read(1):
                    raise ValueError(f"Hotfix overlay differs from Full ZIP: {name} (from {source.filename})")
        print(f"PASS {hotfix_path.name}: virtual overlay matches all {len(full_paths)} Full ZIP files")


def verify_outputs(directory, full_hashes, overlay_hashes, prior_full, chinese_hashes=None, symbols_hashes=None,
                   archives=(FULL, CHINESE, SYMBOLS)):
    full_name, chinese_name, symbols_name = archives
    verify_archive(directory / full_name, full_hashes, full=True)
    hashes = {full_name: sha256_file(directory / full_name), **{name: full_hashes[name] for name in KEY_BINARIES}}
    if chinese_hashes is not None:
        verify_archive(directory / chinese_name, chinese_hashes)
        with zipfile.ZipFile(directory / full_name) as main, zipfile.ZipFile(directory / chinese_name) as zh:
            names = set(zh.namelist())
            if names != {CHINESE_PLUGIN, SCREEN, CHINESE_README} or names.intersection(main.namelist()) != {CHINESE_PLUGIN, SCREEN}:
                raise ValueError("Chinese overlay must override only the plugin and static preview")
            verify_static_previews(main.read(SCREEN), zh.read(SCREEN))
        hashes[chinese_name] = sha256_file(directory / chinese_name)
    if symbols_hashes is not None:
        verify_archive(directory / symbols_name, symbols_hashes)
        hashes[symbols_name] = sha256_file(directory / symbols_name)
    if overlay_hashes is not None:
        verify_archive(directory / HOTFIX, overlay_hashes)
        verify_hotfix_overlay(prior_full, directory / HOTFIX, directory / full_name)
        hashes[HOTFIX] = sha256_file(directory / HOTFIX)
    return manifest_bytes(hashes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", type=Path,
                        help=f"release directory (default: {OUT_DIR.relative_to(WORKSPACE)})")
    parser.add_argument("--candidate", choices=("RC5",), help="label the v1.0.0 test archives")
    parser.add_argument("--build-dir", type=Path, default=REPO / "build/windows-production",
                        help="directory containing the production DLL and PDB")
    parser.add_argument("--esp-dir", type=Path, default=ESP_STAGE,
                        help=f"directory containing the production ESP pair (default: {ESP_STAGE.relative_to(REPO)})")
    parser.add_argument("--scripts-dir", type=Path, default=POWER_SCRIPTS,
                        help="directory containing the two compiled power bridge scripts")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--verify-only", action="store_true",
                      help="check the inputs, archives and manifest without writing")
    mode.add_argument("--dry-check", action="store_true",
                      help="check release inputs and package layout without writing archives")
    parser.add_argument("--hotfix-overlay", action="store_true",
                        help=f"also build or verify a v{HOTFIX_BASE} to v{VERSION} overlay")
    parser.add_argument("--prior-full", type=Path, default=PRIOR_FULL,
                        help=f"prior Full ZIP for --hotfix-overlay (default: {PRIOR_FULL.relative_to(WORKSPACE)})")
    args = parser.parse_args()
    if args.candidate and args.hotfix_overlay:
        parser.error("release candidates use the full MO2 archive")
    if args.out_dir is None:
        args.out_dir = OUTPUTS / f"Release-v{VERSION}-{args.candidate}" if args.candidate else OUT_DIR
    archives = (FULL, CHINESE, SYMBOLS)
    if args.candidate:
        archives = tuple(name.replace(f"v{VERSION}_", f"v{VERSION}-{args.candidate}_") for name in archives)
    full_name, chinese_name, symbols_name = archives

    try:
        full = input_files(args.build_dir, args.esp_dir, args.scripts_dir)
        guid, age = validate_inputs(full, args.build_dir, args.esp_dir)
        verify_static_previews(full[SCREEN].read_bytes(), CHINESE_SCREEN.read_bytes())
        source_hashes = {name: sha256_file(path) for name, path in full.items()}
        chinese = chinese_files(args.esp_dir)
        symbols = symbols_files(args.build_dir)
        chinese_hashes = {name: hash_entry(value) for name, value in chinese.items()}
        symbols_hashes = {name: hash_entry(value) for name, value in symbols.items()}
        if chinese_hashes[CHINESE_PLUGIN] == source_hashes[SHIPPED_PLUGIN]:
            raise ValueError("Chinese and English plugins are identical; check the ESP staging directory")
        overlay = hotfix_files(full, source_hashes) if args.hotfix_overlay else {}
        overlay_hashes = {name: hash_entry(value) for name, value in overlay.items()} if overlay else None
        if args.dry_check:
            print(f"DLL/PDB RSDS GUID {guid}, Age {age}")
            print(f"PASS {full_name}: {len(full)} verified inputs, English plugin as {SHIPPED_PLUGIN}, no PDB")
            print(f"PASS {chinese_name}: {len(chinese)} entries")
            print(f"PASS {symbols_name}: {len(symbols)} entries, RSDS pairing checked against the release DLL")
            if overlay:
                print(f"PASS {HOTFIX}: {len(overlay)} entries")
            return
        if args.verify_only:
            expected = verify_outputs(args.out_dir, source_hashes, overlay_hashes, args.prior_full,
                                      chinese_hashes, symbols_hashes, archives)
            if (args.out_dir / SUMS).read_bytes() != expected:
                raise ValueError(f"{args.out_dir / SUMS}: manifest differs from verified hashes")
        else:
            output = args.out_dir.resolve()
            for archived in ("Release-v0.6.9.1", "Release-v0.6.10", f"Release-v{HOTFIX_BASE}"):
                if output.is_relative_to((OUTPUTS / archived).resolve()):
                    raise ValueError(f"choose a release directory outside the archived {archived}")
            args.out_dir.mkdir(parents=True, exist_ok=True)
            staging = args.out_dir / f".release-{uuid.uuid4().hex}"
            filenames = (*archives, SUMS)
            if overlay:
                filenames = (*filenames, HOTFIX)
            staging.mkdir()
            try:
                write_zip(staging / full_name, full)
                write_zip(staging / chinese_name, chinese)
                write_zip(staging / symbols_name, symbols)
                if overlay:
                    write_zip(staging / HOTFIX, overlay)
                manifest = verify_outputs(staging, source_hashes, overlay_hashes, args.prior_full,
                                          chinese_hashes, symbols_hashes, archives)
                (staging / SUMS).write_bytes(manifest)
                for filename in filenames:
                    (staging / filename).replace(args.out_dir / filename)
            finally:
                for filename in filenames:
                    (staging / filename).unlink(missing_ok=True)
                staging.rmdir()
    except (OSError, ValueError, RuntimeError, configparser.Error, zipfile.BadZipFile, zlib.error) as error:
        parser.exit(1, f"error: {error}\n")

    print(f"DLL/PDB RSDS GUID {guid}, Age {age}")
    published = ", ".join(archives) + (f", {HOTFIX}" if args.hotfix_overlay else "")
    print(f"{'Verified' if args.verify_only else 'Built and verified'} "
          f"{published} and {SUMS} in {args.out_dir.resolve()}")


if __name__ == "__main__":
    main()
