"""Assemble or verify the byte-frozen ScalerPhone v1.0.0 installation pair."""
from __future__ import annotations

import argparse
import hashlib
import json
import zipfile
from pathlib import Path, PurePosixPath

REPO = Path(__file__).resolve().parents[2]
FREEZE = Path("distribution/release/frozen-v1.0.0.json")
FULL_NAME = "ScalerPhone-v1.0.0.zip"
ZH_NAME = "ScalerPhone-v1.0.0-Chinese.zip"
DLL = "SKSE/Plugins/ScalerPhone.dll"
RUNTIME = {DLL, "Scripts/ScalerPhoneNative.pex", "Scripts/ScalerPhonePowerEffect.pex"}
MAX_UNCOMPRESSED = 100 * 1024**2

def need(condition, message):
    if not condition:
        raise ValueError(message)

def sha(data):
    return hashlib.sha256(data).hexdigest()

def pin(data, expected, label):
    need(sha(data) == expected, f"SHA-256 mismatch: {label}")
    return data

def below(root, name):
    posix = PurePosixPath(name)
    need(not posix.is_absolute() and name == posix.as_posix() and
         not {".", "..", ""}.intersection(name.split("/")) and
         not any(c in name for c in (":", "\\", "\x00")), f"unsafe path: {name!r}")
    p = root.joinpath(*posix.parts).resolve()
    need(p.is_relative_to(root.resolve()), f"outside input root: {name!r}")
    return p

def load_lock(repo):
    lock = json.loads((repo / FREEZE).read_bytes())
    main, zh = lock["full"]["entries"], lock["chinese"]["entries"]
    need(lock["version"] == "1.0.0" and len(main) == 85 and len(zh) == 2, "invalid release schema")
    need({k for k, v in main.items() if v["provider"] == "runtime"} == RUNTIME and
         all(v["provider"] == "repo" for v in zh.values()), "unexpected runtime inputs")
    need({k for k in main if k == "LICENSE" or k.endswith((".txt", ".md"))} ==
         {"LICENSE", "NOTICE.txt"}, "incorrect document set")
    need(set(zh) == {"ScalerPhone.esp", "textures/ScalerPhone/Screen.dds"}, "invalid Chinese override set")
    return lock

def collect(spec, repo, runtime):
    roots = {"repo": repo, "runtime": runtime}
    return {name: pin(below(roots[row["provider"]], row["path"]).read_bytes(),
                      row["sha256"], name) for name, row in spec["entries"].items()}

def archive(path, entries, stamp):
    with zipfile.ZipFile(path, "x") as z:
        for name in sorted(entries, key=lambda n: (n == "NOTICE.txt", n)):
            info = zipfile.ZipInfo(name, tuple(stamp))
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            z.writestr(info, entries[name], zipfile.ZIP_DEFLATED, compresslevel=9)

def hashes(pinset):
    return {name: row["sha256"] for name, row in pinset["entries"].items()}

def verify_one(path, spec):
    # Check ZIP integrity and every ROM byte before enforcing exact container hash.
    with zipfile.ZipFile(path) as z:
        infos = z.infolist()
        names = [i.filename for i in infos]
        need(len(names) == len({k.casefold() for k in names}) and
             set(names) == set(spec["entries"]), f"unexpected ZIP paths: {path.name}")
        need(not any(i.is_dir() for i in infos) and sum(i.file_size for i in infos) < MAX_UNCOMPRESSED,
             f"unexpected ZIP file types or length: {path.name}")
        need(z.testzip() is None, f"CRC error: {path.name}")
        for item in infos:
            pin(z.read(item), spec["entries"][item.filename]["sha256"], item.filename)
    return sha(pin(path.read_bytes(), spec["sha256"], path.name))

def verify(lock, full, chinese):
    f = verify_one(full, lock["full"])
    z = verify_one(chinese, lock["chinese"])
    return {"version": lock["version"], "full_sha256": f, "chinese_sha256": z,
            "dll_sha256": lock["full"]["entries"][DLL]["sha256"], "full_files": 85, "chinese_files": 2}

def assemble(repo, lock, runtime, out):
    main, zh = [collect(lock[k], repo, runtime) for k in ("full", "chinese")]
    out.mkdir()
    full, chinese = out / FULL_NAME, out / ZH_NAME
    archive(full, main, lock["full"]["zip_time"])
    archive(chinese, zh, lock["chinese"]["zip_time"])
    result = verify(lock, full, chinese)
    full_meta = dict(product="ScalerPhone", version=lock["version"],
                     full_sha256=result["full_sha256"], files=hashes(lock["full"]))
    pair = dict(product="ScalerPhone", version=lock["version"], locale="zh-CN",
                full_sha256=result["full_sha256"], chinese_sha256=result["chinese_sha256"],
                files=hashes(lock["chinese"]))
    for f, receipt in (("ScalerPhone_Package.json", full_meta), ("ScalerPhone_Chinese_Pair.json", pair)):
        with (out / f).open("x", encoding="utf-8", newline="\n") as stream:
            json.dump(receipt, stream, ensure_ascii=False, sort_keys=True, indent=2)
            stream.write("\n")
    with (out / "SHA256SUMS.txt").open("x", encoding="ascii", newline="\n") as stream:
        stream.write(f"{result['full_sha256']}  {full.name}\n{result['chinese_sha256']}  {chinese.name}\n")
    return result

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--out", type=Path, help="new directory for the two installers and sidecars")
    mode.add_argument("--verify-pair", nargs=2, type=Path, metavar=("FULL", "CHINESE"))
    ap.add_argument("--runtime", type=Path, help="root containing the pinned DLL and two PEX files")
    args = ap.parse_args()
    lock = load_lock(REPO)
    if args.verify_pair:
        if args.runtime:
            ap.error("--runtime is needed only for --out")
        result = verify(lock, *args.verify_pair)
    else:
        if not args.runtime:
            ap.error("--out requires --runtime")
        result = assemble(REPO, lock, args.runtime, args.out)
    print(json.dumps(result, indent=2, sort_keys=True))

if __name__ == "__main__":
    main()
