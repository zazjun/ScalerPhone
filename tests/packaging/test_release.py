"""Container, manifest and quarantine tests for the frozen packager."""
from pathlib import Path
import tempfile
import unittest
import zipfile
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/packaging"))
import release as p

class FormatTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)
        self.f = self.dir / "ok.zip"
        self.entries = {"LICENSE": b"license", "a/file.js": b"body", "NOTICE.txt": b"notice"}
        p.archive(self.f, self.entries, [2026, 12, 13, 0, 0, 0])
        self.spec = {"entries": {name: {"sha256": p.sha(blob)} for name, blob in self.entries.items()},
                     "sha256": p.sha(self.f.read_bytes())}

    def test_exact_format(self):
        self.assertEqual(self.spec["sha256"], p.verify_one(self.f, self.spec))
        with zipfile.ZipFile(self.f) as z:
            self.assertEqual(z.namelist()[-1], "NOTICE.txt")

    def test_bad_payload_and_extra_rejected(self):
        for n, fixture in enumerate(({**self.entries,"a/file.js":b"wrong"},
                                    {**self.entries,"private.md":b"extra"},
                                    {**self.entries,"a/FILE.js":b"case-duplicate"})):
            wrong = self.dir / f"changed-{n}.zip"
            p.archive(wrong, fixture, [2026, 12, 13, 0, 0, 0])
            with self.assertRaises(ValueError):
                p.verify_one(wrong, self.spec)

    def test_container_metadata_immutable(self):
        wrong = self.dir / "date.zip"
        p.archive(wrong, self.entries, [2026, 12, 14, 0, 0, 0])
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch: date.zip"):
            p.verify_one(wrong, self.spec)

    def test_manifest_path_traversal_rejected(self):
        for name in ("../file", "/root", "C:/root", "a//b", "a/./b", "a\\b"):
            with self.assertRaises(ValueError):
                p.below(self.dir, name)

if __name__ == "__main__":
    unittest.main()
