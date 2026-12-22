"""Map Studio fieldwork persistence. Run with python tests/test_fieldworks.py."""
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from map_studio import WorldCache


class FieldworksTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.cache = WorldCache(Path(scratch.name), "populated_worlds")
        self.path = self.cache.resolve_mod_dir("Iraq", create=True) / "fieldworks.txt"
        self.example = WorldCache(ROOT, "populated_worlds")
        self.example.mod_world_root = lambda: ROOT / "mods_dist/populated_worlds/World"
        self.works = self.example.load_fieldworks("Iraq")

    def test_roundtrip(self):
        self.assertEqual({f["kind"] for f in self.works}, {"net", "trench", "revet"})
        self.assertFalse(self.cache.load_fieldworks("Iraq"))
        self.cache.save_world("Iraq", [], [], [], self.works)
        self.assertEqual(self.cache.load_fieldworks("Iraq"), self.works)
        self.assertFalse(self.cache.load_fieldworks("Poland"))
        before = self.path.read_bytes()
        self.cache.save_world("Iraq", [], [], [])
        self.assertEqual(self.path.read_bytes(), before)
        result = self.cache.save_world("Iraq", [], [], [], [])
        self.assertEqual((Path(result["backupDir"]) / self.path.name).read_bytes(), before)
        self.assertEqual(self.cache.load_fieldworks("Iraq"), [])

    def test_invalid_placement(self):
        self.cache.save_world("Iraq", [], [], [], self.works)
        for item in (dict(kind="net", x=-1, z=0, angle=10),
                     dict(kind="revet", x=5, z=192001, angle=10),
                     dict(kind="trench", x=0, z=0, x2=0, z2=0),
                     dict(kind="trench", x=0, z=0, x2=501, z2=0)):
            with self.assertRaises(ValueError):
                self.cache.save_world("Iraq", [], [], [], [item])
            self.assertEqual(self.cache.load_fieldworks("Iraq"), self.works)


if __name__ == "__main__":
    unittest.main()
