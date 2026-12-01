"""Regression checks for weighted progress and the actual offline inventory."""
import copy
import importlib.util
import json
import pathlib
import subprocess
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("progress", ROOT / "scripts/progress.py")
viewer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(viewer)


class ProgressTest(unittest.TestCase):
    def setUp(self):
        self.data = {"schema_version": 1, "inventory_comprehensive": False,
                     "current_task": "current", "next_task": "next", "updated_at": "now",
                     "components": [{"name": "Example", "features": [
                         {"id": "a", "weight": 1, "status": "completed", "evidence": ["test"]},
                         {"id": "b", "weight": 3, "status": "in_progress", "evidence": []}]}]}

    def test_weighted_not_feature_count(self):
        output = viewer.render(self.data)
        self.assertIn("25.00%", output)
        self.assertIn("1/2 completed; weight: 1/4", output)
        self.assertIn("estimated", output)
        self.assertIn("Current task: current", output)
        self.assertIn("Next task: next", output)
        self.assertIn("Latest update: now", output)
        for status in ("pending", "blocked", "in_progress"):
            self.data["components"][0]["features"][1]["status"] = status
            self.assertIn("25.00%", viewer.render(self.data))

    def test_invalid_data(self):
        for key, value in (("weight", 0), ("weight", 6), ("weight", True),
                           ("status", "verified"), ("evidence", []), ("id", "b")):
            data = copy.deepcopy(self.data)
            data["components"][0]["features"][0][key] = value
            with self.assertRaises(ValueError):
                viewer.render(data)

    def test_inventory_and_read_only_script(self):
        path = ROOT / "docs/progress.json"
        original = path.read_bytes()
        data = json.loads(original)
        expected = viewer.render(data)
        actual = subprocess.check_output([ROOT / "scripts/progress.sh"], text=True)
        self.assertEqual(actual, expected + "\n")
        self.assertEqual(path.read_bytes(), original)
        self.assertEqual(len(data["components"]), 39)  # 38 upstream + infrastructure


unittest.main()
