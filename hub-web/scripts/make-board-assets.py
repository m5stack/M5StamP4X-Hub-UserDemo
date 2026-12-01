#!/usr/bin/env python3
"""Build the 3D board assets from the design sources in 照片素材/.

Inputs
  STAMP-P4X-HUB-20260730.stp      enclosure CAD (NX export, mm)
  StamP4X Hub 产品贴纸 转曲.cdr     sticker artwork (CorelDRAW, curves)

Outputs (hub-web/public/board/)
  hub.bin         enclosure mesh, format in scripts/step-to-mesh.mjs
  sticker.webp    27.8 x 43.3 mm top sticker, alpha = die-cut outline
  label.webp      41.8 x 10.9 mm side label, alpha = die-cut outline

Needs LibreOffice (soffice), poppler (pdftoppm), Pillow, node + occt-import-js.
"""

import pathlib
import shutil
import subprocess
import tempfile

from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = ROOT / "照片素材"
OUT = ROOT / "hub-web" / "public" / "board"
STEP = SRC / "STAMP-P4X-HUB-20260730.stp"
CDR = SRC / "StamP4X Hub 产品贴纸 转曲.cdr"
DPI = 600
# Sticker boxes on the A4 artboard, mm from the top-left corner.
STICKER_MM = (62.15, 108.8, 89.9, 152.15)
LABEL_MM = (95.8, 114.55, 137.6, 125.45)
PAGE_WHITE = 250  # lighter than this on every channel = artboard


def render_page(tmp: pathlib.Path) -> Image.Image:
    shutil.copy(CDR, tmp / "sticker.cdr")
    subprocess.run(["soffice", "--headless", "--convert-to", "pdf", "sticker.cdr"], cwd=tmp, check=True, capture_output=True)
    subprocess.run(["pdftoppm", "-r", str(DPI), "-png", "-singlefile", "sticker.pdf", "page"], cwd=tmp, check=True)
    Image.MAX_IMAGE_PIXELS = None
    return Image.open(tmp / "page.png").convert("RGB")


def cut(page: Image.Image, box_mm: tuple[float, float, float, float], width: int) -> Image.Image:
    px = DPI / 25.4
    crop = page.crop(tuple(round(v * px) for v in box_mm))
    # Flood the white artboard inward from the crop edges. White ink inside the
    # sticker is not connected to the edges, so it stays opaque.
    mask = crop.convert("L").point(lambda v: 255 if v >= PAGE_WHITE else 0)
    w, h = mask.size
    edge = [(x, y) for x in range(0, w, 4) for y in (0, h - 1)] + [(x, y) for y in range(0, h, 4) for x in (0, w - 1)]
    for seed in edge:
        if mask.getpixel(seed) == 255:
            ImageDraw.floodfill(mask, seed, 128)
    rgba = crop.convert("RGBA")
    rgba.putalpha(mask.point(lambda v: 0 if v == 128 else 255))
    return rgba.resize((width, round(width * h / w)), Image.LANCZOS)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        page = render_page(pathlib.Path(tmp))
    cut(page, STICKER_MM, 1024).save(OUT / "sticker.webp", quality=88, method=6)
    cut(page, LABEL_MM, 1024).save(OUT / "label.webp", quality=88, method=6)
    script = ROOT / "hub-web" / "scripts" / "step-to-mesh.mjs"
    subprocess.run(["node", str(script), str(STEP), str(OUT / "hub.bin")], check=True)
    for path in sorted(OUT.iterdir()):
        print(f"{path.relative_to(ROOT)}  {path.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
