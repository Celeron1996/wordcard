#!/usr/bin/env python3
"""
Generate wc_font_data.c for the WordCard 152x152 UI.

The firmware only needs a small, fixed glyph set: the demo wordbook plus the
UI labels. Scanning the C sources keeps the font in sync with the strings.

Requirements:
    pip install pillow

Fonts:
    Chinese: Noto Sans SC Medium (OFL), installed with Windows.
    Latin:   Segoe UI (Windows system font) for ASCII + IPA.

The generated bitmap data is checked in so the firmware build does not depend
on Python or Windows fonts.
"""

import math
import os
import re
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT_C = ROOT / "wc_font_data.c"

CN_FONT_PATH = Path(os.environ.get(
    "WC_CN_FONT", r"C:\Windows\Fonts\Noto Sans SC Medium (TrueType).otf"))
LAT_FONT_PATH = Path(os.environ.get(
    "WC_LAT_FONT", r"C:\Windows\Fonts\segoeui.ttf"))

SOURCES = [ROOT / "wc_ui.c", ROOT / "wc_wordbook.c", ROOT / "wc_app.c"]

# name, path, pixel size, cell width, cell height, baseline (Latin) / anchor
FONTS = [
    ("cn12",  CN_FONT_PATH, 12, 12, 12),
    ("cn14",  CN_FONT_PATH, 14, 14, 14),
    ("cn16",  CN_FONT_PATH, 16, 16, 16),
    ("lat12", LAT_FONT_PATH, 12, None, 14),
    ("lat14", LAT_FONT_PATH, 14, None, 16),
    ("lat16", LAT_FONT_PATH, 16, None, 18),
    ("lat24", LAT_FONT_PATH, 24, None, 28),
]

# Latin baseline inside each cell.
BASELINES = {"lat12": 10, "lat14": 11, "lat16": 13, "lat24": 21}

EXTRA_LATIN = [0x2192, 0x2190]  # right arrow (next) and left arrow (previous)
EXTRA_TEXT = "əˈɪʊʌɔæɑɜɒɛʃʒθðŋːˌˈ"  # common IPA symbols for uploaded wordbooks
# Full IPA Extensions + Spacing Modifier Letters blocks (covers ɡ ɹ ɾ ʔ ʤ ʧ etc.)
IPA_RANGES = [(0x0250, 0x02FF)]


def collect_codepoints():
    text = ""
    for path in SOURCES:
        text += path.read_text(encoding="utf-8")

    cjk = sorted({ord(ch) for ch in text if ord(ch) >= 0x2E80})
    latin_extra = sorted({ord(ch) for ch in text
                          if 0x80 <= ord(ch) < 0x2E80})
    latin = list(range(0x20, 0x7F)) + [cp for cp in latin_extra if cp not in range(0x20, 0x7F)]
    for cp in EXTRA_LATIN:
        if cp not in latin:
            latin.append(cp)
    for ch in EXTRA_TEXT:
        if ord(ch) not in latin:
            latin.append(ord(ch))
    for start, end in IPA_RANGES:
        for cp in range(start, end + 1):
            if cp not in latin:
                latin.append(cp)
    return cjk, sorted(latin)


def threshold_image(img, level):
    return img.point(lambda v: 255 if v >= level else 0)


def render_cn(cp, size):
    font = ImageFont.truetype(str(CN_FONT_PATH), size)
    img = Image.new("L", (size, size), 0)
    draw = ImageDraw.Draw(img)
    draw.text((size / 2, size / 2), chr(cp), font=font, fill=255, anchor="mm")
    img = threshold_image(img, 96)
    return img, size


def render_symbol(cp, size, cell_h):
    width = max(8, size)
    img = Image.new("L", (width, cell_h), 0)
    draw = ImageDraw.Draw(img)
    thickness = max(2, size // 7)

    if cp in (0x2192, 0x2190):
        y_mid = cell_h * 0.5
        left = width * 0.12
        right = width * 0.88
        draw.line([(left, y_mid), (right, y_mid)],
                  fill=255, width=thickness)
        if cp == 0x2192:  # right arrow
            head_x = width * 0.60
            draw.line([(head_x, cell_h * 0.24),
                       (right, y_mid)], fill=255, width=thickness)
            draw.line([(head_x, cell_h * 0.76),
                       (right, y_mid)], fill=255, width=thickness)
        else:  # left arrow
            head_x = width * 0.40
            draw.line([(head_x, cell_h * 0.24),
                       (left, y_mid)], fill=255, width=thickness)
            draw.line([(head_x, cell_h * 0.76),
                       (left, y_mid)], fill=255, width=thickness)

    img = threshold_image(img, 128)
    return img, width, cell_h


def render_latin(cp, size, cell_h):
    if cp in EXTRA_LATIN:
        return render_symbol(cp, size, cell_h)

    font = ImageFont.truetype(str(LAT_FONT_PATH), size)
    baseline = BASELINES[f"lat{size}"]
    ch = chr(cp)

    advance = int(round(font.getlength(ch)))

    if ch.isspace():
        return Image.new("L", (max(1, advance), 1), 0), max(1, advance), 0

    bbox = font.getbbox(ch, anchor="ls")
    x1 = bbox[2] if bbox else advance
    cell_w = max(1, advance, int(math.ceil(x1))) + 1

    img = Image.new("L", (cell_w, cell_h), 0)
    draw = ImageDraw.Draw(img)
    draw.text((0, baseline), ch, font=font, fill=255, anchor="ls")
    img = threshold_image(img, 128)

    if img.getbbox() is None:
        return img, cell_w, 0

    return img, cell_w, cell_h


def pack_bits(img, width, height):
    if height == 0 or width == 0:
        return b""

    row_bytes = (width + 7) // 8
    data = bytearray()

    for y in range(height):
        row = bytearray(row_bytes)
        for x in range(width):
            if img.getpixel((x, y)) > 0:
                row[x // 8] |= 0x80 >> (x % 8)
        data.extend(row)

    return bytes(data)


def hex_lines(data, indent="    "):
    if not data:
        return indent + "0x00,"
    chunks = []
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        chunks.append(indent + " ".join(f"0x{b:02X}," for b in chunk))
    return "\n".join(chunks)


def build_font(name, path, size, fixed_w, cell_h, codepoints):
    glyphs = []
    bitmap = bytearray()
    warnings = []

    for cp in codepoints:
        if fixed_w is not None:
            img, cell_w = render_cn(cp, size)
            height = size
            advance = size
        else:
            img, cell_w, height = render_latin(cp, size, cell_h)
            if cp in EXTRA_LATIN:
                advance = cell_w
            else:
                advance = int(round(ImageFont.truetype(str(path), size).getlength(chr(cp))))
                if advance == 0:
                    advance = 1

        # Detect accidental clipping before packing.
        bbox = img.getbbox()
        if bbox is not None and (bbox[2] > img.width or bbox[3] > img.height):
            warnings.append((cp, bbox, img.size))

        offset = len(bitmap)
        bitmap.extend(pack_bits(img, img.width, height))
        glyphs.append((cp, img.width, height, advance, offset))

    print(f"{name}: {len(glyphs)} glyphs, {len(bitmap)} bitmap bytes")
    for cp, bbox, size_ in warnings[:10]:
        print(f"  warning: U+{cp:04X} bbox {bbox} > cell {size_}")

    return glyphs, bytes(bitmap)


def write_c(fonts):
    lines = []
    lines.append("/*")
    lines.append(" * Auto-generated by tools/gen_font.py. Do not edit by hand.")
    lines.append(" * Chinese: Noto Sans SC Medium (SIL Open Font License).")
    lines.append(" * Latin: Segoe UI (Windows system font, development bitmap subset).")
    lines.append(" */")
    lines.append("")
    lines.append('#include "wc_font_data.h"')
    lines.append("")

    for name, glyphs, bitmap in fonts:
        lines.append(f"static const uint8_t wc_bitmap_{name}[] =")
        lines.append("{")
        lines.append(hex_lines(bitmap))
        lines.append("};")
        lines.append("")
        lines.append(f"static const wc_glyph_t wc_glyphs_{name}[] =")
        lines.append("{")
        for cp, w, h, adv, off in glyphs:
            lines.append(f"    {{ 0x{cp:04X}U, {w}U, {h}U, {adv}U, {off}U }},")
        lines.append("};")
        lines.append("")

    for name, glyphs, bitmap in fonts:
        lines.append(f"const wc_font_t wc_font_{name} =")
        lines.append("{")
        lines.append(f"    .glyphs = wc_glyphs_{name},")
        lines.append(f"    .count = (uint16_t)(sizeof(wc_glyphs_{name}) / sizeof(wc_glyphs_{name}[0])),")
        lines.append(f"    .bitmap = wc_bitmap_{name},")
        lines.append("};")
        lines.append("")

    OUT_C.write_text("\n".join(lines), encoding="utf-8")
    print(f"wrote {OUT_C}")


def preview(fonts):
    """Render a representative card from the packed data for visual checking."""
    by_name = {name: (glyphs, bitmap) for name, glyphs, bitmap in fonts}
    W = H = 152
    img = Image.new("1", (W, H), 1)

    def glyph_for(font_name, cp):
        glyphs, bitmap = by_name[font_name]
        for g in glyphs:
            if g[0] == cp:
                return g, bitmap
        return None, None

    def text_width(font_name, text):
        width = 0
        for ch in text:
            g, _ = glyph_for(font_name, ord(ch))
            if g:
                width += g[3]
        return width

    def draw_text(font_name, x, y, text, color=0):
        pen = x
        for ch in text:
            g, bitmap = glyph_for(font_name, ord(ch))
            if not g:
                pen += 6
                continue
            cp, gw, gh, adv, off = g
            row_bytes = (gw + 7) // 8
            for row in range(gh):
                for col in range(gw):
                    byte = bitmap[off + row * row_bytes + col // 8]
                    if byte & (0x80 >> (col % 8)):
                        px, py = pen + col, y + row
                        if 0 <= px < W and 0 <= py < H:
                            img.putpixel((px, py), color)
            pen += adv

    # header
    for y in range(21):
        for x in range(W):
            img.putpixel((x, y), 0)

    draw_text("cn16", 5, 2, "背单词", 1)
    progress = "3/8"
    draw_text("lat12", W - 5 - text_width("lat12", progress), 4, progress, 1)

    word = "abandon"
    word_w = text_width("lat24", word)
    draw_text("lat24", (W - word_w) // 2, 26, word)

    phon = "/əˈbændən/"
    phon_w = text_width("lat14", phon)
    draw_text("lat14", (W - phon_w) // 2, 58, phon)

    for x in range(32, 120):
        img.putpixel((x, 76), 0)

    meaning = "v. 放弃；抛弃"
    # This preview is Latin-only for mixed text, so draw CJK chars separately
    # by falling back to cn16 for non-ASCII, matching the firmware.
    pen = 0
    widths = []
    for ch in meaning:
        font_name = "cn16" if ord(ch) >= 0x2E80 else "lat16"
        g, _ = glyph_for(font_name, ord(ch))
        widths.append((ch, font_name, g[3] if g else 6))
        pen += widths[-1][2]
    x = (W - pen) // 2
    for ch, font_name, adv in widths:
        draw_text(font_name, x, 82, ch)
        x += adv

    for x in range(W):
        img.putpixel((x, 132), 0)
    hint = "短按 认识   双击 不会"
    # mixed fonts
    pen = 0
    pieces = []
    for ch in hint:
        font_name = "cn12" if ord(ch) >= 0x2E80 else "lat12"
        g, _ = glyph_for(font_name, ord(ch))
        adv = g[3] if g else 5
        pieces.append((ch, font_name, adv))
        pen += adv
    x = (W - pen) // 2
    for ch, font_name, adv in pieces:
        draw_text(font_name, x, 137, ch)
        x += adv

    out = ROOT / "tools" / "font_preview.png"
    img.convert("L").resize((W * 4, H * 4), Image.Resampling.NEAREST).save(out)
    print(f"wrote {out}")


def main():
    if not CN_FONT_PATH.exists():
        raise SystemExit(f"missing font: {CN_FONT_PATH}")
    if not LAT_FONT_PATH.exists():
        raise SystemExit(f"missing font: {LAT_FONT_PATH}")

    cjk, latin = collect_codepoints()
    print(f"CJK codepoints: {len(cjk)}, Latin codepoints: {len(latin)}")

    fonts = []
    for name, path, size, fixed_w, cell_h in FONTS:
        codepoints = cjk if fixed_w is not None else latin
        glyphs, bitmap = build_font(name, path, size, fixed_w, cell_h, codepoints)
        fonts.append((name, glyphs, bitmap))

    write_c(fonts)
    preview(fonts)


if __name__ == "__main__":
    main()
