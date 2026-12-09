"""Draw the handset textures and write mipmapped BGRA DDS files."""

import argparse
from pathlib import Path
import struct

from PIL import Image, ImageDraw, ImageFont


def fixed_screen():
    image = Image.new("RGBA", (512, 1024), "#17121c")
    draw = ImageDraw.Draw(image)
    draw.rounded_rectangle((120, 36, 392, 60), 12, fill="#2c2734")
    draw.ellipse((250, 42, 262, 54), fill="#757183")
    draw.text((256, 145), "Size Scaler", font=ImageFont.load_default(66), fill="#faf5fb", anchor="mm", stroke_width=1)
    draw.rounded_rectangle((18, 235, 494, 995), 44, fill="#f8eff4")
    draw.rounded_rectangle((120, 316, 392, 786), 40, fill="#fae1ec", outline="#f0c3d8", width=4)
    pink = "#b72a65"
    draw.ellipse((218, 365, 294, 441), fill=pink)
    draw.rounded_rectangle((221, 463, 291, 599), 30, fill=pink)
    draw.rounded_rectangle((193, 464, 226, 589), 15, fill=pink)
    draw.rounded_rectangle((286, 464, 319, 589), 15, fill=pink)
    draw.polygon(((221, 526), (291, 526), (323, 630), (189, 630)), fill=pink)
    draw.rounded_rectangle((214, 604, 253, 730), 18, fill=pink)
    draw.rounded_rectangle((259, 604, 298, 730), 18, fill=pink)
    draw.rounded_rectangle((182, 887, 330, 903), 8, fill="#ce7d9e")
    return image.resize((256, 512), Image.Resampling.LANCZOS)


def case_diffuse():
    image = Image.new("RGBA", (64, 128))
    for row in range(image.height):
        for col in range(image.width):
            light = round(12 * (col / (image.width - 1) + row / (image.height - 1)) / 2)
            image.putpixel((col, row), (25 + light, 22 + light, 34 + light, 255))
    return image


def write_dds(path, image):
    levels = [image]
    while levels[-1].size != (1, 1):
        width, height = levels[-1].size
        levels.append(levels[-1].resize((max(1, width // 2), max(1, height // 2)), Image.Resampling.BOX))

    header = struct.pack("<31I", 124, 0x2100F, image.height, image.width, image.width * 4, 0, len(levels),
                         *([0] * 11), 32, 0x41, 0, 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000,
                         0x401008, 0, 0, 0, 0)
    pixels = b"".join(level.tobytes("raw", "BGRA") for level in levels)
    path.write_bytes(b"DDS " + header + pixels)
    with Image.open(path) as decoded:
        assert decoded.size == image.size and decoded.convert("RGBA").tobytes() == image.tobytes()
    assert path.stat().st_size == 128 + sum(level.width * level.height * 4 for level in levels)
    print(f"{path.name}: {image.width}x{image.height}, {len(levels)} mip levels, Pillow byte-for-byte decode")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--preview", type=Path)
    args = parser.parse_args()
    destination = args.package / "textures" / "ScalerPhone"
    destination.mkdir(parents=True, exist_ok=True)
    screen = fixed_screen()
    write_dds(destination / "Screen.dds", screen)
    write_dds(destination / "Case.dds", case_diffuse())
    write_dds(destination / "Flat_n.dds", Image.new("RGBA", (8, 8), (128, 128, 255, 255)))
    if args.preview:
        screen.save(args.preview)
