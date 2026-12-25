"""Tests for tools/fonts/make_vlw.py, written from docs/specs/PHASE8.md only.

The generator is exercised through its CLI. The VLW parser below mirrors
TFT_eSPI 2.5.43 Extensions/Smooth_font.cpp (loadFont / loadMetrics).
"""

import json
import re
import shutil
import struct
import subprocess
import sys
from collections import namedtuple
from functools import lru_cache
from pathlib import Path

import freetype
import pytest

ROOT = Path(__file__).resolve().parents[3]
GENERATOR = ROOT / "tools" / "fonts" / "make_vlw.py"
MANIFEST = ROOT / "tools" / "fonts" / "fonts.json"
SRC_FONTS = ROOT / "src" / "fonts"
ASSETS = ROOT / "assets" / "fonts"

MEDIUM = ASSETS / "Inter-Medium.ttf"
SEMIBOLD = ASSETS / "Inter-SemiBold.ttf"
BOLD = ASSETS / "Inter-Bold.ttf"

ASCII = "".join(chr(c) for c in range(0x20, 0x7F))

# §2.3 table: symbol -> (header file, ttf basename, default px)
FONT_SET = {
    "INTER_MED_10": ("inter_med_10.h", "Inter-Medium.ttf", 10),
    "INTER_MED_14": ("inter_med_14.h", "Inter-Medium.ttf", 14),
    "INTER_SEMI_22": ("inter_semi_22.h", "Inter-SemiBold.ttf", 22),
    "INTER_BOLD_24": ("inter_bold_24.h", "Inter-Bold.ttf", 24),
    "INTER_BOLD_46": ("inter_bold_46.h", "Inter-Bold.ttf", 46),
}
BOLD_46_SUBSET = "0123456789.,%-: "      # §11.23, if not "ascii"

Glyph = namedtuple("Glyph", "code height width advance dy dx pad bitmap")
Font = namedtuple("Font", "count version size mboxy ascent descent glyphs")


# --------------------------------------------------------------------------
# helpers
# --------------------------------------------------------------------------

def run(*args, cwd=ROOT):
    # Without this, every "must fail" test would pass when the script is absent.
    assert GENERATOR.is_file(), f"generator not found: {GENERATOR}"
    return subprocess.run(
        [sys.executable, str(GENERATOR), *map(str, args)],
        cwd=cwd, capture_output=True, encoding="utf-8", errors="replace",
        timeout=300,
    )


def generate(out, ttf=MEDIUM, px=14, symbol="TEST_FONT", chars=None):
    args = [ttf, px, symbol, out]
    if chars is not None:
        args += ["--chars", chars]
    proc = run(*args)
    assert proc.returncode == 0, f"generator failed:\n{proc.stdout}\n{proc.stderr}"
    assert Path(out).is_file(), "exit 0 but no output file"
    return read_header(out)


def read_header(path):
    raw = Path(path).read_bytes()
    if b"\r" in raw:
        pytest.fail(f"CR in generated header {path} (§11.22: LF only)")
    return raw


def header_lines(raw):
    return raw.decode("utf-8").splitlines()


def array_body(raw, symbol):
    text = raw.decode("utf-8")
    m = re.search(
        r"^const uint8_t %s\[\] PROGMEM = \{(.*?)\};" % re.escape(symbol),
        text, re.S | re.M)
    assert m, f"no 'const uint8_t {symbol}[] PROGMEM = {{ ... }};' in header"
    return m.group(1)


def array_bytes(raw, symbol):
    """Strict C initializer: 0xHH tokens separated by commas."""
    tokens = [t.strip() for t in array_body(raw, symbol).split(",")]
    if tokens and tokens[-1] == "":      # one trailing comma is legal C
        tokens.pop()
    bad = [t for t in tokens if not re.fullmatch(r"0[xX][0-9a-fA-F]{2}", t)]
    if bad:  # plain fail: pytest introspection of huge values is very slow
        pytest.fail(f"not comma-separated 0xHH tokens, e.g. {bad[0][:60]!r}")
    return bytes(int(t, 16) for t in tokens)


def parse_vlw(data):
    assert len(data) >= 24, "shorter than the VLW header"
    count, version, size, mboxy, ascent, descent = struct.unpack_from(">6i", data, 0)
    assert 0 <= count <= 0xFFFF
    bitmap_at = 24 + 28 * count          # loadMetrics: headerPtr + gCount * 28
    assert len(data) >= bitmap_at, "metrics table truncated"
    glyphs = []
    for i in range(count):
        code, h, w, adv, dy, dx, pad = struct.unpack_from(">7i", data, 24 + 28 * i)
        assert h >= 0 and w >= 0
        bitmap = data[bitmap_at:bitmap_at + w * h]
        assert len(bitmap) == w * h, f"bitmap of U+{code:04X} truncated"
        bitmap_at += w * h
        glyphs.append(Glyph(code, h, w, adv, dy, dx, pad, bitmap))
    assert bitmap_at == len(data), f"{len(data) - bitmap_at} trailing bytes"
    return Font(count, version, size, mboxy, ascent, descent, glyphs)


def load(raw, symbol="TEST_FONT"):
    return parse_vlw(array_bytes(raw, symbol))


def freetype_glyphs(ttf, px, chars):
    """Independent render with exactly the settings of §2.2 / §11.8."""
    face = freetype.Face(str(ttf))
    face.set_pixel_sizes(0, px)
    out = []
    for code in sorted({ord(c) for c in chars}):
        index = face.get_char_index(code)
        assert index != 0, f"test bug: U+{code:04X} not in {ttf.name}"
        face.load_glyph(index, freetype.FT_LOAD_RENDER)
        g = face.glyph
        bm = g.bitmap
        h, w, pitch = bm.rows, bm.width, bm.pitch
        assert pitch >= 0
        buf = bytes(bm.buffer)
        pixels = b"".join(buf[r * pitch:r * pitch + w] for r in range(h))
        out.append(Glyph(code, h, w, (g.advance.x + 32) >> 6,
                         g.bitmap_top, g.bitmap_left, 0, pixels))
    return out


def expected_ascent_descent(glyphs):
    sized = [g for g in glyphs if g.width and g.height]
    ascent = max([0] + [g.dy for g in sized])
    descent = max([0] + [g.height - g.dy for g in sized])
    return ascent, descent


def expected_comment(ttf_name, px, chars):
    codes = sorted({ord(c) for c in chars})
    if codes == list(range(0x20, 0x7F)):
        spec = "ascii"
    else:
        spec = ",".join(f"U+{c:04X}" for c in codes)
    return (f"// Generated by tools/fonts/make_vlw.py from {ttf_name} at {px} px, "
            f"chars={spec} \u2014 do not edit")


@pytest.fixture(scope="module")
def ascii_raw(tmp_path_factory):
    """Cached default (95 glyph) generation: ascii_raw(ttf, px) -> bytes."""
    base = tmp_path_factory.mktemp("ascii")

    @lru_cache(maxsize=None)
    def make(ttf, px):
        return generate(base / f"{ttf.stem}_{px}.h", ttf=ttf, px=px)

    return make


SIZES = [(MEDIUM, 10), (MEDIUM, 14), (SEMIBOLD, 22), (BOLD, 24), (BOLD, 46)]
SIZE_IDS = [f"{t.stem}-{p}" for t, p in SIZES]


# --------------------------------------------------------------------------
# VLW content (§2.2, §11.2, §11.8, §11.20)
# --------------------------------------------------------------------------

@pytest.mark.parametrize("ttf,px", SIZES, ids=SIZE_IDS)
def test_header_fields_and_glyph_table(ascii_raw, ttf, px):
    font = load(ascii_raw(ttf, px))
    assert font.count == 95
    assert font.version == 11
    assert font.size == px
    assert font.mboxy == 0
    assert [g.code for g in font.glyphs] == list(range(0x20, 0x7F))
    assert all(g.pad == 0 for g in font.glyphs)


@pytest.mark.parametrize("ttf,px", SIZES, ids=SIZE_IDS)
def test_total_bitmap_bytes(ascii_raw, ttf, px):
    raw = ascii_raw(ttf, px)
    data = array_bytes(raw, "TEST_FONT")
    font = parse_vlw(data)  # also rejects truncation and trailing bytes
    total = sum(g.width * g.height for g in font.glyphs)
    assert total > 0
    assert len(data) == 24 + 28 * 95 + total


@pytest.mark.parametrize("ttf,px", SIZES, ids=SIZE_IDS)
def test_space_glyph(ascii_raw, ttf, px):
    space = load(ascii_raw(ttf, px)).glyphs[0]
    assert space.code == 0x20
    assert (space.width, space.height) == (0, 0)
    assert space.advance > 0


@pytest.mark.parametrize("ttf,px", SIZES, ids=SIZE_IDS)
def test_value_ranges(ascii_raw, ttf, px):
    for g in load(ascii_raw(ttf, px)).glyphs:
        assert 0 <= g.height <= 255, g.code
        assert 0 <= g.width <= 255, g.code
        assert 0 <= g.advance <= 255, g.code
        assert -128 <= g.dx <= 127, g.code
        assert -32768 <= g.dy <= 32767, g.code


@pytest.mark.parametrize("ttf,px", SIZES, ids=SIZE_IDS)
def test_ascent_descent_consistent_with_metrics(ascii_raw, ttf, px):
    font = load(ascii_raw(ttf, px))
    assert (font.ascent, font.descent) == expected_ascent_descent(font.glyphs)


@pytest.mark.parametrize("ttf,px", SIZES, ids=SIZE_IDS)
def test_glyphs_match_freetype_render(ascii_raw, ttf, px):
    """Metrics (incl. xAdvance rounding) and 8-bit bitmaps, glyph by glyph."""
    actual = load(ascii_raw(ttf, px)).glyphs
    expected = freetype_glyphs(ttf, px, ASCII)
    assert len(actual) == len(expected)
    for a, e in zip(actual, expected):
        assert a[:7] == e[:7], f"metrics differ for U+{e.code:04X}"
        assert a.bitmap == e.bitmap, f"bitmap differs for U+{e.code:04X}"


def test_bitmaps_are_antialiased(ascii_raw):
    pixels = b"".join(g.bitmap for g in load(ascii_raw(MEDIUM, 14)).glyphs)
    assert any(0 < p < 255 for p in pixels)


# --------------------------------------------------------------------------
# header text (§2.2, §11.20)
# --------------------------------------------------------------------------

def test_header_text_structure(ascii_raw):
    raw = ascii_raw(MEDIUM, 14)
    lines = header_lines(raw)
    assert lines[0] == expected_comment("Inter-Medium.ttf", 14, ASCII)
    code = [ln.strip() for ln in lines[1:] if ln.strip()]
    assert code[0] == "#pragma once"
    assert code[1] == "#include <pgmspace.h>"
    assert code[2].startswith("const uint8_t TEST_FONT[] PROGMEM = {")
    assert code[-1] == "};"


def test_header_has_16_hex_values_per_line(ascii_raw):
    body = array_body(ascii_raw(MEDIUM, 14), "TEST_FONT")
    counts = [len(re.findall(r"0[xX][0-9a-fA-F]+", ln))
              for ln in body.splitlines() if ln.strip()]
    assert len(counts) > 1
    assert set(counts[:-1]) == {16}
    assert 1 <= counts[-1] <= 16


def test_symbol_name_and_px_are_used(tmp_path):
    raw = generate(tmp_path / "x.h", ttf=BOLD, px=17, symbol="MY_SYMBOL_17",
                   chars="A")
    assert load(raw, "MY_SYMBOL_17").size == 17
    assert header_lines(raw)[0] == expected_comment("Inter-Bold.ttf", 17, "A")


def test_comment_uses_ttf_basename_only(tmp_path):
    sub = tmp_path / "some_dir"
    sub.mkdir()
    ttf = sub / "Renamed-Face.ttf"
    shutil.copyfile(MEDIUM, ttf)
    raw = generate(tmp_path / "x.h", ttf=ttf, px=12, chars="A")
    assert header_lines(raw)[0] == expected_comment("Renamed-Face.ttf", 12, "A")
    assert b"some_dir" not in raw


# --------------------------------------------------------------------------
# determinism (§2.2)
# --------------------------------------------------------------------------

@pytest.mark.parametrize("chars", [None, "9876543210.%\u00b0"],
                         ids=["ascii", "chars"])
def test_two_runs_are_byte_identical(tmp_path, chars):
    first = generate(tmp_path / "a.h", px=14, chars=chars)
    second = generate(tmp_path / "b.h", px=14, chars=chars)
    assert first == second


# --------------------------------------------------------------------------
# --chars (§2.3, §11.8, §11.20)
# --------------------------------------------------------------------------

def test_chars_are_deduplicated_and_sorted(tmp_path):
    given = "9:1199  0%:"
    raw = generate(tmp_path / "x.h", ttf=BOLD, px=46, chars=given)
    font = load(raw)
    codes = sorted({ord(c) for c in given})
    assert font.count == len(codes)
    assert [g.code for g in font.glyphs] == codes
    assert font.glyphs == freetype_glyphs(BOLD, 46, given)
    assert (font.ascent, font.descent) == expected_ascent_descent(font.glyphs)
    assert header_lines(raw)[0] == expected_comment("Inter-Bold.ttf", 46, given)


def test_chars_order_and_repeats_do_not_change_output(tmp_path):
    first = generate(tmp_path / "a.h", chars="cbaabc")
    second = generate(tmp_path / "b.h", chars="abc")
    assert first == second


def test_chars_non_ascii_bmp(tmp_path):
    given = "\u20acA\u00b0\u00e9"  # euro, A, degree, e-acute
    raw = generate(tmp_path / "x.h", px=14, chars=given)
    font = load(raw)
    assert [g.code for g in font.glyphs] == [0x41, 0xB0, 0xE9, 0x20AC]
    assert font.glyphs == freetype_glyphs(MEDIUM, 14, given)
    assert header_lines(raw)[0] == (
        "// Generated by tools/fonts/make_vlw.py from Inter-Medium.ttf at 14 px, "
        "chars=U+0041,U+00B0,U+00E9,U+20AC \u2014 do not edit")


def test_chars_equal_to_full_ascii_is_labelled_ascii(tmp_path, ascii_raw):
    raw = generate(tmp_path / "x.h", ttf=MEDIUM, px=14, chars=ASCII[::-1])
    assert header_lines(raw)[0] == expected_comment("Inter-Medium.ttf", 14, ASCII)
    assert raw == ascii_raw(MEDIUM, 14)


def test_single_cli_chars_ascii_is_literal(tmp_path):
    """§11.35: the keyword "ascii" exists only in fonts.json."""
    raw = generate(tmp_path / "x.h", px=14, chars="ascii")
    font = load(raw)
    assert font.count == 4
    assert [g.code for g in font.glyphs] == [ord(c) for c in "acis"]
    assert header_lines(raw)[0] == expected_comment("Inter-Medium.ttf", 14, "acis")


def test_ascent_clamped_to_zero(tmp_path):
    ref = freetype_glyphs(MEDIUM, 10, "_")[0]
    assert ref.width and ref.height and ref.dy <= 0, "precondition"
    font = load(generate(tmp_path / "x.h", px=10, chars="_"))
    assert font.ascent == 0
    assert font.descent == ref.height - ref.dy


def test_descent_clamped_to_zero(tmp_path):
    ref = freetype_glyphs(MEDIUM, 10, "-")[0]
    assert ref.height - ref.dy < 0, "precondition"
    font = load(generate(tmp_path / "x.h", px=10, chars="-"))
    assert font.descent == 0
    assert font.ascent == ref.dy


def test_no_sized_glyph_gives_zero_ascent_descent(tmp_path):
    font = load(generate(tmp_path / "x.h", px=14, chars=" "))
    assert font.count == 1
    assert (font.ascent, font.descent) == (0, 0)


BAD_CHARS = {
    "missing-U+4E00": "\u4e00",
    "missing-among-valid": "AB\u4e00C",
    "empty": "",
    "non-bmp-present-in-inter": "\U0001F130",
    "non-bmp-among-valid": "A\U0001F130",
}


@pytest.mark.parametrize("chars", BAD_CHARS.values(), ids=BAD_CHARS.keys())
def test_bad_chars_fail_without_output(tmp_path, chars):
    out = tmp_path / "x.h"
    proc = run(MEDIUM, 14, "TEST_FONT", out, "--chars", chars)
    assert proc.returncode != 0
    assert not out.exists()


def test_bad_chars_leave_existing_output_untouched(tmp_path):
    out = tmp_path / "x.h"
    out.write_bytes(b"previous content\n")
    proc = run(MEDIUM, 14, "TEST_FONT", out, "--chars", "A\u4e00")
    assert proc.returncode != 0
    assert out.read_bytes() == b"previous content\n"


def out_of_range_fields(ttf, px, char):
    """Which loader fields (§2.2) this glyph overflows, per FreeType."""
    g = freetype_glyphs(ttf, px, char)[0]
    limits = {"height": (0, 255), "width": (0, 255), "advance": (0, 255),
              "dx": (-128, 127), "dy": (-32768, 32767)}
    return {name for name, (lo, hi) in limits.items()
            if not lo <= getattr(g, name) <= hi}


# Each case overflows exactly one field, so each check is needed on its own.
# No dY case: no Inter glyph can exceed int16 dY while its height stays <= 255
# (that needs |top| / height > 128).
RANGE_CASES = {
    "height-only": (300, "|", "height"),
    "width-only": (249, "\u20dc", "width"),
    "xadvance-only": (1200, " ", "advance"),
    "dx-below-int8": (400, "\u0326", "dx"),
    "dx-above-int8": (700, "\u0313", "dx"),
}


@pytest.mark.parametrize("px,char,field", RANGE_CASES.values(),
                         ids=RANGE_CASES.keys())
def test_out_of_range_metric_fails_without_output(tmp_path, px, char, field):
    assert out_of_range_fields(MEDIUM, px, char) == {field}, "precondition"
    out = tmp_path / "x.h"
    proc = run(MEDIUM, px, "TEST_FONT", out, "--chars", char)
    assert proc.returncode != 0
    assert not out.exists()


@pytest.mark.parametrize("px,char,field", RANGE_CASES.values(),
                         ids=RANGE_CASES.keys())
def test_out_of_range_metric_leaves_existing_output(tmp_path, px, char, field):
    assert out_of_range_fields(MEDIUM, px, char) == {field}, "precondition"
    out = tmp_path / "x.h"
    out.write_bytes(b"previous content\n")
    proc = run(MEDIUM, px, "TEST_FONT", out, "--chars", "A" + char)
    assert proc.returncode != 0
    assert out.read_bytes() == b"previous content\n"


# --------------------------------------------------------------------------
# --manifest (§11.15, §11.20)
# --------------------------------------------------------------------------

def write_manifest(path, fonts):
    path.write_text(json.dumps({"fonts": fonts}), encoding="utf-8")
    return path


def entry(symbol, file, ttf, px, chars):
    return {"symbol": symbol, "file": file, "ttf": f"assets/fonts/{ttf}",
            "px": px, "chars": chars}


def test_manifest_matches_single_font_cli_from_any_cwd(tmp_path):
    out = tmp_path / "out"
    out.mkdir()
    manifest = write_manifest(tmp_path / "m.json", [
        entry("ONE", "one.h", "Inter-Medium.ttf", 12, "ascii"),
        entry("TWO", "two.h", "Inter-Bold.ttf", 30, "210\u00b0"),
    ])
    elsewhere = tmp_path / "elsewhere"   # manifest paths are repo-root relative
    elsewhere.mkdir()
    proc = run("--manifest", manifest, "--out", out, cwd=elsewhere)
    assert proc.returncode == 0, proc.stderr
    assert sorted(p.name for p in out.iterdir()) == ["one.h", "two.h"]

    one = generate(tmp_path / "one.h", ttf=MEDIUM, px=12, symbol="ONE")
    two = generate(tmp_path / "two.h", ttf=BOLD, px=30, symbol="TWO",
                   chars="210\u00b0")
    assert read_header(out / "one.h") == one
    assert read_header(out / "two.h") == two


@pytest.mark.parametrize("chars", ["A\u4e00", "", "\U0001F130"],
                         ids=["missing", "empty", "non-bmp"])
def test_manifest_bad_chars_fail(tmp_path, chars):
    out = tmp_path / "out"
    out.mkdir()
    manifest = write_manifest(tmp_path / "m.json", [
        entry("BAD", "bad.h", "Inter-Medium.ttf", 12, chars)])
    proc = run("--manifest", manifest, "--out", out)
    assert proc.returncode != 0
    assert not (out / "bad.h").exists()


# --------------------------------------------------------------------------
# committed fonts.json and src/fonts (§2.3, §7, §11.15, §11.19, §11.20)
# --------------------------------------------------------------------------

def committed_fonts():
    assert MANIFEST.is_file(), f"manifest missing: {MANIFEST}"
    return json.loads(MANIFEST.read_text(encoding="utf-8"))


def test_manifest_schema():
    data = committed_fonts()
    assert set(data) == {"fonts"}
    assert isinstance(data["fonts"], list)
    for e in data["fonts"]:
        assert set(e) == {"symbol", "file", "ttf", "px", "chars"}, e
        assert all(isinstance(e[k], str) and e[k]
                   for k in ("symbol", "file", "ttf", "chars")), e
        assert type(e["px"]) is int, e
        assert not Path(e["ttf"]).is_absolute(), e
        assert "\\" not in e["file"] and "/" not in e["file"], e
        assert (ROOT / e["ttf"]).is_file(), e


def test_manifest_font_set():
    fonts = committed_fonts()["fonts"]
    assert sorted(e["symbol"] for e in fonts) == sorted(FONT_SET)
    for e in fonts:
        file, ttf, default_px = FONT_SET[e["symbol"]]
        assert e["file"] == file
        assert e["ttf"] == f"assets/fonts/{ttf}"
        assert abs(e["px"] - default_px) <= 2, e
        if e["symbol"] == "INTER_MED_10":
            assert 9 <= e["px"] <= 10, e          # §11.19
        if e["chars"] == "ascii":
            continue
        if e["symbol"] == "INTER_BOLD_46":
            assert set(e["chars"]) == set(BOLD_46_SUBSET), e
        else:
            assert set(e["chars"]) == set(ASCII), e


@pytest.fixture(scope="module")
def regenerated(tmp_path_factory):
    fonts = committed_fonts()["fonts"]
    out = tmp_path_factory.mktemp("manifest_out")
    proc = run("--manifest", MANIFEST, "--out", out)
    assert proc.returncode == 0, proc.stderr
    return fonts, out


def test_manifest_output_parses_and_matches_entries(regenerated):
    fonts, out = regenerated
    assert sorted(p.name for p in out.iterdir()) == sorted(e["file"] for e in fonts)
    for e in fonts:
        chars = ASCII if e["chars"] == "ascii" else e["chars"]
        raw = read_header(out / e["file"])
        font = load(raw, e["symbol"])
        assert font.size == e["px"]
        assert [g.code for g in font.glyphs] == sorted({ord(c) for c in chars})
        assert header_lines(raw)[0] == expected_comment(
            Path(e["ttf"]).name, e["px"], chars)


def test_small_face_height_fits_diag_row(regenerated):
    """§11.19: uiFontHeight(Small) <= 13; the loader uses ascent + descent."""
    fonts, out = regenerated
    e = next(e for e in fonts if e["symbol"] == "INTER_MED_10")
    font = load((out / e["file"]).read_bytes(), e["symbol"])
    assert font.ascent + font.descent <= 13


def test_committed_headers_match_regeneration(tmp_path):
    assert SRC_FONTS.is_dir(), f"generated fonts missing: {SRC_FONTS}"
    fonts = committed_fonts()["fonts"]
    proc = run("--manifest", MANIFEST, "--out", tmp_path)
    assert proc.returncode == 0, proc.stderr
    assert (sorted(p.name for p in SRC_FONTS.glob("*.h"))
            == sorted(e["file"] for e in fonts))
    for e in fonts:
        committed = (SRC_FONTS / e["file"]).read_bytes()
        fresh = (tmp_path / e["file"]).read_bytes()
        if committed != fresh:  # no byte diff: far too slow on big headers
            pytest.fail(f"src/fonts/{e['file']} is stale or hand-edited")
