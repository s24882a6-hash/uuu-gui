#!/usr/bin/env python3
"""Export the approved SVG into desktop icon formats without changing its mark."""

import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parent
SVG_NS = "http://www.w3.org/2000/svg"
ET.register_namespace("", SVG_NS)
PNG_SIZES = (16, 20, 22, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 128, 256, 512, 1024)
ICO_SIZES = (16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 128, 256)
MAC_SLOTS = (
    (16, "icon_16x16.png"), (32, "icon_16x16@2x.png"),
    (32, "icon_32x32.png"), (64, "icon_32x32@2x.png"),
    (128, "icon_128x128.png"), (256, "icon_128x128@2x.png"),
    (256, "icon_256x256.png"), (512, "icon_256x256@2x.png"),
    (512, "icon_512x512.png"), (1024, "icon_512x512@2x.png"),
)


def run(*arguments):
    subprocess.run([str(value) for value in arguments], check=True)


def render(source, size, destination):
    run("rsvg-convert", "-w", size, "-h", size, source, "-o", destination)


def macos_source():
    """Keep the existing bundle's 824px tile / 100px transparent margin grid."""
    tree = ET.parse(ROOT / "UUUFlashTool.svg")
    root = tree.getroot()
    scale = 824 / 944
    artwork = ET.Element(
        f"{{{SVG_NS}}}g",
        {"transform": f"translate(512 512) scale({scale:.16f}) translate(-512 -512)"},
    )
    for element in list(root):
        if element.tag.rsplit("}", 1)[-1] not in {"defs", "title", "desc", "metadata"}:
            root.remove(element)
            artwork.append(element)
    root.append(artwork)
    ET.indent(tree, space="  ")
    tree.write(ROOT / "UUUFlashTool-macos.svg", encoding="utf-8", xml_declaration=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--macos-only", action="store_true", help="export just the macOS SVG and ICNS (used by CI)")
    args = parser.parse_args()
    if not shutil.which("rsvg-convert"):
        parser.error("rsvg-convert is required (librsvg)")
    if args.macos_only and not shutil.which("iconutil"):
        parser.error("--macos-only requires Apple's iconutil")
    if not args.macos_only and not shutil.which("magick"):
        parser.error("magick is required (ImageMagick)")

    macos_source()
    if not args.macos_only:
        png_dir = ROOT / "png"
        png_dir.mkdir(exist_ok=True)
        for size in PNG_SIZES:
            render(ROOT / "UUUFlashTool.svg", size, png_dir / f"{size}.png")
        # Render each frame directly from the vector; don't shrink a large bitmap.
        run("magick", *(png_dir / f"{size}.png" for size in ICO_SIZES), "-depth", "8", ROOT / "UUUFlashTool.ico")
        print(f"wrote {len(PNG_SIZES)} PNG sizes and UUUFlashTool.ico ({len(ICO_SIZES)} frames)")

    if shutil.which("iconutil"):
        with tempfile.TemporaryDirectory(prefix="uuu-icon-", suffix=".iconset") as folder:
            for size, name in MAC_SLOTS:
                render(ROOT / "UUUFlashTool-macos.svg", size, Path(folder) / name)
            run("iconutil", "-c", "icns", folder, "-o", ROOT / "UUUFlashTool.icns")
        print("wrote UUUFlashTool.icns (standard and Retina sizes)")
    else:
        print("ICNS unchanged: run this script on macOS to regenerate it")


if __name__ == "__main__":
    main()
