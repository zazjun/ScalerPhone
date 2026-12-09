"""Render two studio views from the exported 1P OBJ and full-size material PNGs.

Usage: python render_preview.py Handset_back_preview.obj material_pngs output_dir
"""

import argparse
from pathlib import Path
from time import perf_counter

import numpy as np
from PIL import Image


SHAPES = {"ScalerPhoneCase", "ScalerPhoneCamera"}
VIEWS = (
    ("preview_back_front.png", 0, 0, 0),
    ("preview_back_45deg.png", 45, 9, -9),
)


def read_obj(path):
    attributes = {"v": [], "vt": [], "vn": []}
    faces = []
    group = None
    for line in path.read_text(encoding="utf-8").splitlines():
        tag, *fields = line.split() or [""]
        if tag in attributes:
            attributes[tag].append([float(field) for field in fields])
        elif tag in {"g", "o"}:
            group = fields[0]
        elif tag == "f" and group in SHAPES:
            triangle = [[int(index) - 1 for index in vertex.split("/")] for vertex in fields]
            if len(triangle) != 3 or any(len(vertex) != 3 or min(vertex) < 0 for vertex in triangle):
                raise ValueError("Expected triangular OBJ faces with positive v/vt/vn indices")
            faces.append(triangle)
    if not faces:
        raise ValueError("OBJ contains no ScalerPhoneCase or ScalerPhoneCamera faces")
    indices = np.asarray(faces)
    return tuple(np.asarray(attributes[tag], dtype=np.float32)[indices[..., axis]]
                 for axis, tag in enumerate(("v", "vt", "vn")))


def load_maps(directory):
    # Mips reduce aliasing in the grain and the fine optical machining at grazing angles.
    levels = []
    for name, mode in (("albedo", "RGB"), ("normal", "RGB"), ("rmaos", "RGBA")):
        with Image.open(directory / f"{name}.png") as source:
            image = source.convert(mode)
        maps = [np.asarray(image)]
        while min(image.size) > 64:
            size = tuple(n // 2 for n in image.size)
            if mode == "RGBA":
                # The fourth RMAOS channel is an independent signal, not image opacity.
                image = Image.merge(mode, [channel.resize(size, Image.Resampling.BOX) for channel in image.split()])
            else:
                image = image.resize(size, Image.Resampling.BOX)
            maps.append(np.asarray(image))
        levels.append(maps)
    if any(len(maps) != len(levels[0]) or maps[0].shape[:2] != levels[0][0].shape[:2] for maps in levels):
        raise ValueError("Albedo, normal and RMAOS maps must have the same dimensions")
    return levels


def dot(a, b):
    return np.einsum("...i,...i->...", a, b)


def unit(v):
    return v / np.sqrt(np.maximum(dot(v, v), 1e-10))[..., None]


def sample_bilinear(image, uv):
    height, width = image.shape[:2]
    xy = np.clip(uv * np.float32([width, height]) - 0.5, 0, np.float32([width - 1, height - 1]))
    origin = xy.astype(np.int32)
    x, y = origin.T
    x1, y1 = np.minimum(x + 1, width - 1), np.minimum(y + 1, height - 1)
    u, v = (xy - origin.astype(np.float32)).T[..., None]
    top = image[y, x] * (1 - u) + image[y, x1] * u
    bottom = image[y1, x] * (1 - u) + image[y1, x1] * u
    return (top * (1 - v) + bottom * v) / 255


def sample_maps(levels, uv, mips):
    result = [np.empty((len(uv), channels), dtype=np.float32) for channels in (3, 3, 4)]
    for level in np.unique(mips):
        selected = mips == level
        coords = uv[selected]
        for output, pyramid in zip(result, levels, strict=True):
            output[selected] = sample_bilinear(pyramid[level], coords)
    return result


def camera_basis(azimuth, elevation, roll):
    yaw, pitch, tilt = np.radians([azimuth, elevation, roll])
    view = np.float32([np.sin(yaw) * np.cos(pitch), np.sin(pitch), -np.cos(yaw) * np.cos(pitch)])
    right = unit(np.cross(np.float32([0, 1, 0]), view))
    up = np.cross(view, right)
    return np.array([right * np.cos(tilt) + up * np.sin(tilt),
                     up * np.cos(tilt) - right * np.sin(tilt), view], dtype=np.float32)


def rasterize(projected, visible, width, height):
    depth = np.full((height, width), -np.inf, dtype=np.float32)
    face = np.full((height, width), -1, dtype=np.int32)
    bary = np.empty((height, width, 2), dtype=np.float32)
    xs, ys = (np.arange(length, dtype=np.float32) + 0.5 for length in (width, height))
    for i in np.flatnonzero(visible):
        tri = projected[i]
        (x0, y0), (x1, y1) = np.clip([np.floor(tri[:, :2].min(0)),
                                     np.ceil(tri[:, :2].max(0))], 0, [width, height]).astype(int)
        if x0 >= x1 or y0 >= y1:
            continue
        a = tri[0]
        e, f = tri[1:] - a
        determinant = e[0] * f[1] - e[1] * f[0]
        if abs(determinant) < 1e-6:
            continue
        dx, dy = xs[None, x0:x1] - a[0], ys[y0:y1, None] - a[1]
        b = (dx * f[1] - dy * f[0]) / determinant
        c = (dy * e[0] - dx * e[1]) / determinant
        z = a[2] + b * e[2] + c * f[2]
        box = np.s_[y0:y1, x0:x1]
        covered = (b >= -1e-6) & (c >= -1e-6) & (b + c <= 1 + 1e-6) & (z > depth[box])
        depth[box][covered] = z[covered]
        face[box][covered] = i
        bary[box][covered] = np.column_stack((b[covered], c[covered]))
    return face, bary


def texture_frames(positions, uv, projected, levels):
    ab, ac = positions[:, 1] - positions[:, 0], positions[:, 2] - positions[:, 0]
    uab, uac = uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0]
    det = uab[:, 0] * uac[:, 1] - uab[:, 1] * uac[:, 0]
    sign = np.where(det < 0, -1, 1).astype(np.float32)[:, None]
    tangents = unit(sign * (ab * uac[:, 1, None] - ac * uab[:, 1, None]))
    bitangents = unit(sign * (ac * uab[:, 0, None] - ab * uac[:, 0, None]))

    # Estimate the texel footprint from the UV derivatives in screen space.
    p, q = (projected[:, i, :2] - projected[:, 0, :2] for i in (1, 2))
    area = np.maximum(np.abs(p[:, 0] * q[:, 1] - p[:, 1] * q[:, 0]), 1e-5)
    dx = uab * q[:, 1, None] - uac * p[:, 1, None]
    dy = uac * p[:, 0, None] - uab * q[:, 0, None]
    texels = np.float32(levels[0][0].shape[1::-1])
    footprint_uv = np.hypot(dx, dy) * texels / area[:, None]
    # Preserve narrow bands across the frame where V is much more foreshortened than U.
    footprint = np.maximum(footprint_uv.min(axis=1), footprint_uv.max(axis=1) / 6)
    mips = np.clip(np.log2(np.maximum(1, footprint)), 0, len(levels[0]) - 1).astype(np.int32)
    return tangents, bitangents, mips


def shade(points, normal, albedo, material, basis):
    color = np.where(albedo <= 0.04045, albedo / 12.92, ((albedo + 0.055) / 1.055) ** 2.4)
    roughness, metal, ao, specular = material.T[..., None]
    f0 = 0.04 * specular * (1 - metal) + color * metal
    right, up, view = basis
    nv = np.clip(dot(normal, view), 0.01, 1)[:, None]

    ambient = 0.35 + 0.18 * np.clip(dot(normal, up), -1, 1)[:, None]
    light_sum = ao * (color * (1 - metal) * ambient + f0 * (0.16 + 0.12 * nv + 0.25 * metal))
    # Reflect a nearby studio strip across the flat glass. Directional lights
    # alone give the entire rear cap the same specular response.
    reflected = 2 * nv * normal - view
    distance = (7.5 + points[:, 2:3]) / np.maximum(-reflected[:, 2:3], 0.001)
    hit = points[:, :2] + distance * reflected[:, :2] + (7.5 / -view[2]) * view[:2]
    x, y = hit.T[..., None]
    width = 0.75 + 6 * roughness ** 2
    strip = np.exp(-((x + 1.15 - 0.28 * y) / width) ** 2 - ((y - 1.7) / 4.8) ** 2)
    fresnel = f0 + (1 - f0) * (1 - nv) ** 5
    light_sum += 0.90 * fresnel * strip * (0.75 / width) * ao

    fill = (0.28, -0.20, 0.94) if view[0] < 0.1 else (0.97, -0.16, 0.23)
    # GGX Cook-Torrance with Schlick Fresnel and a finite-source highlight width.
    lights = (
        ((-0.28, 0.44, 0.86), (2.8, 2.67, 2.54), 0.20),
        (fill, (0.18, 0.21, 0.25), 0.095),
        ((-0.90, 0.24, -0.37), (1.35, 1.58, 1.97), 0.24),
    )
    for coordinates, radiance, softness in lights:
        direction = unit(np.float32(coordinates) @ basis)
        half = unit(view + direction)
        nl = np.clip(dot(normal, direction), 0, 1)[:, None]
        nh = np.clip(dot(normal, half), 0, 1)[:, None]
        vh = np.clip(dot(view, half), 0, 1)
        alpha2 = roughness ** 4 + softness ** 2
        distribution = alpha2 / (np.pi * ((alpha2 - 1) * nh * nh + 1) ** 2)
        visibility = 0.5 / np.maximum(nl * np.sqrt(nv * nv * (1 - alpha2) + alpha2)
                                     + nv * np.sqrt(nl * nl * (1 - alpha2) + alpha2), 1e-5)
        fresnel = f0 + (1 - f0) * (1 - vh) ** 5
        diffuse = (1 - fresnel) * color * (1 - metal) / np.pi
        light_sum += (diffuse * (0.62 + 0.38 * ao) + distribution * visibility * fresnel) * nl * np.float32(radiance)

    mapped = -np.expm1(-1.10 * light_sum)
    srgb = np.where(mapped <= 0.0031308, 12.92 * mapped, 1.055 * mapped ** (1 / 2.4) - 0.055)
    return np.rint(np.clip(srgb, 0, 1) * 255).astype(np.uint8)


def backdrop(width, height):
    x = np.linspace(-1, 1, width, dtype=np.float32)[None, :]
    y = np.linspace(-1, 1, height, dtype=np.float32)[:, None]
    glow = np.exp(-0.81 * (x + 0.27) ** 2 - 0.50 * (y + 0.30) ** 2)
    shadow = np.exp(-((x - 0.09) / 0.35) ** 2 - ((y - 0.84) / 0.059) ** 2)
    value = 94 + 69 * glow - 30 * shadow
    return np.rint(value[..., None] + np.float32([-5, 0, 7])).astype(np.uint8)


def interpolate(values, indices, b, c):
    a, ab, ac = values[indices].transpose(1, 0, 2)
    return a + b * (ab - a) + c * (ac - a)


def render(mesh, maps, output_size, aa, angles):
    positions, uv, normals = mesh
    width, height = (dimension * aa for dimension in output_size)
    basis = camera_basis(*angles)
    projected = positions @ basis.T
    projected[..., 1] *= -1
    low, high = projected[..., :2].min(axis=(0, 1)), projected[..., :2].max(axis=(0, 1))
    scale = min(np.float32([width * 0.79, height * 0.81]) / (high - low))
    projected[..., :2] = (projected[..., :2] - (low + high) / 2) * scale + np.float32([width / 2, height * 0.48])
    geometric = np.cross(positions[:, 1] - positions[:, 0], positions[:, 2] - positions[:, 0])
    visible = dot(geometric, basis[2]) > 1e-8
    face, bary = rasterize(projected, visible, width, height)
    tangents, bitangents, mips = texture_frames(positions, uv, projected, maps)
    center = (positions.min(axis=(0, 1)) + positions.max(axis=(0, 1))) / 2

    image = backdrop(width, height)
    for y in range(0, height, 96):
        rows = slice(y, y + 96)
        keep = face[rows] >= 0
        ids = face[rows][keep]
        b, c = bary[rows][keep].T[..., None]
        points = interpolate(positions, ids, b, c) - center
        tex = interpolate(uv, ids, b, c)
        n = unit(interpolate(normals, ids, b, c))
        albedo, normal, material = sample_maps(maps, tex, mips[ids])
        normal = normal * 2 - 1
        t = unit(tangents[ids] - dot(n, tangents[ids])[:, None] * n)
        cross = np.cross(n, t)
        v_sign = np.where(dot(cross, bitangents[ids]) < 0, -1, 1).astype(np.float32)[:, None]
        # The OBJ follows NIF's top-left V convention. Atlas green encodes the opposite of +V.
        mapped = unit(n * normal[:, 2:3] + t * normal[:, :1] - cross * v_sign * normal[:, 1:2])
        image[rows][keep] = shade(points, mapped, albedo, material, basis)
    result = Image.fromarray(image)
    return result.resize(output_size, Image.Resampling.LANCZOS) if aa > 1 else result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("obj", type=Path)
    parser.add_argument("preview_dir", type=Path, help="atlas PNG directory from build_pbr_textures.py --preview-dir")
    parser.add_argument("output_dir", type=Path)
    parser.add_argument("--size", type=int, nargs=2, metavar=("WIDTH", "HEIGHT"), default=(1200, 1600))
    parser.add_argument("--aa", type=int, choices=(1, 2), default=2, help="supersampling factor (default: 2)")
    args = parser.parse_args()
    if min(args.size) <= 0:
        parser.error("--size requires two positive dimensions")
    started = perf_counter()
    try:
        mesh = read_obj(args.obj)
        maps = load_maps(args.preview_dir)
        args.output_dir.mkdir(parents=True, exist_ok=True)
        for name, *angles in VIEWS:
            output = args.output_dir / name
            render(mesh, maps, tuple(args.size), args.aa, angles).save(output, compress_level=3)
            print(f"Wrote {output}")
        print(f"Rendered both views in {perf_counter() - started:.2f}s.")
    except (OSError, ValueError, IndexError) as error:
        parser.exit(1, f"Error: {error}\n")


if __name__ == "__main__":
    main()
