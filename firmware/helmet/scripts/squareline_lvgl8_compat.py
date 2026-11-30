"""Normalize SquareLine image descriptors for this project's LVGL 8.4 build.

SquareLine Studio 1.6 can export an LVGL 8 UI tree while its image converter
still emits LVGL 9 descriptor names.  The bitmap data is compatible with LVGL
8; only the descriptor tokens differ.  Run before compilation so future UI
exports remain directly buildable.
"""

from pathlib import Path
import re

Import("env")

UI_DIR = Path(env["PROJECT_DIR"]) / "src" / "ui"
REPLACEMENTS = (
    ("lv_image_dsc_t", "lv_img_dsc_t"),
    ("LV_COLOR_FORMAT_I4", "LV_IMG_CF_INDEXED_4BIT"),
    ("LV_COLOR_FORMAT_I8", "LV_IMG_CF_INDEXED_8BIT"),
    ("LV_COLOR_FORMAT_RGB565A8", "LV_IMG_CF_RGB565A8"),
)
MAGIC_FIELD = re.compile(r"\r?\n\s*\.header\.magic\s*=\s*LV_IMAGE_HEADER_MAGIC,")

for image_file in UI_DIR.glob("ui_img_*.c"):
    source = image_file.read_text(encoding="utf-8")
    normalized = source
    for old, new in REPLACEMENTS:
        normalized = normalized.replace(old, new)
    normalized = MAGIC_FIELD.sub("", normalized)
    if normalized != source:
        image_file.write_text(normalized, encoding="utf-8")
        print(f"Normalized SquareLine LVGL 9 image descriptor: {image_file.name}")
