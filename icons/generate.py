#!/usr/bin/env python3
"""Export the approved SVG into desktop and Android icon formats without changing its mark."""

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
# Android adaptive icon: both layers are 108 dp, the monogram lives inside the
# 66 dp safe zone (~60 dp wide), the background bleeds edge to edge.
ANDROID_MIPMAPS = (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192))
ANDROID_MONOGRAM = (
    ("M238 230 V522 A232 232 0 0 0 470 754 H554 A232 232 0 0 0 786 522 V230", "#F5F5F5"),
    ("M314 230 V522 A156 156 0 0 0 470 678 H554 A156 156 0 0 0 710 522 V230", "#ADADAD"),
    ("M390 230 V522 A80 80 0 0 0 470 602 H554 A80 80 0 0 0 634 522 V230", "#7C7C7C"),
)
ANDROID_BACKGROUND = """<?xml version="1.0" encoding="utf-8"?>
<vector xmlns:android="http://schemas.android.com/apk/res/android"
    xmlns:aapt="http://schemas.android.com/aapt"
    android:width="108dp"
    android:height="108dp"
    android:viewportWidth="108"
    android:viewportHeight="108">
  <path android:pathData="M0,0h108v108h-108z">
    <aapt:attr name="android:fillColor">
      <gradient
          android:type="linear"
          android:startX="54"
          android:startY="0"
          android:endX="54"
          android:endY="108"
          android:startColor="#0C0C0C"
          android:endColor="#020202" />
    </aapt:attr>
  </path>
</vector>
"""
ANDROID_ADAPTIVE = """<?xml version="1.0" encoding="utf-8"?>
<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
    <background android:drawable="@drawable/ic_launcher_background" />
    <foreground android:drawable="@drawable/ic_launcher_foreground" />
    <monochrome android:drawable="@drawable/ic_launcher_monochrome" />
</adaptive-icon>
"""


def run(*arguments):
    subprocess.run([str(value) for value in arguments], check=True)


def render(source, size, destination):
    run("rsvg-convert", "-w", size, "-h", size, source, "-o", destination)


def _scaled_source(destination, scale):
    tree = ET.parse(ROOT / "UUUFlashTool.svg")
    root = tree.getroot()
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
    tree.write(destination, encoding="utf-8", xml_declaration=True)


def macos_source():
    """Keep the existing bundle's 824px tile / 100px transparent margin grid."""
    _scaled_source(ROOT / "UUUFlashTool-macos.svg", 824 / 944)


def android_source():
    """Legacy (API 24-25) launcher icon: the tile fills the whole canvas."""
    _scaled_source(ROOT / "UUUFlashTool-android.svg", 1024 / 944)


def write_android_vector(path, strokes):
    scale = 50.0 / (831.68 - 192.32)          # monogram width -> 50dp (corners stay inside the 72dp circle mask)
    # VectorDrawable group matrix: translate + pivot + scale * (point - pivot)
    translate = 54.0 - 512.0
    paths = "\n".join(
        f'    <path android:pathData="{d}" android:fillColor="#00000000" '
        f'android:strokeColor="{color}" android:strokeWidth="44" '
        f'android:strokeLineCap="butt" />'
        for d, color in strokes
    )
    path.write_text(
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<vector xmlns:android="http://schemas.android.com/apk/res/android"\n'
        '    android:width="108dp"\n'
        '    android:height="108dp"\n'
        '    android:viewportWidth="108"\n'
        '    android:viewportHeight="108">\n'
        '  <group\n'
        '      android:pivotX="512"\n'
        '      android:pivotY="512"\n'
        f'      android:scaleX="{scale:.6f}"\n'
        f'      android:scaleY="{scale:.6f}"\n'
        f'      android:translateX="{translate:.6f}"\n'
        f'      android:translateY="{translate:.6f}">\n'
        f'{paths}\n'
        '  </group>\n'
        '</vector>\n',
        encoding="utf-8",
    )


def write_android_resources():
    res = ROOT.parent / "android" / "res"
    android_source()
    svg = ROOT / "UUUFlashTool-android.svg"
    for density, size in ANDROID_MIPMAPS:
        folder = res / f"mipmap-{density}"
        folder.mkdir(parents=True, exist_ok=True)
        render(svg, size, folder / "ic_launcher.png")

    drawable = res / "drawable"
    drawable.mkdir(parents=True, exist_ok=True)
    (drawable / "ic_launcher_background.xml").write_text(ANDROID_BACKGROUND, encoding="utf-8")
    write_android_vector(drawable / "ic_launcher_foreground.xml", ANDROID_MONOGRAM)
    write_android_vector(drawable / "ic_launcher_monochrome.xml",
                         [(d, "#FFFFFF") for d, _ in ANDROID_MONOGRAM])

    anydpi = res / "mipmap-anydpi-v26"
    anydpi.mkdir(parents=True, exist_ok=True)
    (anydpi / "ic_launcher.xml").write_text(ANDROID_ADAPTIVE, encoding="utf-8")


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
        write_android_resources()
        png_dir = ROOT / "png"
        png_dir.mkdir(exist_ok=True)
        for size in PNG_SIZES:
            render(ROOT / "UUUFlashTool.svg", size, png_dir / f"{size}.png")
        # Render each frame directly from the vector; don't shrink a large bitmap.
        run("magick", *(png_dir / f"{size}.png" for size in ICO_SIZES), "-depth", "8", ROOT / "UUUFlashTool.ico")
        print(f"wrote {len(PNG_SIZES)} PNG sizes and UUUFlashTool.ico ({len(ICO_SIZES)} frames)")
        print("wrote android/res adaptive icon and legacy mipmaps")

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
