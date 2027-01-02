#!/usr/bin/env python3
"""Tests for the scripts in this directory."""

import pathlib
import tempfile
import types
import unittest

import check_layers
import notices
import soak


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

    def test_shows_credits(self):
        manifest = {"used": {**self.ENTRY, "credit": "Thanks to them."}}
        text = notices.render(manifest, {"used": "Terms"})
        self.assertIn("Thanks to them.\n\n```text\nTerms", text)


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
            entry["license_first_line"] = 2
            self.assertEqual(
                notices.read_license("no-such-library", entry, build),
                "two\ncode\n",
            )


class LuaUseTest(unittest.TestCase):
    def test_allows_lua_only_in_a_few_files(self):
        for include in ("<lua.h>", "<lauxlib.h>", '"lua_stack.h"'):
            text = f'extern "C" {{\n#include {include}\n}}\n'
            for path, wrong in {
                "engine/script/src/sandbox.cc": False,
                "engine/script/src/math_functions.cc": True,
                "engine/runtime/src/engine.cc": True,
            }.items():
                self.assertEqual(
                    check_layers.uses_lua_wrongly(path, text), wrong
                )
        self.assertFalse(
            check_layers.uses_lua_wrongly("a.cc", "#include <evaluator.h>\n")
        )


class SoakTest(unittest.TestCase):
    def test_ignores_the_start_and_small_changes(self):
        samples = [10.0] * 5 + [100.0, 104.0] * 10
        self.assertIsNone(soak.growth_problem(samples))

    def test_notices_growth(self):
        samples = [100.0 + i for i in range(60)]
        self.assertIn("grew", soak.growth_problem(samples))

    def test_reads_memory(self):
        self.assertEqual(
            soak.footprint_mb("a [1]: 64-bit    Footprint: 2 GB (16384"), 2048
        )
        self.assertEqual(soak.footprint_mb("Footprint: 512 KB"), 0.5)
        self.assertEqual(
            soak.status_mb("Name: a\nVmRSS:\t 2048 kB\nVmSwap:\t 1024 kB\n"), 3
        )

    def test_reports_progress(self):
        editor = types.SimpleNamespace(name="editor", samples=[300.0, 320.4])
        game = types.SimpleNamespace(name="game", samples=[])
        self.assertEqual(
            soak.progress(2.01, 180, [editor, game]),
            "2 minutes, 180 rounds, editor 320 MB",
        )
        self.assertEqual(soak.progress(1, 90, [game]), "1 minutes, 90 rounds")

    def test_needs_enough_samples(self):
        self.assertIn("too few", soak.growth_problem([1.0] * 14))


if __name__ == "__main__":
    unittest.main()
