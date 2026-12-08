"""Author sparse phone grips against local Skyrim SE reference assets.

Pass a directory containing PyNifly's standalone anim_skyrim/anim_fo4
modules. The tool and the locally extracted Bethesda assets are build inputs.
"""

import argparse
import json
from math import atan2, cos, pi, sin, sqrt
from pathlib import Path
import sys

import numpy as np
from extract_grip_references import clips_for


def unit(vector):
    return vector / np.linalg.norm(vector)


def matrix(quaternion):
    x, y, z, w = quaternion
    return np.array([
        [1 - 2*(y*y + z*z), 2*(x*y - z*w), 2*(x*z + y*w)],
        [2*(x*y + z*w), 1 - 2*(x*x + z*z), 2*(y*z - x*w)],
        [2*(x*z - y*w), 2*(y*z + x*w), 1 - 2*(x*x + y*y)],
    ])


def quaternion(rotation):
    # Select the largest quaternion component before dividing.
    r = rotation
    choices = np.array([
        1 + r[0, 0] - r[1, 1] - r[2, 2],
        1 - r[0, 0] + r[1, 1] - r[2, 2],
        1 - r[0, 0] - r[1, 1] + r[2, 2],
        1 + np.trace(r),
    ])
    largest = int(np.argmax(choices))
    if largest == 0:
        q = [choices[0], r[0, 1]+r[1, 0], r[0, 2]+r[2, 0], r[2, 1]-r[1, 2]]
    elif largest == 1:
        q = [r[1, 0]+r[0, 1], choices[1], r[1, 2]+r[2, 1], r[0, 2]-r[2, 0]]
    elif largest == 2:
        q = [r[2, 0]+r[0, 2], r[2, 1]+r[1, 2], choices[2], r[1, 0]-r[0, 1]]
    else:
        q = [r[2, 1]-r[1, 2], r[0, 2]-r[2, 0], r[1, 0]-r[0, 1], choices[3]]
    return unit(np.array(q))


def turn(axis, degrees):
    angle = degrees * pi / 360
    return matrix([*(axis * sin(angle)), cos(angle)])


def basis(shaft, hinge):
    z = unit(shaft)
    x = unit(hinge - z * np.dot(hinge, z))
    return np.column_stack((x, np.cross(z, x), z))


def world_pose(skeleton, idle, frame=0, overrides=None, translated=None):
    overrides = overrides or {}
    translated = translated or {}
    positions, rotations = [], []
    for index, parent in enumerate(skeleton.parents):
        track = idle.tracks[index]
        position = np.array(translated.get(index, track.translations[frame]))
        rotation = overrides.get(index)
        if rotation is None:
            rotation = matrix(track.rotations[frame])
        if parent >= 0:
            position = positions[parent] + rotations[parent] @ position
            rotation = rotations[parent] @ rotation
        positions.append(position)
        rotations.append(rotation)
    return positions, rotations


def phone_mount(skeleton, idle, view, side):
    attachment = skeleton.bones.index("Weapon" if side == "R" else "Shield")
    track = idle.tracks[attachment]
    rotation = matrix(track.rotations[0])
    # These local offsets are fitted against the redesigned handset and each hand's finger bones.
    offset = {("1P", "L"): (0.50, 0.25, -0.25), ("1P", "R"): (-1.75, -0.50, 0.50),
              ("3P", "L"): (-2.75, 0.25, -2.00), ("3P", "R"): (0.75, -1.00, 2.25)}
    translation = np.array(track.translations[0]) + rotation @ offset[view, side]
    return attachment, translation.tolist(), rotation, track.scales[0]


def phone_center(view):
    return np.array([0.04, 3.70, -0.04] if view == "1P" else [-0.04, -2.20, 0.31])


def author_pose(skeleton, idle, view, side, phase, mount, frame=0):
    names = skeleton.bones

    def find(prefix):
        return next(i for i, name in enumerate(names) if name.startswith(prefix))

    arm, elbow, wrist = (find(f"NPC {side} {name} ") for name in ("UpperArm", "Forearm", "Hand"))
    attachment, translation, attachment_local, _ = mount
    assert skeleton.parents[elbow] == arm and skeleton.parents[wrist] == elbow
    assert skeleton.parents[attachment] == wrist
    positions, rotations = world_pose(skeleton, idle, frame)
    shoulder = positions[arm]
    upper = np.linalg.norm(positions[elbow] - shoulder)
    lower = np.linalg.norm(positions[wrist] - positions[elbow])
    eye = positions[names.index("Camera1st [Cam1]" if view == "1P" else "NPCEyeBone")]
    sign = 1 if side == "R" else -1
    # +Y is forwards, +Z up. The 3P NIF has its long axis reversed.
    if view == "1P":
        center = np.array([sign * 9.0, 26.0, eye[2] - 17.5])
        model_up = 1
    else:
        center = np.array([sign * 12.0, max(29.5, eye[1] + 15.0), eye[2] - 19.5])
        model_up = -1
    center += np.array([sign * 0.20 * sin(phase), 0, 0.45 * sin(phase)])
    offset = translation + attachment_local @ phone_center(view)
    for _ in range(3):
        normal = unit(eye - center)
        up_hint = np.array([sign * (0.06 if view == "1P" else 0.20), 0, 1])
        up = unit(up_hint - normal * np.dot(normal, up_hint))
        phone = np.column_stack((np.cross(up, normal) * model_up, up * model_up, normal))
        hand_rotation = phone @ attachment_local.T
        wanted = center - hand_rotation @ offset
        delta = wanted - shoulder
        distance = np.clip(np.linalg.norm(delta), (upper + lower) * 0.36, (upper + lower) * 0.95)
        wrist_position = shoulder + unit(delta) * distance
        center = wrist_position + hand_rotation @ offset

    direction = unit(wrist_position - shoulder)
    outward = np.array([sign * 0.8, -0.2, -1.0])
    pole = unit(outward - np.dot(outward, direction) * direction)
    projection = (upper**2 - lower**2 + distance**2) / (2 * distance)
    elbow_position = shoulder + projection * direction + sqrt(upper**2 - projection**2) * pole
    upper_axis = unit(elbow_position - shoulder)
    lower_axis = unit(wrist_position - elbow_position)
    hinge = unit(np.cross(upper_axis, lower_axis))
    upper_rotation = basis(upper_axis, hinge)
    lower_rotation = basis(lower_axis, hinge)
    result = {
        arm: rotations[skeleton.parents[arm]].T @ upper_rotation,
        elbow: upper_rotation.T @ lower_rotation,
        wrist: lower_rotation.T @ hand_rotation,
        attachment: attachment_local,
    }
    # Four fingers support the back and edge, leaving the thumb free at the lower screen.
    curl = ((6, 14, 11), (8, 14, 11), (12, 19, 12), (15, 23, 16), (22, 32, 20))
    for finger, degrees in enumerate(curl):
        for joint, bend in enumerate(degrees):
            bone = find(f"NPC {side} Finger{finger}{joint} ")
            rest = matrix(skeleton.reference_pose[bone].rotation)
            axis = np.array([0.0, sign, 0.0] if finger == 0 and joint == 0 else [1.0, 0.0, 0.0])
            result[bone] = rest @ turn(axis, bend)

    facing = float(np.dot(phone[:, 2], unit(eye - center)))
    assert facing > 0.97
    bend = atan2(np.linalg.norm(np.cross(upper_axis, lower_axis)), np.dot(upper_axis, lower_axis))
    assert 0.5 < bend < 2.5
    return result


def write_take(api, skeleton, idle, view, side, out):
    frames = 61
    mount = phone_mount(skeleton, idle, view, side)
    attachment, translation, _, scale = mount
    poses = [author_pose(skeleton, idle, view, side, i * 2 * pi / (frames - 1), mount) for i in range(frames)]
    positions, rotations = world_pose(skeleton, idle, overrides=poses[0], translated={attachment: translation})
    clearance = []
    for digit in range(5):
        bones = [i for i in poses[0] if f"Finger{digit}" in skeleton.bones[i]]
        points = [positions[i] for i in bones] + [positions[bones[-1]] + rotations[bones[-1]][:, 2] * 1.5]
        points = np.array([a + (b - a) * t for a, b in zip(points, points[1:]) for t in np.linspace(0, 1, 15)])
        local = (points - positions[attachment]) @ rotations[attachment] - phone_center(view)
        box_delta = np.abs(local) - np.array([2.43, 4.98, 0.35])
        distance = np.linalg.norm(np.maximum(0, box_delta), axis=1) + np.minimum(0, box_delta.max(axis=1))
        clearance.append(float(distance.min()))
    assert min(clearance) > 0.25, clearance
    indices = sorted(poses[0])
    clip = api.AnimationData(duration=2.0, num_frames=frames, num_tracks=len(indices),
                             track_to_bone_indices=indices, original_skeleton_name=skeleton.name)
    for index in indices:
        rotations = []
        for pose in poses:
            q = quaternion(pose[index])
            if rotations and np.dot(q, rotations[-1]) < 0:
                q = -q
            rotations.append(q.tolist())
        bone = idle.tracks[index]
        position = translation if index == attachment else bone.translations[0]
        bone_scale = scale if index == attachment else bone.scales[0]
        clip.tracks.append(api.TrackData([position] * frames, rotations, [bone_scale] * frames))

    file = out / f"ScalerPhoneHold{view}{side}.hkx"
    api.write_skyrim_animation(str(file), clip, ptr_size=8)
    check = api.load_skyrim_animation(str(file))
    assert file.read_bytes()[0x10] == 8
    assert check.track_to_bone_indices == indices and check.num_frames == frames and abs(check.duration - 2) < 1e-5
    assert check.num_tracks == 19 and not check.root_motion and not check.annotations
    for reference, decoded in zip(clip.tracks, check.tracks):
        assert abs(np.dot(decoded.rotations[0], decoded.rotations[-1])) > 0.999
        assert min(abs(np.dot(a, b)) for a, b in zip(decoded.rotations, reference.rotations)) > 0.999
    print(f"PASS {file.name}: {check.num_tracks} scoped tracks, {frames} frames, 64-bit HKX, "
          f"seamless rotations, minimum finger centerline clearance {min(clearance):.2f}")


def write_local_oar_clips(api, skeleton, idle, reference_folder, view, side, output):
    mount = phone_mount(skeleton, idle, view, side)
    attachment, translation, _, scale = mount
    path = output / "meshes" / "actors" / "character"
    if view == "1P":
        path /= "_1stperson"
    path = path / "animations" / "OpenAnimationReplacer" / "ScalerPhone Grip Test"
    folder = path / ("Left" if side == "L" else "Right")
    folder.mkdir(parents=True, exist_ok=True)
    (path / "config.json").write_text(json.dumps({
        "name": "ScalerPhone Grip Test",
        "description": "Local test of phone-only arm and finger animations",
    }, indent=2), encoding="utf-8")
    (folder / "config.json").write_text(json.dumps({
        "name": f"Phone in {folder.name.lower()} hand",
        "priority": 950067,
        "replaceOnLoop": True,
        "conditions": [
            {"condition": "IsForm", "requiredVersion": "1.0.0.0",
             "Form": {"pluginName": "Skyrim.esm", "formID": "14"}},
            {"condition": "IsEquipped", "requiredVersion": "1.0.0.0",
             "Form": {"pluginName": "ScalerPhone.esp", "formID": "800"}, "Left hand": side == "L"},
            {"condition": "IsWeaponDrawn", "requiredVersion": "1.0.0.0"},
        ],
    }, indent=2), encoding="utf-8")

    filenames = clips_for(view == "1P")

    for filename in filenames:
        source = reference_folder / filename
        if not source.is_file():
            raise FileNotFoundError(source)
        clip = api.load_skyrim_animation(str(source))
        assert not clip.track_to_bone_indices and clip.num_tracks == len(skeleton.bones)
        base_rotations = [track.rotations.copy() for track in clip.tracks]
        rotations = {}
        for frame in range(clip.num_frames):
            phase = 2 * pi * frame / (clip.num_frames - 1)
            pose = author_pose(skeleton, clip, view, side, phase, mount, frame)
            for index, desired in pose.items():
                samples = rotations.setdefault(index, [])
                q = quaternion(desired)
                if samples and np.dot(q, samples[-1]) < 0:
                    q = -q
                samples.append(q.tolist())
        for index, samples in rotations.items():
            clip.tracks[index].rotations = samples
        clip.tracks[attachment].translations = [translation] * clip.num_frames
        clip.tracks[attachment].scales = [scale] * clip.num_frames
        destination = folder / filename
        api.write_skyrim_animation(str(destination), clip, ptr_size=8)
        check = api.load_skyrim_animation(str(destination))
        assert check.num_tracks == clip.num_tracks and check.num_frames == clip.num_frames
        assert abs(check.duration - clip.duration) < 1e-5 and check.annotations == clip.annotations
        assert check.root_motion == clip.root_motion
        for index, track in enumerate(check.tracks):
            expected = clip.tracks[index]
            angles = rotations.get(index, base_rotations[index])
            assert min(abs(np.dot(a, b)) for a, b in zip(track.rotations, angles)) > 0.999
            assert np.allclose(track.translations, expected.translations, atol=0.025, rtol=0)
            assert np.allclose(track.scales, expected.scales, atol=0.001, rtol=0)
    print(f"PASS {view} {folder.name}: {len(filenames)} scoped idle/walk/run clips; track counts, root motion, and events round-trip")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--converter", required=True, type=Path)
    parser.add_argument("--references", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--local-oar-output", type=Path)
    args = parser.parse_args()
    sys.path.insert(0, str(args.converter.resolve()))
    import anim_skyrim as api

    args.output.mkdir(parents=True, exist_ok=True)
    for view, reference in (("1P", "skeletonfirst.hkx"), ("3P", "skeleton.hkx")):
        folder = args.references / view.lower()
        skeleton = api.load_skyrim_skeleton(str(folder / reference))
        idle = api.load_skyrim_animation(str(folder / "1hm_idle.hkx"))
        assert not idle.track_to_bone_indices and len(skeleton.bones) == idle.num_tracks
        for side in "LR":
            write_take(api, skeleton, idle, view, side, args.output)
            if args.local_oar_output:
                write_local_oar_clips(api, skeleton, idle, folder, view, side, args.local_oar_output)


if __name__ == "__main__":
    main()
