"""Build the ScalerPhone Case/Camera TruePBR UV atlas and ParallaxGen rule."""

import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
from time import perf_counter
from uuid import uuid4

import numpy as np
from PIL import Image


SIZE = 4096
DEFAULT_TEXCONV = Path(os.environ.get("SCALER_TEXCONV", "texconv.exe"))
TEXTURE_DIR = Path("textures/pbr/ScalerPhone")
STANDARD_DIR = Path("textures/ScalerPhone")
RULE_PATH = Path("PBRNifPatcher/ScalerPhone/Case.json")
RULE = [{
    "texture": r"ScalerPhone\Case",
    "emissive": False,
    "parallax": False,
    "subsurface_foliage": False,
    "subsurface": False,
    "specular_level": 0.04,
    "subsurface_color": [1, 1, 1],
    "roughness_scale": 1.0,
    "subsurface_opacity": 1.0,
    "displacement_scale": 0.0,
    "nif_filter": "Handset",
}]

DDS_FORMATS = (
    ("Case", "BC7_UNORM_SRGB", 99, ("-srgbi",)),
    ("Case_n", "BC7_UNORM", 98, ("-sepalpha",)),
    ("Case_rmaos", "BC7_UNORM", 98, ("-sepalpha",)),
)

# Keep the original 1024px normal-map relief strength at any atlas resolution.
BODY_RELIEF = 4.5 / 1024


def smoothstep(start, end, value):
    t = np.clip((value - start) / (end - start), 0, 1)
    return t * t * (3 - 2 * t)


def rounded_box(x, y, half_width, half_height, radius):
    dx = np.abs(x) - (half_width - radius)
    dy = np.abs(y) - (half_height - radius)
    return np.hypot(np.maximum(dx, 0), np.maximum(dy, 0)) + np.minimum(np.maximum(dx, dy), 0) - radius


def height_to_normal(height, step):
    down, right = np.gradient(height, step)
    # Tangent-space Y points up, so dy = -down and DirectX green encodes -dy.
    inverse_length = 1 / np.sqrt(right * right + down * down + 1)
    normal = np.empty((*height.shape, 3), dtype=np.uint8)
    normal[..., 0] = np.rint((1 - right * inverse_length) * 127.5)
    normal[..., 1] = np.rint((1 + down * inverse_length) * 127.5)
    normal[..., 2] = np.rint((1 + inverse_length) * 127.5)
    return normal


class AtlasTile:
    def __init__(self, maps, coordinates, bounds):
        self.step = 1 / len(coordinates)
        u0, u1, v0, v1 = np.searchsorted(coordinates, bounds)
        self.u = coordinates[None, u0:u1]
        self.v = coordinates[v0:v1, None]
        self.albedo, self.normal, self.rmaos = (image[v0:v1, u0:u1] for image in maps)
        self.height = np.zeros(self.albedo.shape[:2], dtype=np.float32)

    def inside(self, distance, width=None):
        aa = self.step * 0.65 if width is None else width
        return 1 - smoothstep(-aa, aa, distance)

    def paint(self, color, roughness, metallic=0.0, ao=1.0, specular=1.0, mask=None):
        packed = tuple(round(value * 255) for value in (roughness, metallic, ao, specular))
        if mask is None:
            self.albedo[:] = color
            self.rmaos[:] = packed
        else:
            covered = mask > 0
            weight = mask[covered, None]
            self.albedo[covered] = np.rint(self.albedo[covered] * (1 - weight) + weight * color)
            self.rmaos[covered] = np.rint(self.rmaos[covered] * (1 - weight) + weight * packed)

    def occlude(self, factor):
        self.rmaos[..., 2] = np.rint(self.rmaos[..., 2] * factor)


def bead_blast(tile, rng, color, roughness, metallic):
    tile.paint(color, roughness, metallic)
    grain = rng.random(tile.height.shape, dtype=np.float32) - 0.5
    for channel in range(3):
        tile.albedo[..., channel] = np.rint(color[channel] + 8 * grain)
    tile.rmaos[..., 0] = np.rint(255 * (roughness + 0.04 * grain))
    tile.height += 0.14 * tile.step * grain


def backplate(tile):
    u = np.clip((tile.u - 0.02) / 0.46, 0, 1)
    v = np.clip((tile.v - 0.02) / 0.96, 0, 1)
    gloss = 16 + 10 * (1 - 2 * np.abs(u - 0.5)) ** 0.6 + 5 * (1 - v)
    tile.paint(gloss[..., None] * (0.94, 0.98, 1.12), 0.024)
    # BackUV reverses X and Y. Only the transplanted island casts contact AO here.
    x = (0.25 - tile.u) * (4.96 / 0.46)
    y = (0.50 - tile.v) * (10.24 / 0.96)
    island = rounded_box(x - 1.08, y - 3.52, 1.06, 1.18, 0.42)
    tile.occlude(0.65 + 0.35 * smoothstep(0, 0.10, island))


def front_bezel(tile):
    tile.paint((9, 10, 13), 0.024)
    slit = np.maximum(np.abs(tile.u - 0.63) - 0.022, np.abs(tile.v - 0.028) - 0.0025)
    recess = tile.inside(slit)
    tile.paint((28, 28, 28), 0.55, ao=0.30, specular=0.83, mask=recess)
    tile.height -= 0.30 * BODY_RELIEF * recess


def mid_frame(tile):
    v = (tile.v - 0.02) / 0.16
    sheen = 30 + 18 * np.sin(np.clip(v, 0, 1) * np.pi)
    tile.paint(sheen[..., None] * (0.94, 0.98, 1.10), 0.157, 0.86)


def side_buttons(tile):
    v = (tile.v - 0.20) / 0.14
    sheen = 42 + 20 * np.sin(np.clip(v, 0, 1) * np.pi)
    tile.paint(sheen[..., None] * (0.94, 0.98, 1.12), 0.106, 0.86)


def bottom_edge(tile):
    tile.paint((32, 34, 40), 0.157, 0.86)
    x, y = np.abs(tile.u - 0.87), np.abs(tile.v - 0.42)
    port = np.hypot(np.maximum(x - 0.018, 0), y)
    tile.paint((68, 72, 82), 0.060, 0.90, mask=tile.inside(port - 0.0155))
    cavity = tile.inside(port - 0.0115)
    tile.paint((5, 5, 5), 0.85, ao=0.18, specular=0.57, mask=cavity)
    tile.height -= 0.60 * BODY_RELIEF * cavity

    tongue = tile.inside(np.maximum(x - 0.018, y - 0.0024))
    tile.paint((38, 40, 46), 0.85, ao=0.32, specular=0.57, mask=tongue)
    tile.height += 0.35 * BODY_RELIEF * tongue

    for center, radius in ((0.808, 0.0030), *((0.916 + k * 0.0105, 0.0033) for k in range(5))):
        bore = tile.inside(np.hypot(tile.u - center, y) - radius)
        tile.paint((6, 6, 6), 0.85, ao=0.18, specular=0.57, mask=bore)
        tile.height -= 0.50 * BODY_RELIEF * bore


def camera_island(tile, rng):
    bead_blast(tile, rng, (46, 49, 54), 0.43, 0.78)
    # The top cap ends at the 0.075-unit inset. Its adjoining bevel occupies the outer UV border.
    x = (0.63 - tile.u) * (2.12 / 0.22)
    y = (0.75 - tile.v) * (2.36 / 0.46)
    edge = rounded_box(x, y, 1.06 - 0.075, 1.18 - 0.075, 0.42 - 0.075)
    tile.paint((64, 68, 75), 0.28, 0.88, mask=smoothstep(-0.006, 0.014, edge))
    pill = rounded_box(x - 0.42, y, 0.43, 0.90, 0.42)
    upper = np.hypot(x + 0.50, y - 0.46) - 0.185
    lower = np.hypot(x + 0.50, y + 0.46) - 0.185
    tile.occlude(0.65 + 0.35 * smoothstep(0, 0.055, np.minimum(pill, np.minimum(upper, lower))))


def pill_window(tile):
    tile.paint((10, 11, 13), 0.05)
    x = (0.81 - tile.u) * (0.43 / 0.05)
    y = (0.86 - tile.v) * (0.90 / 0.11)
    edge = rounded_box(x, y, 0.414, 0.884, 0.404)
    tile.paint((19, 21, 24), 0.20, 0.86, mask=smoothstep(-0.004, 0.009, edge))
    contact = np.hypot(x, np.abs(y) - 0.46) - 0.365
    tile.occlude(0.62 + 0.38 * smoothstep(0, 0.035, contact))


def camera_lens(tile):
    x, y = (tile.u - 0.86) / 0.094, (tile.v - 0.62) / 0.094
    radius = np.hypot(x, y)
    tile.paint((35, 38, 42), 0.20, 0.86)
    tile.paint((53, 56, 61), 0.20, 0.86, mask=tile.inside((radius - 0.94) * 0.094))
    lip = tile.inside((radius - 0.79) * 0.094)
    tile.paint((24, 26, 30), 0.22, 0.86, ao=0.68, mask=lip)
    glass = tile.inside((radius - 0.716) * 0.094)
    tile.paint((9, 12, 16), 0.04, mask=glass)
    tile.occlude(1 - 0.32 * np.exp(-np.square((radius - 0.71) / 0.045)))

    # A muted coating tint and a faint asymmetric pupil reflection under the glass.
    pupil = 1 - smoothstep(0.18, 0.26, radius)
    arc = np.exp(-np.square((radius - 0.32) / 0.051)) * smoothstep(-0.35, 0.24, -x - y)
    glint = np.exp(-np.square((x + 0.085) / 0.065) - np.square((y + 0.10) / 0.038))
    tint = (0.25 * pupil + 0.6 * arc + glint) * glass
    tile.albedo[:] = np.rint(tile.albedo + tint[..., None] * (11, 19, 24))
    tile.height += 0.00007 * np.cos(radius * (2 * np.pi * 63)) * lip * (1 - glass)


def led_flash(tile, rng):
    radius = np.hypot(tile.u - 0.93, tile.v - 0.80) / 0.048
    tile.paint((71, 74, 79), 0.26, 0.88)
    diffuser = tile.inside((radius - 0.88) * 0.048)
    tile.paint((236, 232, 222), 0.36, mask=diffuser)
    pores = rng.random(tile.height.shape, dtype=np.float32) - 0.5
    fresnel = np.cos(radius * (2 * np.pi * 16))
    detail = (3 * pores + 1.6 * fresnel - 15 * smoothstep(0.35, 0.9, radius)) * diffuser
    tile.albedo[:] = np.rint(tile.albedo + detail[..., None])
    tile.height += (0.000039 * fresnel + 0.12 * tile.step * pores) * diffuser


def black_sensor(tile):
    radius = np.hypot(tile.u - 0.93, tile.v - 0.925) / 0.048
    tile.paint((34, 36, 40), 0.22, 0.86)
    tile.paint((0, 0, 0), 0.05, mask=tile.inside((radius - 0.88) * 0.048))
    tile.occlude(1 - 0.36 * np.exp(-np.square((radius - 0.82) / 0.065)))


def generate_maps(size):
    coordinates = (np.arange(size, dtype=np.float32) + 0.5) / size
    maps = tuple(np.empty((size, size, channels), dtype=np.uint8) for channels in (3, 3, 4))
    rng = np.random.default_rng(970)
    # Leave space outside each mapped shape for texture filtering and mip generation.
    tiles = (
        ((0.00, 0.50, 0.00, 1.00), backplate, ()),
        ((0.50, 0.75, 0.00, 0.50), front_bezel, ()),
        ((0.50, 0.75, 0.50, 1.00), camera_island, (rng,)),
        ((0.75, 1.00, 0.00, 0.19), mid_frame, ()),
        ((0.75, 1.00, 0.19, 0.35), side_buttons, ()),
        ((0.75, 1.00, 0.35, 0.50), bottom_edge, ()),
        ((0.75, 1.00, 0.50, 0.73), camera_lens, ()),
        ((0.75, 0.87, 0.73, 1.00), pill_window, ()),
        ((0.87, 1.00, 0.73, 0.8625), led_flash, (rng,)),
        ((0.87, 1.00, 0.8625, 1.00), black_sensor, ()),
    )
    for bounds, paint, args in tiles:
        tile = AtlasTile(maps, coordinates, bounds)
        paint(tile, *args)
        tile.normal[:] = height_to_normal(tile.height, tile.step)
    return tuple(Image.fromarray(image) for image in maps)


def find_texconv(explicit):
    if explicit is not None:
        path = explicit.resolve()
        if path.is_file():
            return path
        raise FileNotFoundError(f"texconv does not exist: {path}")
    if DEFAULT_TEXCONV.is_file():
        return DEFAULT_TEXCONV
    on_path = shutil.which("texconv.exe")
    if on_path:
        return Path(on_path).resolve()
    raise FileNotFoundError("texconv.exe was not found. Pass --texconv <path>.")


def verify_dds(path, size, dxgi):
    with path.open("rb") as stream:
        header = stream.read(148)
    if len(header) != 148 or header[:4] != b"DDS " or header[84:88] != b"DX10":
        raise ValueError(f"{path.name}: missing DDS/DX10 header")
    header_size, _, height, width, _, _, mips = struct.unpack_from("<7I", header, 4)
    pixel_format_size, pixel_format_flags = struct.unpack_from("<2I", header, 76)
    format_id, dimension, misc_flag, array_size, _ = struct.unpack_from("<5I", header, 128)
    levels = size.bit_length()
    if (width, height, mips, format_id) != (size, size, levels, dxgi):
        raise ValueError(f"{path.name}: got {width}x{height}, {mips} mips, DXGI {format_id}; "
                         f"expected {size}x{size}, {levels} mips, DXGI {dxgi}")
    mip_bytes = sum(16 * max(1, ((size >> level) + 3) // 4) ** 2 for level in range(levels))
    if ((header_size, pixel_format_size, dimension, misc_flag, array_size) != (124, 32, 3, 0, 1)
            or not pixel_format_flags & 4 or path.stat().st_size != 148 + mip_bytes):
        raise ValueError(f"{path.name}: malformed BC7 2D texture or mip payload")


def save_previews(directory, images):
    albedo, normal, rmaos = images
    layers = (
        ("albedo", albedo), ("normal", normal), ("roughness", rmaos.getchannel("R")),
        ("metallic", rmaos.getchannel("G")), ("ao", rmaos.getchannel("B")),
    )
    directory.mkdir(parents=True, exist_ok=True)
    for name, image in layers:
        image.resize((1024, 1024), Image.Resampling.LANCZOS).save(directory / f"{name}.png")


def save_renderer_maps(directory, images):
    directory.mkdir(parents=True, exist_ok=True)
    for name, image in zip(("albedo", "normal", "rmaos"), images, strict=True):
        image.save(directory / f"{name}.png", compress_level=1)


def encode_dds(stage, image, spec, texconv):
    stem, target_format, dxgi, flags = spec
    source = stage / f"{stem}.png"
    image.save(source, compress_level=1)
    subprocess.run(
        [str(texconv), "-f", target_format, *flags, "-m", "0", "-y",
         "-o", str(stage), str(source)],
        check=True, capture_output=True,
    )
    verify_dds(stage / f"{stem}.dds", image.width, dxgi)


def build_package(package, texconv, images):
    package.mkdir(parents=True, exist_ok=True)
    stage = package / f".scalerphone-pbr-{uuid4().hex}"
    stage.mkdir()
    try:
        for image, spec in zip(images, DDS_FORMATS, strict=True):
            encode_dds(stage, image, spec, texconv)
        rule = stage / "Case.json"
        rule.write_text(json.dumps(RULE, indent=2) + "\n", encoding="utf-8")
        (package / TEXTURE_DIR).mkdir(parents=True, exist_ok=True)
        (package / RULE_PATH.parent).mkdir(parents=True, exist_ok=True)
        for stem, _, _, _ in DDS_FORMATS:
            (stage / f"{stem}.dds").replace(package / TEXTURE_DIR / f"{stem}.dds")
        rule.replace(package / RULE_PATH)
    finally:
        shutil.rmtree(stage)


def standard_normal(normal, rmaos):
    # Skyrim's standard lighting reads specular strength from the normal map alpha.
    roughness = np.asarray(rmaos.getchannel("R"), dtype=np.float32) / 255
    strength = np.asarray(rmaos.getchannel("A"), dtype=np.float32) / 255
    alpha = np.rint((0.12 + 0.80 * (1 - roughness) ** 2) * strength * 255).astype(np.uint8)
    standard = normal.copy()
    standard.putalpha(Image.fromarray(alpha))
    return standard


def export_standard(package, texconv, images, diffuse_dds=None):
    destination = package / STANDARD_DIR
    destination.mkdir(parents=True, exist_ok=True)
    stage = destination / f".scalerphone-standard-{uuid4().hex}"
    stage.mkdir()
    try:
        albedo, normal, rmaos = images
        if diffuse_dds is None:
            encode_dds(stage, albedo, DDS_FORMATS[0], texconv)
        else:
            shutil.copyfile(diffuse_dds, stage / "Case.dds")
        encode_dds(stage, standard_normal(normal, rmaos), DDS_FORMATS[1], texconv)
        for name in ("Case.dds", "Case_n.dds"):
            (stage / name).replace(destination / name)
    finally:
        shutil.rmtree(stage)


def fast_self_test():
    # Exercise the procedural materials directly. Full DDS exports validate headers and mip payloads.
    size = 512
    albedo, normal, rmaos = generate_maps(size)

    def at(image, u, v):
        return image.getpixel((int(u * size), int(v * size)))

    samples = (
        ("piano-black backplate", 0.34, 0.56, (6, 0, 255, 255)),
        ("deco cap", 0.658, 0.75, (110, 199, 255, 255)),
        ("deco bevel", 0.521, 0.75, (71, 224, 255, 255)),
        ("gunmetal frame", 0.85, 0.10, (40, 219, 255, 255)),
        ("side button", 0.87, 0.27, (27, 219, 255, 255)),
        ("front bezel", 0.55, 0.10, (6, 0, 255, 255)),
        ("USB-C cavity", 0.87, 0.412, (217, 0, 46, 145)),
        ("speaker bore", 0.916, 0.42, (217, 0, 46, 145)),
        ("lens bezel", 0.94, 0.62, (51, 219, 255, 255)),
        ("main lens glass", 0.86, 0.62, (10, 0, 255, 255)),
        ("pill glass", 0.81, 0.86, (13, 0, 255, 255)),
        ("LED diffuser", 0.93, 0.80, (92, 0, 255, 255)),
        ("black sensor", 0.93, 0.925, (13, 0, 255, 255)),
    )
    for label, u, v, target in samples:
        sample = at(rmaos, u, v)
        if max(abs(actual - expected) for actual, expected in zip(sample, target, strict=True)) > 9:
            raise ValueError(f"self-test: unexpected RMAOS sample for {label}: {sample}")
    if at(albedo, 0.85, 0.10) != (45, 47, 52) or at(albedo, 0.87, 0.27) != (58, 60, 69):
        raise ValueError("self-test: original frame and button colors")
    if at(albedo, 0.55, 0.10) != (9, 10, 13) or at(albedo, 0.87, 0.412) != (5, 5, 5):
        raise ValueError("self-test: original bezel and USB-C cavity colors")
    deco = at(albedo, 0.658, 0.75)
    if not 42 <= deco[0] <= 50 or at(albedo, 0.81, 0.86)[0] >= deco[0]:
        raise ValueError("self-test: graphite deco and glossy-black pill contrast")
    r, g, b = at(albedo, 0.93, 0.80)
    if not r >= 230 or not r > g > b or at(albedo, 0.93, 0.925) != (0, 0, 0):
        raise ValueError("self-test: LED and IR albedo tiles")
    r, g, b = at(albedo, 0.852, 0.611)
    if not b > g > r or b - r < 10:
        raise ValueError("self-test: missing cool lens coating glint")
    if at(rmaos, 0.25 - 1.08 * 0.46 / 4.96, 0.50 - 3.52 * 0.96 / 10.24)[2] >= 180:
        raise ValueError("self-test: missing deco contact AO")
    rising = np.broadcast_to(np.arange(3, dtype=np.float32)[:, None], (3, 3))
    if height_to_normal(rising, 1)[1, 1, 1] <= 128:
        raise ValueError("self-test: normal green channel orientation")
    legacy = standard_normal(normal, rmaos)
    # Cover the former fingerprint center, rim and surrounding panel in every channel.
    xs = np.arange(int(0.21 * size), int(0.29 * size))
    ys = np.arange(int(0.29 * size), int(0.40 * size))
    u = (xs[None, :] + 0.5) / size
    v = (ys[:, None] + 0.5) / size
    gloss = 16 + 10 * (1 - 2 * np.abs((u - 0.02) / 0.46 - 0.5)) ** 0.6 + 5 * (0.98 - v) / 0.96
    expected = (gloss[..., None] * (0.94, 0.98, 1.12)).astype(np.uint8)
    region = np.ix_(ys, xs)
    if (np.max(np.abs(np.asarray(albedo)[region].astype(int) - expected)) > 1
            or not np.all(np.asarray(normal)[region] == (128, 128, 255))
            or not np.all(np.asarray(rmaos)[region] == (6, 0, 255, 255))
            or not np.all(np.asarray(legacy)[region] == (128, 128, 255, 225))):
        raise ValueError("self-test: rear center must continue the unbroken glossy-black finish")
    glass = at(legacy, 0.86, 0.62)
    if glass[:3] != at(normal, 0.86, 0.62) or glass[3] <= at(legacy, 0.658, 0.75)[3]:
        raise ValueError("self-test: fallback normal or specular alpha")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output_package", type=Path, nargs="?", help="TruePBR MO2 override package root")
    parser.add_argument("--texconv", type=Path, help="path to texconv.exe")
    parser.add_argument("--export-standard", type=Path, metavar="DIR", help="standard MO2 override package root")
    parser.add_argument("--preview-dir", type=Path, metavar="DIR", help="full 4K PNG inputs for render_preview.py")
    parser.add_argument("--previews", type=Path, help="directory for 1024x1024 PNG channel previews")
    parser.add_argument("--fast-self-test", action="store_true", help="check material samples in memory")
    args = parser.parse_args()
    has_output = any((args.output_package, args.export_standard, args.preview_dir, args.previews))
    if args.fast_self_test == has_output:
        parser.error("specify an output or --fast-self-test")

    started = perf_counter()
    try:
        if args.fast_self_test:
            fast_self_test()
            print(f"Fast self-test passed (512x512 material and fallback checks, {perf_counter() - started:.2f}s).")
            return
        if args.output_package or args.export_standard:
            texconv = find_texconv(args.texconv)
        images = generate_maps(SIZE)
        diffuse_dds = None
        if args.output_package:
            package = args.output_package.resolve()
            build_package(package, texconv, images)
            diffuse_dds = package / TEXTURE_DIR / "Case.dds"
            print(f"Wrote 3 verified {SIZE}x{SIZE} BC7 textures and the TruePBR rule to {package}")
        if args.export_standard:
            standard = args.export_standard.resolve()
            export_standard(standard, texconv, images, diffuse_dds)
            print(f"Wrote 2 verified {SIZE}x{SIZE} BC7 fallback textures to {standard}")
        if args.preview_dir:
            save_renderer_maps(args.preview_dir, images)
        if args.previews:
            save_previews(args.previews, images)
        print(f"Texture generation completed in {perf_counter() - started:.2f}s.")
    except subprocess.CalledProcessError as error:
        details = (error.stderr or error.stdout).decode(errors="replace").strip()
        parser.exit(1, f"texconv failed (exit {error.returncode}): {details}\n")
    except (OSError, ValueError) as error:
        parser.exit(1, f"Error: {error}\n")


if __name__ == "__main__":
    main()
