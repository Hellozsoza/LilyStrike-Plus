#!/usr/bin/env python3
"""
Generate include/utf8_font_data.h containing:
  1. 2-bit anti-aliased proportional Unicode bitmap fonts (12px, 16px, 24px)
     covering ASCII, Latin-1, Latin Extended-A (full Hungarian: ÁÉÍÓÖŐÚÜŰ áéíóöőúüű),
     and common Unicode punctuation/arrows/symbols.
  2. 20x20 full-color RGB565 (16-color per-glyph palette, index 0 = transparent)
     sprites for the FULL Unicode emoji set from NotoColorEmoji.ttf
     (all single-codepoint emojis + popular multi-codepoint flags like 🇭🇺).
"""
import os
import struct
from PIL import Image, ImageDraw, ImageFont

TEXT_FONT_MAIN = "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"
TEXT_FONT_FALLBACK = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
EMOJI_FONT_PATH = "/usr/share/fonts/truetype/noto/NotoColorEmoji.ttf"
OUT_PATH = os.path.join(os.path.dirname(__file__), "..", "include", "utf8_font_data.h")

TEXT_SIZES = [12, 16, 24]
EMOJI_SIZE = 20

# Build list of Unicode text codepoints
TEXT_CPS = []
TEXT_CPS.extend(range(0x0020, 0x007F))  # ASCII
TEXT_CPS.extend(range(0x00A0, 0x0100))  # Latin-1 Supplement (ÁÉÍÓÖÚÜ áéíóöúü etc.)
TEXT_CPS.extend(range(0x0100, 0x0180))  # Latin Extended-A (ŐőŰű + Central/Eastern Europe)
EXTRA_TEXT_CPS = [
    0x2013, 0x2014, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D, 0x201E,  # dashes & quotes („ ”)
    0x2022, 0x2026, 0x20AC, 0x2122,                                  # • … € ™
    0x2190, 0x2191, 0x2192, 0x2193, 0x2194, 0x21B5,                  # arrows ←↑→↓↔↵
    0x2212, 0x221E, 0x2248, 0x2260, 0x2264, 0x2265,                  # − ∞ ≈ ≠ ≤ ≥
    0x25A0, 0x25A1, 0x25B2, 0x25BC, 0x25C6, 0x25CF, 0x25CB,          # geometric shapes
    0x2605, 0x2606, 0x2665, 0x2666, 0x2663, 0x2660, 0x266A, 0x266B,  # ★☆♥♦♣♠♪♫
    0x2713, 0x2714, 0x2715, 0x2716, 0x2717, 0x2718,                  # ✓✔✕✖✗✘
    0xFFFD,                                                          # replacement char
]
TEXT_CPS = sorted(set(TEXT_CPS + EXTRA_TEXT_CPS))

# Keep basic punctuation/arrows/TM as crisp text glyphs rather than emoji
SKIP_EMOJI_CPS = set([
    0x200D, 0x203C, 0x2049, 0x20E3, 0x2122, 0x2139,
    0xFE0E, 0xFE0F,
] + list(range(0x2190, 0x219A))
  + list(range(0x1F1E6, 0x1F200))   # Regional Indicator singles (handled as flag pairs)
  + list(range(0x1F3FB, 0x1F400))   # Skin tone modifiers
)

# Multi-codepoint country/region flags (Regional Indicator pairs)
FLAG_CODES = [
    "HU","US","GB","DE","FR","IT","ES","PL","CZ","SK","AT","RO","HR","RS","SI",
    "BG","GR","TR","UA","RU","NL","BE","CH","PT","IE","SE","NO","DK","FI","IS",
    "EE","LV","LT","JP","KR","CN","TW","IN","AU","NZ","CA","MX","BR","AR","CL",
    "CO","ZA","EG","IL","SA","AE","EU","UN",
]


def extract_cmap12_codepoints(ttf_path):
    with open(ttf_path, "rb") as f:
        data = f.read()
    num_tables = struct.unpack(">H", data[4:6])[0]
    cmap_off = None
    for i in range(num_tables):
        off = 12 + i * 16
        if data[off:off + 4] == b"cmap":
            cmap_off = struct.unpack(">I", data[off + 8:off + 12])[0]
            break
    if cmap_off is None:
        return []
    num_sub = struct.unpack(">H", data[cmap_off + 2:cmap_off + 4])[0]
    cps = set()
    for i in range(num_sub):
        so = cmap_off + 4 + i * 8
        sub_off = cmap_off + struct.unpack(">I", data[so + 4:so + 8])[0]
        fmt = struct.unpack(">H", data[sub_off:sub_off + 2])[0]
        if fmt == 12:
            ngroups = struct.unpack(">I", data[sub_off + 12:sub_off + 16])[0]
            for g in range(ngroups):
                go = sub_off + 16 + g * 12
                start, end, _ = struct.unpack(">III", data[go:go + 12])
                for cp in range(start, end + 1):
                    if cp >= 0x2300 and cp not in SKIP_EMOJI_CPS:
                        cps.add(cp)
    return sorted(cps)


def rgb888_to_565(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def render_text_font(px_size):
    f_main = ImageFont.truetype(TEXT_FONT_MAIN, px_size)
    f_fb = ImageFont.truetype(TEXT_FONT_FALLBACK, px_size)
    ascent, descent = f_main.getmetrics()
    line_height = ascent + descent

    glyphs = []
    bitmap = bytearray()

    for cp in TEXT_CPS:
        ch = chr(cp)
        font = f_main
        try:
            mask = font.getmask(ch, mode="L")
            if cp > 0x20 and (mask.size[0] == 0 or mask.size[1] == 0):
                font = f_fb
        except Exception:
            font = f_fb

        adv = max(1, int(round(font.getlength(ch))))
        bbox = font.getbbox(ch, anchor="ls")
        if bbox is None or cp == 0x20 or cp == 0xA0:
            glyphs.append((cp, len(bitmap), 0, 0, 0, 0, adv))
            continue

        x0, y0, x1, y1 = bbox
        gw = max(0, x1 - x0)
        gh = max(0, y1 - y0)
        if gw == 0 or gh == 0:
            glyphs.append((cp, len(bitmap), 0, 0, 0, 0, adv))
            continue

        img = Image.new("L", (gw + 4, gh + 4), 0)
        draw = ImageDraw.Draw(img)
        draw.text((2 - x0, 2 - y0), ch, fill=255, font=font, anchor="ls")
        cropped = img.crop((2, 2, 2 + gw, 2 + gh))
        px = list(cropped.get_flattened_data())

        offset = len(bitmap)
        acc = 0
        bits = 0
        for v in px:
            q = (v + 42) // 85
            if q > 3:
                q = 3
            acc = (acc << 2) | q
            bits += 2
            if bits == 8:
                bitmap.append(acc)
                acc = 0
                bits = 0
        if bits > 0:
            bitmap.append(acc << (8 - bits))

        y_off = max(-128, min(127, ascent + y0))
        x_off = max(-128, min(127, x0))
        glyphs.append((cp, offset, min(255, gw), min(255, gh), x_off, y_off, min(255, adv)))

    return ascent, line_height, glyphs, bytes(bitmap)


def render_one_emoji(ef, s):
    canvas = Image.new("RGBA", (150, 150), (0, 0, 0, 0))
    draw = ImageDraw.Draw(canvas)
    try:
        draw.text((8, 8), s, font=ef, embedded_color=True)
    except Exception:
        return None
    bbox = canvas.getbbox()
    if bbox is None:
        return None

    cropped = canvas.crop(bbox)
    cw, ch = cropped.size
    scale = min(EMOJI_SIZE / cw, EMOJI_SIZE / ch)
    nw = max(1, int(round(cw * scale)))
    nh = max(1, int(round(ch * scale)))
    resized = cropped.resize((nw, nh), Image.Resampling.LANCZOS)

    sq = Image.new("RGBA", (EMOJI_SIZE, EMOJI_SIZE), (0, 0, 0, 0))
    sq.paste(resized, ((EMOJI_SIZE - nw) // 2, (EMOJI_SIZE - nh) // 2))

    rgba = list(sq.get_flattened_data())
    opaque_rgb = [(r, g, b) for (r, g, b, a) in rgba if a >= 80]
    if not opaque_rgb:
        return None

    tmp = Image.new("RGB", (len(opaque_rgb), 1))
    tmp.putdata(opaque_rgb)
    qimg = tmp.quantize(colors=15, method=Image.Quantize.MEDIANCUT)
    raw_pal = qimg.getpalette() or []
    pal_rgb = []
    for i in range(15):
        if i * 3 + 2 < len(raw_pal):
            pal_rgb.append((raw_pal[i * 3], raw_pal[i * 3 + 1], raw_pal[i * 3 + 2]))
        else:
            pal_rgb.append((0, 0, 0))
    pal565 = [rgb888_to_565(r, g, b) for (r, g, b) in pal_rgb]

    indices = []
    for (r, g, b, a) in rgba:
        if a < 80:
            indices.append(0)
        else:
            best_i = 0
            best_d = 1 << 30
            for i, (pr, pg, pb) in enumerate(pal_rgb):
                dr = r - pr
                dg = g - pg
                db = b - pb
                d = dr * dr + dg * dg + db * db
                if d < best_d:
                    best_d = d
                    best_i = i
            indices.append(best_i + 1)

    packed = bytearray()
    for i in range(0, len(indices), 2):
        hi = indices[i] & 0x0F
        lo = indices[i + 1] & 0x0F if (i + 1) < len(indices) else 0
        packed.append((hi << 4) | lo)

    return pal565, bytes(packed)


def render_emojis():
    ef = ImageFont.truetype(EMOJI_FONT_PATH, 109)
    entries = []
    seen = set()

    # 1. All single-codepoint emojis from NotoColorEmoji cmap
    all_cps = extract_cmap12_codepoints(EMOJI_FONT_PATH)
    for cp in all_cps:
        if cp in seen:
            continue
        res = render_one_emoji(ef, chr(cp))
        if res is None:
            continue
        seen.add(cp)
        entries.append((cp, res[0], res[1]))

    # 2. Multi-codepoint country flags (Regional Indicator pairs)
    for code in FLAG_CODES:
        cp1 = 0x1F1E6 + (ord(code[0]) - ord("A"))
        cp2 = 0x1F1E6 + (ord(code[1]) - ord("A"))
        key = (cp1 << 32) | cp2
        if key in seen:
            continue
        res = render_one_emoji(ef, chr(cp1) + chr(cp2))
        if res is None:
            continue
        seen.add(key)
        entries.append((key, res[0], res[1]))

    entries.sort(key=lambda e: e[0])
    return entries


def emit_bytes(f, name, data):
    f.write(f"static const uint8_t {name}[{len(data)}] PROGMEM = {{\n")
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        f.write("  " + ",".join(f"0x{b:02X}" for b in chunk) + ",\n")
    f.write("};\n\n")


def main():
    os.makedirs(os.path.dirname(OUT_PATH), exist_ok=True)
    text_fonts = []
    for sz in TEXT_SIZES:
        ascent, lh, glyphs, bmp = render_text_font(sz)
        text_fonts.append((sz, ascent, lh, glyphs, bmp))
        print(f"Text font {sz}px: {len(glyphs)} glyphs, {len(bmp)} bytes bitmap")

    emojis = render_emojis()
    print(f"Emojis {EMOJI_SIZE}x{EMOJI_SIZE}: {len(emojis)} sprites, ~{len(emojis) * (30 + EMOJI_SIZE * EMOJI_SIZE // 2)} bytes")

    with open(OUT_PATH, "w", encoding="utf-8") as f:
        f.write("#pragma once\n")
        f.write("// Auto-generated by tools/gen_unicode_font.py - do not edit by hand.\n")
        f.write("#include <stdint.h>\n#include <pgmspace.h>\n\n")

        f.write("struct Utf8Glyph {\n")
        f.write("  uint32_t cp;\n  uint32_t offset;\n  uint8_t w, h;\n  int8_t xOff, yOff;\n  uint8_t adv;\n};\n\n")

        f.write("struct Utf8Font {\n")
        f.write("  uint8_t pxSize;\n  uint8_t ascent;\n  uint8_t lineHeight;\n  uint16_t count;\n")
        f.write("  const Utf8Glyph* glyphs;\n  const uint8_t* bitmap;\n};\n\n")

        for sz, ascent, lh, glyphs, bmp in text_fonts:
            emit_bytes(f, f"UTF8_BMP_{sz}", bmp)
            f.write(f"static const Utf8Glyph UTF8_GLYPHS_{sz}[{len(glyphs)}] PROGMEM = {{\n")
            for cp, off, w, h, xo, yo, adv in glyphs:
                f.write(f"  {{0x{cp:04X}u,{off}u,{w},{h},{xo},{yo},{adv}}},\n")
            f.write("};\n\n")

        f.write(f"static const Utf8Font UTF8_FONTS[{len(text_fonts)}] = {{\n")
        for sz, ascent, lh, glyphs, _ in text_fonts:
            f.write(f"  {{{sz},{ascent},{lh},{len(glyphs)},UTF8_GLYPHS_{sz},UTF8_BMP_{sz}}},\n")
        f.write("};\n\n")

        f.write(f"static constexpr uint8_t EMOJI_PX = {EMOJI_SIZE};\n")
        f.write("struct EmojiSprite {\n")
        f.write("  uint64_t key;\n  uint16_t pal[15];\n  uint8_t pix[EMOJI_PX * EMOJI_PX / 2];\n};\n\n")
        f.write(f"static constexpr uint16_t EMOJI_COUNT = {len(emojis)};\n")
        f.write(f"static const EmojiSprite EMOJI_TABLE[{len(emojis)}] PROGMEM = {{\n")
        for key, pal565, pix in emojis:
            pal_s = ",".join(f"0x{c:04X}" for c in pal565)
            pix_s = ",".join(f"0x{b:02X}" for b in pix)
            f.write(f"  {{0x{key:016X}ULL,{{{pal_s}}},{{{pix_s}}}}},\n")
        f.write("};\n")

    print(f"Wrote {OUT_PATH} ({os.path.getsize(OUT_PATH)} bytes source)")


if __name__ == "__main__":
    main()
