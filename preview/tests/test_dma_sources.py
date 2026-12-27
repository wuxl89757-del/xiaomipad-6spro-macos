"""Pinned SE-DMA provenance and host-only register boundary checks."""
from pathlib import Path
import hashlib
import re
import tomllib
import unittest

ROOT = Path(__file__).resolve().parents[1]
CANONICAL_DMA_IMPORTS = {
    "touch/dma-source/GeniSpi.c": "e2e2ced0d1788ba0c07c0d4b11585c5aa10c9cada069c136d52e34f02e9aaffb",
    "touch/dma-source/GeniSpi.h": "0a3687e58b4830f3c87799bae01d724443f1125566e8c15f8e6012b9acfa6aac",
    "touch/dma-source/LICENSE": "45e326bc5ca67488a547a30fbb713f1303d2770b3340443ebcf38717a62534f9",
    "touch/dma-source/SmmuBypass.h": "450f59f9e305e73add8de3e3a7bd1c7f1d155fdd6b1f284b60ec3d4d958e92b8",
}


class DmaSources(unittest.TestCase):
    def test_imports_and_derivative_are_distinct(self):
        origin = tomllib.loads((ROOT / "touch/DMA_ORIGIN.toml").read_text())
        self.assertEqual(origin["geni_commit"], "d73c35bae52f2404477c352239920ca5df8fba01")
        self.assertEqual(len(origin["file"]), 4)
        self.assertEqual({x["path"]: x["sha256"] for x in origin["file"]}, CANONICAL_DMA_IMPORTS)
        for item in origin["file"]:
            self.assertEqual(hashlib.sha256((ROOT / item["path"]).read_bytes()).hexdigest(), item["sha256"])
        self.assertNotIn("ShengTouchDma.c", [x["path"] for x in origin["file"]])

    def test_production_dma_has_no_fifo_or_irq_fallback(self):
        source = (ROOT / "ShengTouchDma.c").read_text()
        for name in ["SE_GENI_TX_FIFOn", "SE_GENI_RX_FIFOn", "SE_GENI_TX_FIFO_STATUS", "SE_GENI_RX_FIFO_STATUS",
                     "SE_GENI_TX_WATERMARK_REG", "SE_GENI_RX_WATERMARK_REG", "SE_GENI_RX_RFR_WATERMARK_REG", "allow_fifo_disabled"]:
            self.assertNotIn(name, source)
        self.assertNotRegex(source, r"\b0x2008\b")
        adapter = (ROOT / "ShengTouch.c").read_text()
        self.assertNotIn("sheng_gpio_xfer", adapter)
        self.assertIn("ShengTouchDmaTransfer", adapter)
        glue = (ROOT / "ShengTouchDmaUefi.c").read_text()
        self.assertIn("AllocatePages", glue)
        self.assertIn("AllocateMaxAddress", glue)
        self.assertIn("CacheMaintenanceLib.h", glue)
        self.assertNotIn("armcpu_spi_attach", glue)
        self.assertIn("sheng_dma_release_resources", glue)

    def test_irq_enable_restoration_has_pinned_register_facts(self):
        facts = tomllib.loads((ROOT / "touch/DMA_ORIGIN.toml").read_text())["dma_irq_enable_register_facts"]
        self.assertEqual(facts["commit"], "87ac0f2347eb433933841e6854950dd90e96e6b2")
        self.assertEqual(facts["sha256"], "e4bd79c0b3f21dafa1a6f58db8958b811605bec9cf8b6ca92fcfe076dac21a25")
        header = (ROOT / "ShengTouchDma.h").read_text()
        for name, value in [("TX_IRQ_EN", "0xc48U"), ("TX_IRQ_EN_CLR", "0xc50U"),
                            ("RX_IRQ_EN", "0xd48U"), ("RX_IRQ_EN_CLR", "0xd50U")]:
            self.assertRegex(header, r"#define SHENG_DMA_" + name + r"\s+" + value)

    def test_visible_timing_uses_guarded_frame_and_distinct_bus_measurements(self):
        adapter = (ROOT / "ShengTouch.c").read_text()
        self.assertIn("sheng_touch_timing_text(mStatus,ARRAY_SIZE(mStatus),mFrameUs,D->elapsed_us)", adapter)
        self.assertIn("ShengTouchTiming.h", (ROOT / "ShengPickerPreviewDxe.inf").read_text())
        self.assertIn("%5U", adapter)

    def test_timing_page_has_glyphs_and_fits_even_full_width_counters(self):
        header = (ROOT / "ShengTouchTiming.h").read_text()
        labels = dict(re.findall(r'#define SHENG_TOUCH_TIMING_LABEL_(\w+) "([^"]*)"', header))
        assets = (ROOT / "generated/PickerAssets.h").read_text()
        body = re.search(r"gPickerGlyphs\[[^;=]*?=\s*\{(.*?)\n\};", assets, re.S).group(1)
        glyphs = {}
        for row in re.findall(r"\{([^{}]+)\}", body):
            fields = [int(n, 0) for n in re.findall(r"-?0x[\dA-Fa-f]+|-?\b\d+\b", row)]
            glyphs[fields[0]] = fields[1]
        for guard, bus in [(22345, 67), (22345, 9), (67, 22345), (2**64-1, 2**64-1)]:
            rendered = f'{labels["GUARD"]}{guard}{labels["BUS"]}{bus}{labels["UNIT"]}'
            self.assertTrue(all(ord(c) in glyphs for c in rendered), rendered)
            self.assertLessEqual(sum(glyphs[ord(c)] for c in rendered), 1600, rendered)


if __name__ == "__main__":
    unittest.main()
