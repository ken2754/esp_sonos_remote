#!/usr/bin/env python3
"""
Generate 1bpp pixel-native Japanese bitmap font pack (jp_fonts.bin)
for esp_sonos_remote's dedicated 'fonts' flash partition (128x64 OLED).

Uses strictly 1:1 native X11 bitmap fonts (.pcf.gz) with ZERO scaling or
outline rasterization, avoiding 1bpp scaling artifacts on coarse OLEDs:
  - jp_12_reg : 6x13.pcf.gz (ASCII/Latin) + 12x13ja.pcf.gz (Japanese 12x13px)
  - jp_14_reg : 7x14.pcf.gz (ASCII/Latin) + 7x14-JISX0201 (halfwidth Kana)
                + k14.pcf.gz (classic 14x14px JIS X 0208 Japanese bitmap)

Binary format ("EPDF" v1, little-endian, 4-byte aligned):
  Header:
    magic[4]      = "EPDF"
    version       = uint16 (1)
    font_count    = uint16
    entries[font_count]:
      name[16]      (null-padded ASCII, e.g. "jp_14_reg")
      line_height   (uint8)
      ascent        (uint8)
      descent       (uint8)
      reserved      (uint8)
      glyph_count   (uint32)
      glyphs_offset (uint32, from file start)
      bitmap_offset (uint32, from file start)
      bitmap_size   (uint32)
  Glyph table (sorted by codepoint ascending, 16 bytes each):
    codepoint     (uint32)
    bitmap_offset (uint32, relative to font's bitmap_offset)
    width         (uint8)
    height        (uint8)
    x_offset      (int8)
    y_offset      (int8)
    x_advance     (uint8)
    reserved[3]   (uint8[3])
"""

import argparse
import gzip
import os
import struct

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, ".."))
DEFAULT_OUT = os.path.join(REPO_ROOT, "main", "jp_fonts.bin")

X11_MISC_DIR = "/usr/share/fonts/X11/misc"

# Common UTF-8 Japanese aliases for JIS X 0208 codepoints
UNICODE_ALIASES = {
    0xFF5E: 0x301C,  # FULLWIDTH TILDE -> WAVE DASH
    0xFF0D: 0x2212,  # FULLWIDTH HYPHEN-MINUS -> MINUS SIGN
    0x2014: 0x2015,  # EM DASH -> HORIZONTAL BAR
    0x2013: 0x2010,  # EN DASH -> HYPHEN
    0x2225: 0x2016,  # PARALLEL TO -> DOUBLE VERTICAL LINE
    0xFFE0: 0x00A2,  # FULLWIDTH CENT SIGN
    0xFFE1: 0x00A3,  # FULLWIDTH POUND SIGN
    0xFFE2: 0x00AC,  # FULLWIDTH NOT SIGN
}


class PcfFont:
    """Minimal pure-Python reader for X11 PCF / PCF.GZ 1bpp bitmap fonts."""

    def __init__(self, path: str):
        self.path = path
        if path.endswith(".gz"):
            with gzip.open(path, "rb") as f:
                data = f.read()
        else:
            with open(path, "rb") as f:
                data = f.read()

        if data[:4] != b"\x01fcp":
            raise ValueError(f"Not a PCF file: {path}")

        table_count = struct.unpack_from("<I", data, 4)[0]
        tables = {}
        for i in range(table_count):
            t_type, t_fmt, t_size, t_off = struct.unpack_from("<IIII", data, 8 + i * 16)
            tables[t_type] = (t_fmt, t_size, t_off)

        # Accelerators (2) or BDF_Accelerators (256)
        acc_key = 256 if 256 in tables else 2
        fmt, _, off = tables[acc_key]
        e = ">" if (fmt & 4) else "<"
        self.ascent, self.descent = struct.unpack_from(e + "ii", data, off + 12)

        # Metrics (4)
        fmt, _, off = tables[4]
        e = ">" if (fmt & 4) else "<"
        compressed = bool(fmt & 0x100)
        pos = off + 4
        self.metrics = []
        if compressed:
            n_metrics = struct.unpack_from(e + "H", data, pos)[0]
            pos += 2
            for _ in range(n_metrics):
                lb, rb, cw, asc, desc = struct.unpack_from("BBBBB", data, pos)
                pos += 5
                self.metrics.append((lb - 0x80, rb - 0x80, cw - 0x80, asc - 0x80, desc - 0x80))
        else:
            n_metrics = struct.unpack_from(e + "I", data, pos)[0]
            pos += 4
            for _ in range(n_metrics):
                lb, rb, cw, asc, desc, _ = struct.unpack_from(e + "hhhhhH", data, pos)
                pos += 12
                self.metrics.append((lb, rb, cw, asc, desc))

        # Bitmaps (8)
        fmt, _, off = tables[8]
        e = ">" if (fmt & 4) else "<"
        self.msb_bit = bool(fmt & 8)
        self.pad_bytes = 1 << (fmt & 3)
        pos = off + 4
        n_bm = struct.unpack_from(e + "I", data, pos)[0]
        pos += 4
        self.bm_offsets = struct.unpack_from(e + f"{n_bm}I", data, pos)
        pos += 4 * n_bm
        bm_sizes = struct.unpack_from(e + "4I", data, pos)
        pos += 16
        self.bm_data = data[pos : pos + bm_sizes[fmt & 3]]

        # BDF Encodings (32)
        fmt, _, off = tables[32]
        e = ">" if (fmt & 4) else "<"
        pos = off + 4
        min_c, max_c, min_b, max_b, _ = struct.unpack_from(e + "HHHHH", data, pos)
        pos += 10
        n_enc = (max_c - min_c + 1) * (max_b - min_b + 1)
        indices = struct.unpack_from(e + f"{n_enc}H", data, pos)

        self.enc_map = {}
        cols = max_c - min_c + 1
        for b in range(min_b, max_b + 1):
            for c in range(min_c, max_c + 1):
                idx = indices[(b - min_b) * cols + (c - min_c)]
                if idx != 0xFFFF:
                    self.enc_map[(b << 8) | c] = idx

    def get_glyph_by_code(self, code: int):
        """Return (lb, cw, asc, rows_2d) for raw PCF encoding `code`, or None."""
        idx = self.enc_map.get(code)
        if idx is None:
            return None
        lb, rb, cw, asc, desc = self.metrics[idx]
        w = rb - lb
        h = asc + desc
        if w <= 0 or h <= 0:
            return (lb, cw, asc, [])
        row_bytes = ((w + 7) // 8 + self.pad_bytes - 1) // self.pad_bytes * self.pad_bytes
        boff = self.bm_offsets[idx]
        rows = []
        for r in range(h):
            row = []
            row_base = boff + r * row_bytes
            for x in range(w):
                byte = self.bm_data[row_base + (x >> 3)]
                if self.msb_bit:
                    bit = (byte >> (7 - (x & 7))) & 1
                else:
                    bit = (byte >> (x & 7)) & 1
                row.append(bit)
            rows.append(row)
        return (lb, cw, asc, rows)


def build_jisx0208_to_unicode_map(pcf: PcfFont):
    """Build Unicode codepoint -> raw JIS X 0208 PCF code map."""
    uni_to_jis = {}
    for code in pcf.enc_map:
        b1 = (code >> 8) | 0x80
        b2 = (code & 0xFF) | 0x80
        try:
            ch = bytes([b1, b2]).decode("euc_jp")
            if len(ch) == 1:
                uni_to_jis[ord(ch)] = code
        except UnicodeDecodeError:
            pass
    return uni_to_jis


def build_jisx0201_to_unicode_map(pcf: PcfFont):
    """Build Unicode halfwidth Katakana (U+FF61..U+FF9F) -> JIS X 0201 code map."""
    uni_to_code = {}
    for code in pcf.enc_map:
        if 0xA1 <= code <= 0xDF:
            uni_to_code[0xFF61 + (code - 0xA1)] = code
    return uni_to_code


def collect_codepoints():
    cps = set()

    # Printable ASCII
    for c in range(0x20, 0x7F):
        cps.add(c)

    # Common typography / music / UI symbols
    extra = [
        0x00A5,  # Yen sign
        0x00B0,  # Degree
        0x00D7,  # Multiplication
        0x00F7,  # Division
        0x2010, 0x2013, 0x2014, 0x2015,  # Hyphens / dashes
        0x2018, 0x2019, 0x201C, 0x201D,  # Curly quotes
        0x2022,  # Bullet
        0x2026,  # Horizontal ellipsis
        0x203B,  # Reference mark
        0x2190, 0x2191, 0x2192, 0x2193,  # Arrows
        0x2212,  # Minus sign
        0x25B6,  # Play triangle
        0x2605, 0x2606,  # Stars
        0x266A, 0x266B,  # Musical notes
        0x2713, 0x2714,  # Checkmarks
        0x3000,  # Ideographic space
        0xFF5E,  # Fullwidth tilde
    ]
    cps.update(extra)

    # Halfwidth Katakana (U+FF61..U+FF9F)
    for c in range(0xFF61, 0xFFA0):
        cps.add(c)

    # JIS X 0208 via EUC-JP (covers Kana, symbols, JIS Level 1 & Level 2 Kanji)
    for b1 in range(0xA1, 0xFF):
        for b2 in range(0xA1, 0xFF):
            try:
                ch = bytes([b1, b2]).decode("euc_jp")
                if len(ch) == 1:
                    cps.add(ord(ch))
            except UnicodeDecodeError:
                pass

    # CP932 extensions
    for lead in (0x87, 0xED, 0xEE, 0xFA, 0xFB, 0xFC):
        for trail in range(0x40, 0xFD):
            if trail == 0x7F:
                continue
            try:
                ch = bytes([lead, trail]).decode("cp932")
                if len(ch) == 1:
                    cps.add(ord(ch))
            except UnicodeDecodeError:
                pass

    return sorted(cps)


def pack_native_font(font_ascent: int, font_descent: int, lookup_fn, codepoints):
    """
    Pack strictly 1:1 native bitmap glyphs returned by lookup_fn(cp) -> (lb, cw, asc, rows_2d).
    Trims empty outer rows/columns while preserving exact pixel coordinates.
    """
    line_height = min(255, max(1, font_ascent + font_descent))
    asc_u8 = min(255, max(0, font_ascent))
    desc_u8 = min(255, max(0, font_descent))

    glyphs = []
    packed_bytes = bytearray()

    for cp in codepoints:
        res = lookup_fn(cp)
        if res is None and cp in UNICODE_ALIASES:
            res = lookup_fn(UNICODE_ALIASES[cp])
        if res is None:
            continue

        lb, cw, g_asc, rows = res
        advance = max(1, min(255, cw))

        # Find tight bounding box of set pixels (no scaling!)
        h = len(rows)
        w = len(rows[0]) if h > 0 else 0
        min_x, max_x = w, -1
        min_y, max_y = h, -1
        for ry in range(h):
            row = rows[ry]
            for rx in range(w):
                if row[rx]:
                    if rx < min_x:
                        min_x = rx
                    if rx > max_x:
                        max_x = rx
                    if ry < min_y:
                        min_y = ry
                    if ry > max_y:
                        max_y = ry

        if max_x < min_x or max_y < min_y:
            glyphs.append((cp, 0, 0, 0, 0, 0, advance))
            continue

        gw = min(255, max_x - min_x + 1)
        gh = min(255, max_y - min_y + 1)
        x_off = max(-128, min(127, lb + min_x))
        y_off = max(-128, min(127, (font_ascent - g_asc) + min_y))

        row_bytes = (gw + 7) // 8
        offset = len(packed_bytes)

        for py in range(min_y, min_y + gh):
            row = rows[py]
            for bx in range(row_bytes):
                byte_val = 0
                for bit in range(8):
                    px = min_x + bx * 8 + bit
                    if px < min_x + gw and row[px]:
                        byte_val |= (0x80 >> bit)
                packed_bytes.append(byte_val)

        glyphs.append((cp, offset, gw, gh, x_off, y_off, advance))

    return {
        "line_height": line_height,
        "ascent": asc_u8,
        "descent": desc_u8,
        "glyphs": glyphs,
        "bitmap": bytes(packed_bytes),
    }


def align4(n: int) -> int:
    return (n + 3) & ~3


def write_epdf(rendered, out_path: str):
    header_size = 8
    entry_size = 36
    cursor = align4(header_size + entry_size * len(rendered))

    entries_bin = bytearray()
    payload_bin = bytearray()
    payload_pad = cursor - (header_size + entry_size * len(rendered))

    for name, data in rendered:
        glyphs = data["glyphs"]
        bitmap = data["bitmap"]

        glyphs_offset = cursor
        glyphs_bytes = bytearray()
        for cp, boff, gw, gh, xoff, yoff, xadv in glyphs:
            glyphs_bytes += struct.pack("<IIBBbbB3x", cp, boff, gw, gh, xoff, yoff, xadv)
        cursor = align4(glyphs_offset + len(glyphs_bytes))
        pad_g = cursor - (glyphs_offset + len(glyphs_bytes))

        bitmap_offset = cursor
        cursor = align4(bitmap_offset + len(bitmap))
        pad_b = cursor - (bitmap_offset + len(bitmap))

        name_bytes = name.encode("ascii")[:15].ljust(16, b"\x00")
        entries_bin += struct.pack(
            "<16sBBBBIIII",
            name_bytes,
            data["line_height"],
            data["ascent"],
            data["descent"],
            0,
            len(glyphs),
            glyphs_offset,
            bitmap_offset,
            len(bitmap),
        )

        payload_bin += glyphs_bytes + (b"\x00" * pad_g) + bitmap + (b"\x00" * pad_b)

    header_bin = struct.pack("<4sHH", b"EPDF", 1, len(rendered))

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(header_bin)
        f.write(entries_bin)
        if payload_pad:
            f.write(b"\x00" * payload_pad)
        f.write(payload_bin)

    total_kb = os.path.getsize(out_path) / 1024.0
    print(f"Wrote {out_path} ({total_kb:.1f} KB)")


def main():
    parser = argparse.ArgumentParser(description="Generate pixel-native 1bpp Japanese font pack (EPDF v1)")
    parser.add_argument("-o", "--out", default=DEFAULT_OUT, help="Output binary path")
    parser.add_argument("--x11-dir", default=X11_MISC_DIR, help="Path to X11 misc PCF bitmap fonts directory")
    args = parser.parse_args()

    codepoints = collect_codepoints()
    print(f"Collected {len(codepoints)} target codepoints.")

    # jp_12_reg: native 6x13 (ASCII/Latin) + 12x13ja (Japanese 12x13px)
    f_6x13 = PcfFont(os.path.join(args.x11_dir, "6x13.pcf.gz"))
    f_12x13ja = PcfFont(os.path.join(args.x11_dir, "12x13ja.pcf.gz"))

    def lookup_12(cp: int):
        # Prefer 6x13 for ASCII/halfwidth Latin; 12x13ja for Japanese/fullwidth
        if cp < 0x100:
            g = f_6x13.get_glyph_by_code(cp)
            if g is not None:
                return g
        g = f_12x13ja.get_glyph_by_code(cp)
        if g is not None:
            return g
        return f_6x13.get_glyph_by_code(cp)

    print("Packing jp_12_reg (native 6x13 + 12x13ja, 1:1 bitmap)...")
    data_12 = pack_native_font(f_12x13ja.ascent, f_12x13ja.descent, lookup_12, codepoints)
    print(f"  -> {len(data_12['glyphs'])} glyphs, {len(data_12['bitmap'])} bitmap bytes, "
          f"h={data_12['line_height']} (asc={data_12['ascent']}, desc={data_12['descent']})")

    # jp_14_reg: native 7x14 (ASCII/Latin) + 7x14-JISX0201 (halfwidth Kana) + k14 (14x14px Japanese)
    f_7x14 = PcfFont(os.path.join(args.x11_dir, "7x14.pcf.gz"))
    f_7x14_jis = PcfFont(os.path.join(args.x11_dir, "7x14-JISX0201.1976-0.pcf.gz"))
    f_k14 = PcfFont(os.path.join(args.x11_dir, "k14.pcf.gz"))
    jis0201_map = build_jisx0201_to_unicode_map(f_7x14_jis)
    jis0208_map = build_jisx0208_to_unicode_map(f_k14)

    def lookup_14(cp: int):
        if cp < 0x100:
            g = f_7x14.get_glyph_by_code(cp)
            if g is not None:
                return g
        if cp in jis0201_map:
            g = f_7x14_jis.get_glyph_by_code(jis0201_map[cp])
            if g is not None:
                return g
        if cp in jis0208_map:
            g = f_k14.get_glyph_by_code(jis0208_map[cp])
            if g is not None:
                return g
        return f_7x14.get_glyph_by_code(cp)

    print("Packing jp_14_reg (native 7x14 + 7x14-JISX0201 + k14, 1:1 bitmap)...")
    data_14 = pack_native_font(f_k14.ascent, f_k14.descent, lookup_14, codepoints)
    print(f"  -> {len(data_14['glyphs'])} glyphs, {len(data_14['bitmap'])} bitmap bytes, "
          f"h={data_14['line_height']} (asc={data_14['ascent']}, desc={data_14['descent']})")

    write_epdf([("jp_12_reg", data_12), ("jp_14_reg", data_14)], args.out)


if __name__ == "__main__":
    main()
