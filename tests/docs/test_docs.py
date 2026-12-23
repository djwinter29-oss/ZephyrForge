"""Regression tests for local Markdown link and heading validation."""

import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


CHECKER_SPEC = importlib.util.spec_from_file_location("check_docs", Path(__file__).with_name("check_docs.py"))
CHECKER = importlib.util.module_from_spec(CHECKER_SPEC)
CHECKER_SPEC.loader.exec_module(CHECKER)


class DocumentationLinkTests(unittest.TestCase):
    def test_legacy_firmware_build_fragments_remain_valid(self):
        source = Path(__file__).resolve().parents[2] / "docs" / "development" / "firmware-build.md"
        for fragment in ("cross-host-image-comparison", "manual-workspace-setup", "manual-builds",
                         "esp32-s3-family", "raspberry-pi-pico-family", "stm32-family"):
            with self.subTest(fragment=fragment):
                self.assertIsNone(CHECKER.link_failure(source, f"#{fragment}"))

    def test_checker_finds_repository_from_another_directory(self):
        with tempfile.TemporaryDirectory() as temporary:
            subprocess.run([sys.executable, str(Path(__file__).resolve().with_name("check_docs.py"))],
                           cwd=temporary, check=True, capture_output=True, text=True)

    def test_heading_anchors_support_markdown_and_duplicate_headings(self):
        anchors = CHECKER.heading_anchors(
            "# A `Code` heading\n# A Code heading\n# [Linked](https://example.test) heading\n"
            "# Fish &amp; chips\n```\n# Not a heading\n```\n"
        )
        self.assertEqual(
            anchors, {"a-code-heading", "a-code-heading-1", "linked-heading", "fish--chips"}
        )

    def test_local_and_cross_file_fragments_are_checked(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "index.md"
            target = root / "guide.md"
            source.write_text("# Start\n", encoding="utf-8")
            target.write_text("# Setup\n", encoding="utf-8")

            self.assertIsNone(CHECKER.link_failure(source, "#start"))
            self.assertIsNone(CHECKER.link_failure(source, "guide.md#setup"))
            self.assertIn("missing fragment", CHECKER.link_failure(source, "#missing"))
            self.assertIn("missing fragment", CHECKER.link_failure(source, "guide.md#missing"))
            self.assertIn("missing ", CHECKER.link_failure(source, "absent.md#setup"))

    def test_github_main_links_are_checked_against_the_checkout(self):
        source = CHECKER.ROOT / "host/python/README.md"
        base = "https://github.com/djwinter29-oss/ZephyrForge/"
        self.assertIsNone(CHECKER.link_failure(source, base + "tree/main/docs"))
        self.assertIn("missing fragment", CHECKER.link_failure(source, base + "blob/main/README.md#absent"))
        self.assertIn("missing ", CHECKER.link_failure(source, base + "blob/main/docs/absent.md"))
        self.assertIsNone(CHECKER.link_failure(source, base + "blob/other/docs/absent.md"))

    def test_missing_and_duplicate_ownership(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            ownership = root / "ownership.md"
            ownership.write_text(
                "| A | [A](a.md) | See [C](c.md) |\n"
                "| Other | [A again](./a.md) | Also A |\n"
                "| B | [B](b.md) | Only B |\n", encoding="utf-8"
            )
            failures = CHECKER.ownership_failures(ownership, [root / name for name in ("a.md", "b.md", "c.md")])
            self.assertEqual(len(failures), 2)
            self.assertIn("found 2", failures[0])
            self.assertIn("found 0", failures[1])


if __name__ == "__main__":
    unittest.main()
