"""Exercise the imported assets and the actual preview text without a C compiler."""
from pathlib import Path
import hashlib
import re
import tomllib
import unittest

ROOT = Path(__file__).resolve().parents[1]
CANONICAL_IMPORTS = {
    "UiPicker.c": "952c5ec16301edc975adec4ad9a74e450e2cb1986dfc74b5a01a0bd81f0cbc16",
    "PickerLogic.h": "c001e9ff79348d35711ab5257465a4fda9b609f57639d99c730f5734b044c156",
    "generated/PickerAssets.h": "49279dd62b778a3dcff5bec5482bba7aec0908e239d45aad9c033eeb9d190609",
}


def array(source, name):
    found = re.search(r"\b" + name + r"\[[^\]]*\]\s*=\s*\{(.*?)\};", source, re.S)
    if not found:
        raise ValueError(f"missing array: {name}")
    return [int(v, 0) for v in re.findall(r"0x[\dA-Fa-f]+|\b\d+\b", found.group(1))]


class Assets(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = (ROOT / "generated/PickerAssets.h").read_text(encoding="utf-8")
        body = re.search(r"gPickerGlyphs\[[^;=]*?=\s*\{(.*?)\n\};", cls.source, re.S).group(1)
        cls.glyphs = [tuple(int(n, 0) for n in re.findall(r"-?0x[\dA-Fa-f]+|-?\b\d+\b", row))
                      for row in re.findall(r"\{([^{}]+)\}", body)]

    def test_every_rle_run_finishes_exactly_at_its_declared_boundary(self):
        """Catches corrupt offsets/runs that the renderer would read past."""
        streams = array(self.source, "gPickerIconRle")
        offsets = array(self.source, "gPickerOsIconOff") + array(self.source, "gPickerUtilIconOff")
        for index, start in enumerate(offsets):
            end = offsets[index + 1] if index + 1 < len(offsets) else len(streams)
            self.assertEqual(sum((b >> 2) + 1 for b in streams[start:end]), 144 * 144 if index < 4 else 36 * 36)
        glyph_rle = array(self.source, "gPickerGlyphRle")
        for index, glyph in enumerate(self.glyphs):
            _, _, width, height, _, _, start = glyph
            end = self.glyphs[index + 1][6] if index + 1 < len(self.glyphs) else len(glyph_rle)
            self.assertEqual(sum((b >> 2) + 1 for b in glyph_rle[start:end]), width * height)

    def test_preview_messages_have_glyphs_and_fit_the_minimum_band(self):
        """Catches invisible warning letters or a clipped safety notice."""
        glyphs = {g[0]: g for g in self.glyphs}
        messages = "\n".join((ROOT / path).read_text(encoding="ascii")
                             for path in ["PreviewMessages.h", "PreviewRenderMessages.h"])
        strings = re.findall(r'L"((?:\\.|[^"\\])*)"', messages)
        self.assertGreater(len(strings), 5)
        for encoded in strings:
            # C hex escapes are variable length, unlike Python's two-digit \\x escape.
            text = re.sub(r"\\x([\dA-Fa-f]+)", lambda m: chr(int(m.group(1), 16)), encoded)
            self.assertTrue(all(ord(c) in glyphs for c in text), text)
            self.assertLessEqual(sum(glyphs[ord(c)][1] for c in text), 1600, text)
        definitions = dict(re.findall(r'#define\s+(SHENG_\w+)\s+L"((?:\\.|[^"\\])*)"', messages))
        for name in ["SELECT_EN", "SELECT_ZH", "MACOS_EN", "MACOS_ZH", "ANDROID_EN", "ANDROID_ZH", "NO_INPUT", "INPUT_ERROR"]:
            for suffix in ["SHENG_RENDER_NO_BUFFER", "SHENG_RENDER_DISPLAY_ERROR"]:
                encoded = definitions["SHENG_PREVIEW_" + name] + " / " + definitions[suffix]
                text = re.sub(r"\\x([\dA-Fa-f]+)", lambda m: chr(int(m.group(1), 16)), encoded)
                self.assertLessEqual(sum(glyphs[ord(c)][1] for c in text), 1600, text)
        codes = [g[0] for g in self.glyphs]
        self.assertEqual(codes, sorted(set(codes)))

    def test_imported_files_match_the_recorded_original_bytes(self):
        manifest = tomllib.loads((ROOT / "ORIGIN.toml").read_text(encoding="utf-8"))
        self.assertEqual(len(manifest["file"]), 6)
        for item in manifest["file"]:
            self.assertEqual(hashlib.sha256((ROOT / item["path"]).read_bytes()).hexdigest(), item["sha256"])

    def test_renderer_imports_match_the_canonical_pinned_git_blobs(self):
        """Catches Windows checkout line-ending conversion and accidental renderer edits."""
        for path, expected in CANONICAL_IMPORTS.items():
            self.assertEqual(hashlib.sha256((ROOT / path).read_bytes()).hexdigest(), expected, path)


if __name__ == "__main__":
    unittest.main()
