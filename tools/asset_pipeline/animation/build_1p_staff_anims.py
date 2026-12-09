"""Build or verify the ScalerPhone v1.0 first-person Staff OAR assets.

Run in Blender 4.5.17 with PyNifly 30.4.0. See docs/Phase_C_1P_Staff.md.
The handheld archive supplies the r11 solver and calibration as read-only inputs.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
from types import SimpleNamespace
from uuid import uuid4

import bpy
from mathutils import Vector
import numpy as np


REPO = Path(__file__).resolve().parents[3]
WORKSPACE = Path(os.environ.get("SCALER_WORKSPACE", REPO.parents[1]))
ARCHIVE = WORKSPACE / "outputs/ScalerPhone/ScalerPhone_Handheld_AnimationPack_v1.0"
# Point SCALER_ANIMATIONS_BSA at your own copy; the hash below is what makes the
# sampled clips reproducible, so a different archive is rejected.
BSA_PATH = Path(os.environ.get("SCALER_ANIMATIONS_BSA", ""))
BSA_SHA256 = "d91c3e6c2adf8ec96886bc9b2ba1a1a5044465735b8d7401b22c4e10542ceddd"
FIRST_PERSON = Path("meshes/actors/character/_1stperson")
OAR_ROOT = FIRST_PERSON / "animations/OpenAnimationReplacer/ScalerPhone"
OUTPUT = REPO / "assets/animations/1p_staff"
PHONE_NIF = REPO / "assets/HandsetRedesign/meshes/ScalerPhone/Handset1stPerson.nif"
HAND_MEMBER = "meshes/actors/character/character assets/1stpersonfemalehands_1.nif"
SE64_HEADER = bytes.fromhex("57e0e05710c0c010")
ROOT_CONFIG = dict(name="ScalerPhone", author="ScalerPhone project",
                   description="First-person Staff grips for the ScalerPhone handset.")
SIDES = {"R": ("1P_Right_Staff", 100), "L": ("1P_Left_Staff", 101)}
CLIPS = (
    ("R", "Idle", "staffright_idle.hkx", "IDLE"),
    ("R", "Walk", "staffmagicright_1stp_walk.hkx", "1STP_WALK"),
    ("R", "Run", "staffmagicright_1stp_run.hkx", "1STP_RUN"),
    ("L", "Idle", "staff_idle.hkx", "DW1HM1HMIDLE"),
    ("L", "Walk", "staffmagic_1stp_walk.hkx", "1STP_WALK"),
    ("L", "Run", "staffmagic_1stp_run.hkx", "1STP_RUN"),
)
# R11 fit offsets in (azimuth, elevation) for the three left thumb joints.
LEFT_THUMB_TRIM = ((-2.0, 0.0), (0.0, 2.0), (0.0, 4.0))


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def config_files():
    configs = {OAR_ROOT / "config.json": ROOT_CONFIG}
    for side, (name, priority) in SIDES.items():
        configs[OAR_ROOT / name / "config.json"] = {
            "name": name,
            "priority": priority,
            "replaceOnLoop": True,
            "interruptible": True,
            "conditions": [
                {"condition": "IsForm", "requiredVersion": "1.0.0.0",
                 "Form": {"pluginName": "Skyrim.esm", "formID": "14"}},
                {"condition": "IsEquipped", "requiredVersion": "1.0.0.0",
                 "Form": {"pluginName": "ScalerPhone.esp", "formID": "800"},
                 "Left hand": side == "L"},
            ],
        }
    return configs


def clip_path(side, name):
    return OAR_ROOT / SIDES[side][0] / name


def validate_layout(root):
    configs = config_files()
    paths = set(configs) | {clip_path(side, name) for side, _, name, _ in CLIPS}
    folders = {parent for path in paths for parent in path.parents} - {Path(".")}
    actual = {path.relative_to(root) for path in root.rglob("*")}
    require(actual == paths | folders, f"Unexpected or missing release paths: {actual ^ (paths | folders)}")
    require(all((root / path).is_dir() for path in folders), "Invalid OAR directory layout")
    for path, expected in configs.items():
        require(read_json(root / path) == expected, f"Invalid OAR config: {path}")
    print("PASS 3 UTF-8 OAR configs, exact player/hand/FormID conditions, 1P-only paths")


def options_for(fit, side, item_id):
    options = {**fit[f"1P/{side}"], **fit[item_id]}
    if side == "L":
        directions = [list(pair) for pair in options["direction_degrees"]]
        for direction, (azimuth, elevation) in zip(directions[:3], LEFT_THUMB_TRIM, strict=True):
            direction[0] += azimuth
            direction[1] += elevation
        options["direction_degrees"] = directions
    return options


class LeftThumb:
    """Measure the original NIF skin against the serialized WNAM attachment."""

    def __init__(self, skin, handset, geometry):
        self.skin = skin
        self.geometry = geometry
        self.thumb = [i for i, (name, _) in skin.top.items() if name.startswith("NPC L Finger0")]
        self.tip = [i for i in self.thumb if skin.top[i][0] == "NPC L Finger02 [LF02]"]
        require(bool(self.tip), "Active 1P hand mesh has no left distal thumb vertices")
        shapes = {shape.name: shape for shape in handset.shapes}
        case = shapes["ScalerPhoneCase"]
        glass = shapes["ScalerPhoneScreen"]
        case_vertices = self.vertices(case)
        self.glass_vertices = self.vertices(glass)
        self.case_tree = geometry.tree(case_vertices.tolist(), case.tris)
        self.glass_tree = geometry.tree(self.glass_vertices.tolist(), glass.tris)
        self.glass_triangles = list(glass.tris)
        thumb = set(self.thumb)
        tip = set(self.tip)
        self.thumb_triangles = [tri for tri in skin.tris if any(i in thumb for i in tri)]
        self.tip_triangles = [tri for tri in self.thumb_triangles if all(i in tip for i in tri)]
        require(bool(self.tip_triangles), "Active 1P hand mesh has no left distal thumb triangles")
        self.minimum, self.maximum = case_vertices.min(axis=0), case_vertices.max(axis=0)

    def vertices(self, shape):
        transform = self.geometry.nif_matrix(shape.global_transform)
        return np.asarray([transform @ Vector(point) for point in shape.verts], dtype=np.float64)

    def measure(self, model, world):
        inv = np.asarray(model.inverted())
        points = self.skin.points(world) @ inv[:3, :3].T + inv[:3, 3]
        thumb = points[self.thumb]
        bounded = thumb[((thumb > self.minimum) & (thumb < self.maximum)).all(axis=1)]
        enclosed = sum(self.geometry.ray_inside(self.case_tree, Vector(point)) for point in bounded)
        clearance = min(self.case_tree.find_nearest(points[i])[3] for i in self.tip)
        vertices = points.tolist()
        hand = self.geometry.tree(vertices, self.thumb_triangles)
        tip = self.geometry.tree(vertices, self.tip_triangles)
        crossings = self.geometry.glass_crossing_stats(
            [Vector(p) for p in points], self.thumb_triangles, hand.overlap(self.glass_tree),
            [Vector(p) for p in self.glass_vertices], self.glass_triangles, self.skin.top,
        )["strict_triangle_count"]
        return enclosed, clearance, crossings, len(tip.overlap(self.case_tree))


def verify_clip(path, stock, skeleton, side, pose, animation, thumb, top, center):
    data = path.read_bytes()
    require(data[:8] == SE64_HEADER and data[16:20] == bytes((8, 1, 0, 1)), f"{path}: SE64 header")
    candidate = animation.hkx.load_skyrim_animation(str(path))
    metadata = animation.release_metadata_unchanged(stock, candidate)
    rate = (candidate.num_frames - 1) / candidate.duration
    require(candidate.compression == "INTERLEAVED" and candidate.num_tracks == 99
            and abs(rate - 30) < 2e-5 and all(metadata.values()), f"{path}: timing/binding {metadata}")
    tracks = animation.tracks_for(skeleton, candidate)
    require(list(tracks) == skeleton.bones and len(tracks) == 99, f"{path}: skeleton order")
    allowed = {side.arm, side.forearm, side.hand, *side.twists, *side.digits, side.terminal}
    require(len(allowed) == 21 and allowed <= tracks.keys(), f"{path}: invalid side bone whitelist")
    channels = animation.exact_counts(
        stock, candidate, list(tracks),
        {"authorizedRotation": allowed, "authorizedTranslation": {side.terminal}},
    )
    require(channels["unitScale"] and channels["rotationsFiniteAndUnit"]
            and not channels["rotationFailures"] and not channels["translationFailures"],
            f"{path}: altered protected channels or invalid pose {channels}")

    wanted = animation.tracks_for(skeleton, pose)
    for name, track in tracks.items():
        for channel in ("translations", "rotations", "scales"):
            actual = np.asarray(getattr(track, channel), dtype=np.float32)
            expected = np.asarray(getattr(wanted[name], channel), dtype=np.float32)
            require(np.isfinite(actual).all() and np.array_equal(actual, expected),
                    f"{path}: nonfinite or unexpected {name} {channel}")

    face_min, up_min, thumb_gap = 1.0, 1.0, float("inf")
    terminal = side.handset_relative
    for i in range(candidate.num_frames):
        local, world = animation.fk(skeleton, tracks, i)
        require(all(abs(local[side.terminal][r][c] - terminal[r][c]) < 2e-6
                    for r in range(4) for c in range(4)), f"{path}: incorrect terminal at frame {i}")
        model = world[side.hand] @ side.wrapper @ local[side.terminal]
        eye, _, _, camera_up = animation.view_axes("1P", world)
        direction = (eye - model @ center).normalized()
        normal = (model.to_3x3() @ Vector((0, 0, 1))).normalized()
        image_up = (model.to_3x3() @ top).normalized()
        upright = (camera_up - direction * camera_up.dot(direction)).normalized()
        face_min = min(face_min, normal.dot(direction))
        up_min = min(up_min, image_up.dot(upright))
        if thumb:
            inside, clearance, crossings, tip_bezel_pairs = thumb.measure(model, world)
            require(inside == crossings == tip_bezel_pairs == 0 and clearance >= .20,
                    f"{path}: thumb at frame {i}: {inside} inside, {crossings} glass crosses, "
                    f"{tip_bezel_pairs} tip/case pairs, gap={clearance}")
            thumb_gap = min(thumb_gap, clearance)
    require(face_min >= .99 and up_min >= .99, f"{path}: screen facing/up {face_min:.6f}/{up_min:.6f}")
    print(f"PASS {path.name} {candidate.num_frames} frames {candidate.duration:.9f}s "
          f"protected translation {channels['translationGood']}/{channels['translationTotal']} "
          f"protected rotation {channels['rotationGood']}/{channels['rotationTotal']} "
          f"facing/up >= {face_min:.6f}/{up_min:.6f}"
          + (f" thumb gap >= {thumb_gap:.6f}, zero enclosed vertices, "
             "glass crossings and tip/case pairs" if thumb else "")
          + f" sha256={hashlib.sha256(data).hexdigest()}", flush=True)


def process(args, output, build):
    require(bpy.app.version == (4, 5, 17), f"Expected Blender 4.5.17, got {bpy.app.version_string}")
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(args.archive / "Tools"))
    import build_handheld as animation
    import measure_handheld as geometry
    from io_scene_nifly import bl_info
    from io_scene_nifly.pyn.pynifly import NifFile

    require(bl_info["version"] == (30, 4, 0), f"Expected PyNifly 30.4.0, got {bl_info['version']}")
    with args.bsa.open("rb") as source:
        require(hashlib.file_digest(source, "sha256").hexdigest() == BSA_SHA256,
                f"{args.bsa}: differs from the audited stock Animations BSA")
    evidence = args.archive / "Documentation/verification_data"
    inventory = read_json(evidence / "phase_a_inventory.json")
    analysis = read_json(evidence / "phase_b_analysis.json")
    params = (args.archive / "Tools/grip_r11_params.py").read_bytes()
    require(hashlib.sha256(params).hexdigest() == analysis["plan"]["artworkBaseline"]["params"]["sha256"],
            "Archive r11 parameters differ from the verified source")
    bsa = animation.r11.Bsa(args.bsa)
    skeleton = animation.hkx._parse_skeleton_hkx(
        bsa.read((FIRST_PERSON / "characterassets/skeletonfirst.hkx").as_posix()))
    require(len(skeleton.bones) == 99 and skeleton.bones[42:44] == ["Shield", "Weapon"]
            and skeleton.bones[97:99] == ["Camera1st [Cam1]", "Camera Control"],
            "Unexpected first-person skeleton bindings")
    screen_center = Vector(inventory["baseline"]["geometry"]["screenCenter3P"])
    center = animation.C @ screen_center
    # Conceptual 3P model top is -Y; baked C reverses it to +Y in the WNAM NIF.
    top = (animation.C.to_3x3() @ Vector((0, -1, 0))).normalized()
    context = SimpleNamespace(phases=analysis["rigs"], screen_center=screen_center,
                              skeletons={"1P": skeleton})
    context.side = lambda item: animation.Side(context, item)
    fit = read_json(args.archive / "Tools/handheld_fit.json")
    hand_record = next(row["winner"] for row in inventory["external"]["skeletons"]
                       if row["virtualPath"] == HAND_MEMBER)
    hand_path = args.hand_mesh or Path(hand_record["path"])
    require(hashlib.sha256(hand_path.read_bytes()).hexdigest() == hand_record["sha256"],
            f"{hand_path}: hand skin differs from the audited Phase A mesh")
    phone_record = next(row["source"] for row in inventory["baseline"]["nifs"]
                        if row["variant"] == "standard" and row["view"] == "1P")
    require(hashlib.sha256(PHONE_NIF.read_bytes()).hexdigest() == phone_record["sha256"],
            f"{PHONE_NIF}: WNAM mesh differs from the audited r11 NIF")
    skin = geometry.Skin(NifFile(str(hand_path)).shapes[0], context.phases["1P"]["nif"])
    thumb = LeftThumb(skin, NifFile(str(PHONE_NIF)), geometry)

    if build:
        for path, config in config_files().items():
            dest = output / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_text(json.dumps(config, indent=2) + "\n", encoding="utf-8")
    else:
        validate_layout(output)
    for hand, group, name, baseline in CLIPS:
        stock = animation.hkx._parse_animation_hkx(bsa.read((FIRST_PERSON / "animations" / name).as_posix()))
        item = {"view": "1P", "hand": hand, "group": group, "id": f"SP-1P-{hand}-{group}-{baseline}"}
        side = context.side(item)
        pose = animation.solve(context, item, stock, options_for(fit, hand, item["id"]))
        path = output / clip_path(hand, name)
        if build:
            animation.hkx.write_skyrim_animation(str(path), pose, ptr_size=8)
        verify_clip(path, stock, skeleton, side, pose, animation, thumb if hand == "L" else None, top, center)
    if build:
        validate_layout(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bsa", type=Path, default=BSA_PATH)
    parser.add_argument("--archive", type=Path, default=ARCHIVE)
    parser.add_argument("--hand-mesh", type=Path, help="Path to the hash-matching Phase A 1P hand NIF")
    parser.add_argument("--verify-only", action="store_true")
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    if args.verify_only:
        process(args, OUTPUT, build=False)
        return
    require(not OUTPUT.is_symlink(), f"Output must be a real directory: {OUTPUT}")
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    staged = OUTPUT.with_name(f".1p-staff-{uuid4().hex}")
    require(staged.resolve().parent == OUTPUT.parent, f"Unexpected staging path: {staged}")
    staged.mkdir()
    try:
        process(args, staged, build=True)
        if not OUTPUT.exists():
            staged.rename(OUTPUT)
        else:
            validate_layout(OUTPUT)
            for item in sorted(staged.rglob("*")):
                if item.is_file():
                    dest = OUTPUT / item.relative_to(staged)
                    require(dest.resolve() == dest, f"Unexpected redirected release path: {dest}")
                    if item.read_bytes() != dest.read_bytes():
                        item.replace(dest)
    finally:
        if staged.exists():
            shutil.rmtree(staged)


if __name__ == "__main__":
    main()
