"""LADOC001의 고정 바이트와 원본이 바뀔 때의 게시 동작을 검증한다."""

from hashlib import sha256
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

if __package__:
    from . import build_runtime_documents as builder
else:
    import build_runtime_documents as builder


def u32(value):
    return struct.pack("<I", value)


def document(source, kind, strings, tree):
    # 구현의 상수나 Encoder를 공유하지 않고 공개된 바이트 순서와 대조한다.
    prefix = struct.pack("<8sII32s", b"LADOC001", kind, len(source), sha256(source).digest())
    payload = u32(len(strings)) + b"".join(u32(len(s)) + s for s in strings) + tree
    return prefix + sha256(prefix + payload).digest() + payload


class DocumentTests(unittest.TestCase):
    def test_layer_tokens_and_interned_strings(self):
        source = '{"키":[null,false,true,-0,1.0,1e2,"키"]}'.encode()
        tree = (b"\x07" + u32(1) + u32(0) + b"\x06" + u32(7) + b"\x00\x01\x02"
                + struct.pack("<BdBdBd", 3, -0.0, 4, 1.0, 4, 100.0) + b"\x05" + u32(0))
        self.assertEqual(document(source, 3, ["키".encode()], tree), builder.encode(source, "layer"))

    def test_map_rows_missing_and_empty_are_distinct(self):
        source = b'{"materials":[{"m":1}],"areaId":"A","placementLighting":[]}'
        tree = (b"\x07" + u32(1) + u32(0) + b"\x05" + u32(1)
                + u32(1) + b"\x07" + u32(1) + u32(2) + struct.pack("<Bd", 3, 1.0)
                + u32(0xFFFFFFFF) + u32(0))
        self.assertEqual(document(source, 1, [b"areaId", b"A", b"m"], tree), builder.encode(source, "map"))

    def test_invalid_documents(self):
        cases = [b'[]', b'{"k":{"a":1,"\\u0061":2}}', b'{"s":"\xff"}', b'{"s":"\\ud800"}',
                 b"\xef\xbb\xbf{}", b"{}x", b'{"m":-Infinity}', b'{"m":NaN}', b'{"m":1e999}',
                 b'{"m":1e-999}', b'{"m":' + b'9' * 420 + b'}']
        for source in cases:
            with self.subTest(source=source), self.assertRaises(ValueError):
                builder.encode(source, "layer")
        builder.encode(b'{"m":-0.0e-999}', "layer")
        for name in ("materials", "placementWind", "placementLighting"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                builder.encode(json.dumps({name: None}).encode(), "map")
            with self.subTest(name=name), self.assertRaises(ValueError):
                builder.encode(json.dumps({name: [None]}).encode(), "map")
        with self.assertRaises(ValueError):
            builder.encode(json.dumps({"materials": [{}] * 32769}).encode(), "map")

    def test_engine_limits(self):
        builder.encode(b'{"x":' + b"[" * 63 + b"0" + b"]" * 63 + b"}", "layer")
        with self.assertRaises(ValueError):
            builder.encode(b'{"x":' + b"[" * 64 + b"0" + b"]" * 64 + b"}", "layer")
        with patch.dict(builder.LIMITS, {"map": (1, 32, 2)}):
            builder.encode(b'{"materials":[]}', "map")
            with self.assertRaises(ValueError):
                builder.encode(b'{"materials":[{}]}', "map")
            with self.assertRaises(ValueError):
                builder.encode(b'{}' + b' ' * 31, "map")
        with patch.object(builder, "MAX_BINARY", 100), self.assertRaises(ValueError):
            builder.encode(b"{}", "map")


class PublicationTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.source = self.root / "input.json"
        self.source.write_bytes(b'{"x":1}')
        self.target = self.root / "input.json.lbin"

    def test_check_and_incremental_rebuild(self):
        self.assertEqual("validated", builder.publish(self.source, "layer", mode="validate"))
        self.assertFalse(self.target.exists())
        with self.assertRaises(ValueError):
            builder.publish(self.source, "layer", mode="check")
        self.assertEqual("published", builder.publish(self.source, "layer"))
        current = self.target.read_bytes()
        self.assertEqual("current", builder.publish(self.source, "layer"))
        self.assertEqual("checked", builder.publish(self.source, "layer", mode="check"))
        self.target.write_bytes(current[:-1])
        with self.assertRaises(ValueError):
            builder.publish(self.source, "layer", mode="check")
        self.assertEqual("published", builder.publish(self.source, "layer"))
        self.assertEqual(current, self.target.read_bytes())
        self.source.write_bytes(b'{"x":2}')
        with self.assertRaises(ValueError):
            builder.publish(self.source, "layer", mode="check")
        self.assertEqual("published", builder.publish(self.source, "layer"))
        self.assertNotEqual(current, self.target.read_bytes())

    def test_failed_publication_preserves_cache(self):
        self.target.write_bytes(b"previous")
        with patch.object(builder, "read_source", side_effect=[b"{}", b'{"edit":1}']):
            with self.assertRaisesRegex(ValueError, "source changed"):
                builder.publish(self.source, "map", force=True)
        with patch.object(builder.os, "replace", side_effect=PermissionError):
            with self.assertRaises(PermissionError):
                builder.publish(self.source, "map")
        self.assertEqual(b"previous", self.target.read_bytes())
        self.assertEqual({self.source, self.target}, set(self.root.iterdir()))

    def test_batch_resolves_registered_documents_only(self):
        authored = self.root / "Data/Effects/Authored"
        authored.mkdir(parents=True)
        catalog = authored.parent / "EffectCatalog.json"
        (authored.parent / "EffectAuthoringPaths.json").write_bytes(
            b'{"schema":"lostark.effect-authoring-paths","formatVersion":1,"paths":{"effect.old":"effect.new"}}')
        effect = authored / "effect.new.effect.json"
        effect.write_bytes(b"{}")
        (authored / "effect.unregistered.effect.json").write_bytes(b"invalid")
        materials = self.root / "Client/Bin/DataFiles/Map/A.mapmaterials.json"
        materials.parent.mkdir(parents=True)
        materials.write_bytes(b'{"materials":[]}')
        water = materials.with_name("A.mapwater.json")
        water.write_bytes(b'{"water":[]}')
        command = [sys.executable, "-I", "-B", builder.__file__, "--batch", "map",
                   "--root", str(self.root), "--workers", "2"]
        for args, result in (([], "published"), (["--check"], "checked")):
            run = subprocess.run(command + args, capture_output=True, text=True, timeout=30)
            self.assertEqual(0, run.returncode, run.stderr)
            self.assertEqual({result: 2}, json.loads(run.stdout))
        self.assertEqual({Path(str(path) + ".lbin") for path in (materials, water)}, set(self.root.rglob("*.lbin")))

        if __package__:
            from . import effect_binary as fx
        else:
            import effect_binary as fx
        row = dict(effectAssetId="effect.old", payloadKind=fx.KIND,
                   authoringPath="Effects/Authored/effect.old.effect.json")
        data = dict(schema="lostark.effect-catalog", formatVersion=1, effects=[row])
        catalog.write_text(json.dumps(data), encoding="utf8")

        def compile_sample(jobs, scratch, workers, root):
            schema = bytes.fromhex(fx.SCHEMA.read_text("utf-8").splitlines()[0].split()[-1])
            for entry, target in jobs:
                header = b"LAEFF001" + u32(1) + u32(1) + entry.digest + schema
                target.write_bytes(header + sha256(header + b"x").digest() + b"x")

        with patch.object(fx, "compile_jobs", compile_sample):
            self.assertEqual(["published"] * 2, fx.publish_effects(self.root, "build", 1))
            self.assertEqual(["checked"] * 2, fx.publish_effects(self.root, "check", 1))
            index = Path(str(catalog) + ".lbin")
            binary = Path(str(effect) + ".lbin")
            self.assertEqual(b"LAIDX001" + u32(1), index.read_bytes()[:12])
            self.assertIn(effect.name.encode(), index.read_bytes())
            self.assertEqual(4, len(list(self.root.rglob("*.lbin"))))
            original = binary.read_bytes()
            old_index = index.read_bytes()
            binary.write_bytes(original[:-1])
            with self.assertRaises(ValueError):
                fx.publish_effects(self.root, "check", 1)
            binary.write_bytes(original)
            effect.write_bytes(b'{"edited":true}')
            with self.assertRaises(ValueError):
                fx.publish_effects(self.root, "check", 1)
            replace = fx.os.replace

            def fail_index(stage, dest):
                if dest == index:
                    raise OSError("promotion failure")
                replace(stage, dest)

            with patch.object(fx.os, "replace", fail_index), self.assertRaises(OSError):
                fx.publish_effects(self.root, "build", 1)
            self.assertEqual(original, binary.read_bytes())
            self.assertEqual(old_index, index.read_bytes())
            with patch.object(fx, "compile_jobs", side_effect=ValueError("invalid document")), self.assertRaises(ValueError):
                fx.publish_effects(self.root, "build", 1)
            self.assertEqual(original, binary.read_bytes())
            self.assertEqual(old_index, index.read_bytes())
        data["effects"].append(row)
        catalog.write_text(json.dumps(data), encoding="utf8")
        with self.assertRaises(ValueError):
            fx.read_catalog(self.root)
        row["authoringPath"] = "Effects/Authored/../other.effect.json"
        catalog.write_text(json.dumps(data), encoding="utf8")
        with self.assertRaises(ValueError):
            fx.read_catalog(self.root)


if __name__ == "__main__":
    unittest.main()
