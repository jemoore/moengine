#!/usr/bin/env python3
"""Tests for the scripts in this directory."""

import pathlib
import tempfile
import unittest

import check_layers
import notices


class CheckLayersTest(unittest.TestCase):
    def test_allows_own_and_lower_modules(self):
        text = '#include "moengine/scene/a.h"\n#include "moengine/core/b.h"\n'
        self.assertEqual(check_layers.find_violations("scene", text), [])

    def test_rejects_higher_same_level_and_unknown_modules(self):
        text = (
            '#include "moengine/script/a.h"\n'
            "  #  include <moengine/audio/b.h>\n"
            '#include "moengine/typo/c.h"\n'
        )
        self.assertEqual(
            check_layers.find_violations("physics", text),
            ["script", "audio", "typo"],
        )


class NoticesTest(unittest.TestCase):
    ENTRY = {
        "repository": "a/b",
        "version": "1",
        "commit": "0" * 40,
        "sha256": "0" * 64,
        "license": "MIT",
        "shipped": True,
    }

    def test_accepts_good_entry(self):
        self.assertEqual(notices.find_problems({"x": self.ENTRY}), [])

    def test_rejects_copyleft_and_unpinned(self):
        bad = {**self.ENTRY, "license": "GPL-3.0", "commit": "main"}
        self.assertEqual(len(notices.find_problems({"x": bad})), 2)

    def test_checks_every_archive(self):
        entry = {
            "license": "Apache-2.0 WITH LLVM-exception",
            "archives": {"a": {"sha256": "0" * 64}, "b": {"sha256": ""}},
        }
        self.assertEqual(len(notices.find_problems({"x": entry})), 1)
        del entry["archives"]["b"]
        self.assertEqual(notices.find_problems({"x": entry}), [])

    def test_lists_only_shipped_dependencies(self):
        manifest = {
            "used": self.ENTRY,
            "testing": {**self.ENTRY, "shipped": False},
        }
        text = notices.render(manifest, {"used": "Terms\r\n", "testing": "T"})
        self.assertIn("## used 1", text)
        self.assertNotIn("testing", text)
        self.assertNotIn("\r", text)


class LicenseExcerptTest(unittest.TestCase):
    def test_reads_only_the_first_lines(self):
        with tempfile.TemporaryDirectory() as directory:
            build = pathlib.Path(directory)
            source = build / "_deps" / "no-such-library-src"
            source.mkdir(parents=True)
            (source / "a.h").write_text("one\ntwo\ncode\n", encoding="utf-8")
            entry = {"license_file": "a.h", "license_lines": 2}
            self.assertEqual(
                notices.read_license("no-such-library", entry, build),
                "one\ntwo\n",
            )


if __name__ == "__main__":
    unittest.main()
