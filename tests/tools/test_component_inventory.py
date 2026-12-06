"""Component notice and distribution-decision gates."""

import importlib.util
from pathlib import Path
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("component_inventory", ROOT / "tools/release/component-inventory.py")
INVENTORY = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(INVENTORY)


class ComponentInventoryTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.workspace = Path(temporary.name)
        self.component = self.workspace / "module"
        self.component.mkdir()
        (self.component / "LICENSE").write_text("notice")
        self.inputs = {"dependencies": [
            {"name": "fixture", "revision": "1" * 40, "path": "module", "url": "https://example.invalid",
             "blobs": []}]}
        self.policy = {"fixture": {"revision": "1" * 40, "notice": "LICENSE",
                                  "decision": "preserve-upstream-notices"}}

    def test_unknown_component_revision_and_missing_notice_are_visible(self):
        self.assertEqual(INVENTORY.inventory(self.inputs, self.policy, self.workspace, {"fixture"})["issues"], [])
        self.inputs["dependencies"][0]["revision"] = "2" * 40
        self.assertIn("no distribution decision",
                      INVENTORY.inventory(self.inputs, self.policy, self.workspace, {"fixture"})["issues"][0])
        self.inputs["dependencies"][0]["revision"] = "1" * 40
        (self.component / "LICENSE").unlink()
        self.assertIn("notice is missing",
                      INVENTORY.inventory(self.inputs, self.policy, self.workspace, {"fixture"})["issues"][0])

    def test_missing_blob_notice_and_missing_selected_component_are_reported(self):
        self.inputs["dependencies"][0]["blobs"] = [
            {"path": "radio.bin", "license_path": "RADIO-LICENSE", "sha256": "0" * 64}]
        result = INVENTORY.inventory(self.inputs, self.policy, self.workspace, {"fixture", "missing"})
        self.assertTrue(any("blob notice is missing" in issue for issue in result["issues"]))
        self.assertTrue(any("selected component absent" in issue for issue in result["issues"]))

    def test_vendor_distribution_decision_only_blocks_selected_component(self):
        self.policy["fixture"]["decision"] = "vendor-binary-distribution-review-required"
        self.assertEqual(INVENTORY.inventory(self.inputs, self.policy, self.workspace, set())["issues"], [])
        self.assertIn("maintainer confirmation",
                      INVENTORY.inventory(self.inputs, self.policy, self.workspace, {"fixture"})["issues"][0])

    def test_notice_path_cannot_read_outside_the_component(self):
        self.policy["fixture"]["notice"] = "../outside-notice"
        with self.assertRaisesRegex(ValueError, "escapes"):
            INVENTORY.inventory(self.inputs, self.policy, self.workspace, {"fixture"})


if __name__ == "__main__":
    unittest.main()
