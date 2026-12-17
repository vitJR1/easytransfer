import tempfile
import unittest
from pathlib import Path

from easytransfer.transfer.paths import clean_parts, collect, make_plan, unique_name


class CleanPartsTest(unittest.TestCase):
    def test_normal(self):
        self.assertEqual(clean_parts("Фото/2024/a.jpg"), ["Фото", "2024", "a.jpg"])

    def test_rejects_traversal_and_absolute(self):
        for bad in ["../x", "a/../../x", "/abs", "", "a//b", ".", "a/./b", "..."]:
            with self.assertRaises(ValueError, msg=bad):
                clean_parts(bad)

    def test_sanitizes_windows_specials(self):
        self.assertEqual(clean_parts("C:/Windows/x.txt"), ["C_", "Windows", "x.txt"])
        self.assertEqual(clean_parts('a<b>|"?*.txt'), ["a_b_____.txt"])
        self.assertEqual(clean_parts("CON.txt"), ["_CON.txt"])
        self.assertEqual(clean_parts("name. "), ["name"])
        self.assertEqual(clean_parts("a\\b"), ["a", "b"])


class PlanTest(unittest.TestCase):
    def test_tops(self):
        plan = make_plan({"files": [{"path": "dir/a", "size": 5}, {"path": "dir/b/c", "size": 7},
                                    {"path": "solo.txt", "size": 1}], "dirs": ["dir", "dir/empty"]})
        self.assertEqual(plan.tops["dir"].kind, "dir")
        self.assertEqual((plan.tops["dir"].count, plan.tops["dir"].size), (2, 12))
        self.assertEqual(plan.tops["solo.txt"].kind, "file")
        self.assertEqual(plan.total, 13)
        self.assertTrue(plan.is_folder)

    def test_rejects_bad_lists(self):
        for header in [{"files": []},
                       {"files": [{"path": "a", "size": -1}]},
                       {"files": [{"path": "a", "size": 1}, {"path": "A", "size": 1}]},
                       {"files": [{"path": "a", "size": 1}, {"path": "a/b", "size": 1}]},
                       {"files": [{"path": "../a", "size": 1}]}]:
            with self.assertRaises(ValueError, msg=header):
                make_plan(header)


class FsTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)

    def tearDown(self):
        self._tmp.cleanup()

    def test_unique_name(self):
        (self.dir / "a.txt").touch()
        (self.dir / "a (1).txt.part").touch()
        self.assertEqual(unique_name(self.dir, "a.txt", False), "a (2).txt")
        self.assertEqual(unique_name(self.dir, "new", True), "new")
        (self.dir / "my.dir").mkdir()
        self.assertEqual(unique_name(self.dir, "my.dir", True), "my.dir (1)")

    def test_collect(self):
        root = self.dir / "R"
        (root / "sub" / "empty").mkdir(parents=True)
        (root / "x.txt").write_text("12")
        (root / "sub" / "y.bin").write_bytes(b"123")
        solo = self.dir / "solo.txt"
        solo.write_text("1")
        s = collect([root, solo])
        self.assertEqual(sorted(f.rel for f in s.files), ["R/sub/y.bin", "R/x.txt", "solo.txt"])
        self.assertEqual(sorted(s.dirs), ["R", "R/sub", "R/sub/empty"])
        self.assertEqual(s.total, 6)


if __name__ == "__main__":
    unittest.main()
