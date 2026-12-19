import json
import tempfile
import unittest
from pathlib import Path

try:
    from Tools.EffectPipeline.effect_authoring_paths import effect_id_from_path, glob_effect_paths, resolve_effect_path
except ModuleNotFoundError:
    from effect_authoring_paths import effect_id_from_path, glob_effect_paths, resolve_effect_path


class EffectAuthoringPathsTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.effects = Path(temporary.name) / "Data/Effects"
        self.authored = self.effects / "Authored"
        self.sequences = self.effects / "Sequences"
        self.authored.mkdir(parents=True)
        self.sequences.mkdir()
        self.asset = "effect.warlord.skill.17250.clip2.full.restore"
        self.stem = "effect.warlord.guardian_oath.second_clip"
        self.index = self.effects / "EffectAuthoringPaths.json"
        self.write_index({self.asset: self.stem})

    def write_index(self, paths):
        self.index.write_text(json.dumps({"schema": "lostark.effect-authoring-paths",
                                         "formatVersion": 1, "paths": paths}), encoding="utf-8")

    def test_new_save_reopen_and_legacy_scan_keep_id(self):
        for directory, suffix in ((self.authored, ".effect.json"), (self.sequences, ".effectsequence.json")):
            old = directory / (self.asset + suffix)
            physical = directory / (self.stem + suffix)
            resolve_effect_path(old).write_text(self.asset, encoding="utf-8")
            self.assertFalse(old.exists())
            self.assertEqual(physical, resolve_effect_path(old))
            self.assertEqual(self.asset, resolve_effect_path(physical).read_text(encoding="utf-8"))
            self.assertEqual(self.asset, effect_id_from_path(physical))
            self.assertEqual([physical], list(glob_effect_paths(directory, "effect.warlord.skill.*" + suffix)))

    def test_old_save_and_duplicate_claim(self):
        old = self.authored / (self.asset + ".effect.json")
        physical = self.authored / (self.stem + ".effect.json")
        old.write_bytes(b"old")
        self.assertEqual(old, resolve_effect_path(physical))
        physical.write_bytes(b"new")
        for request in (old, physical):
            with self.assertRaisesRegex(ValueError, "Two Effect files"):
                resolve_effect_path(request)
        with self.assertRaisesRegex(ValueError, "Two Effect files"):
            list(glob_effect_paths(self.authored, "effect.warlord.*.effect.json"))
        self.assertEqual(b"old", old.read_bytes())
        self.assertEqual(b"new", physical.read_bytes())

    def test_old_root_and_invalid_index(self):
        old = self.authored / (self.asset + ".effect.json")
        self.index.unlink()
        self.assertEqual(old, resolve_effect_path(old))
        for invalid in ({self.asset: "../escape"}, {self.asset: self.asset},
                        {self.asset: self.stem, "effect.other": self.stem}):
            self.write_index(invalid)
            with self.assertRaises(ValueError):
                resolve_effect_path(old)


if __name__ == "__main__":
    unittest.main()
