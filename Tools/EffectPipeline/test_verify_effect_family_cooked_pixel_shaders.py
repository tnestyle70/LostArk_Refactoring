import collections
import hashlib
import json
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from Tools.EffectPipeline import build_effect_family_shader_map_index as map_index
from Tools.EffectPipeline import extract_effect_family_cooked_pixel_shaders as extractor
from Tools.EffectPipeline import verify_effect_family_cooked_pixel_shaders as verifier


# 대표 호출 위치 · attach_row_sha
# 전달받은 value 값을 json.dumps 호출에 넘겨 하위 처리를 수행한다.
def canonical_sha256(value):
    payload = json.dumps(
        value, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    return hashlib.sha256(payload.encode("utf-8")).hexdigest()


# 대표 호출 위치 · CookedReceiptVerifierTests.setUp (payload에 self.blob_payload 전달)
# payload 바이트로 SHA-256 계산을 시작한다.
def raw_sha256(payload):
    return hashlib.sha256(payload).hexdigest()


# 대표 호출 위치 · CookedReceiptVerifierTests._mutate_contract
# document['artifactSha256']에 canonical_sha256(document) 값을 기록한다.
def attach_artifact(document):
    document = dict(document)
    document.pop("artifactSha256", None)
    document["artifactSha256"] = canonical_sha256(document)
    return document


# 호출 위치 · CookedReceiptVerifierTests._write_valid_contracts
# row['rowSha256']에 canonical_sha256(row) 값을 기록한다.
def attach_row_sha(row):
    row = dict(row)
    row.pop("rowSha256", None)
    row["rowSha256"] = canonical_sha256(row)
    return row


# 대표 호출 위치 · CookedReceiptVerifierTests._write_valid_contracts (path에 self.shader_map 전달)
# 전달받은 document 값을 json.dumps 호출에 넘겨 하위 처리를 수행한다.
def write_json_lf(path, document):
    with path.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(json.dumps(
            document, indent=2, ensure_ascii=False) + "\n")


class ContractPinWriterTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. 본문에서 manifest.write_bytes 호출 경로를 검사한다.
    def test_shader_map_index_pins_raw_inputs_and_writes_lf(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            manifest = root / "source_pack_manifest.json"
            cache = root / "cache.upk"
            manifest.write_bytes(b'{"packages":[]}\n')
            cache.write_bytes(b"pinned-cache-bytes")
            parents = {
                "fx.parent": {
                    "occurrenceCount": 3,
                    "classes": collections.Counter({"artist": 3}),
                }
            }
            resolutions = {
                "fx.parent": {
                    "resolvedBy": map_index.RESOLVED_DECLARED,
                    "baseMaterialIdHex": "00" * 16,
                }
            }
            scans = {
                "00" * 16: {
                    "rawHitCount": 1,
                    "materialMapContextCount": 1,
                    "materialMapContexts": [],
                }
            }
            with (
                mock.patch.object(
                    map_index, "collect_parent_materials",
                    return_value=parents),
                mock.patch.object(
                    map_index, "load_package_index",
                    return_value={"fx": root / "fx.upk"}),
                mock.patch.object(
                    map_index, "resolve_parents",
                    return_value=(
                        resolutions,
                        {map_index.RESOLVED_DECLARED: 1})),
                mock.patch.object(
                    map_index, "scan_cache", return_value=scans),
            ):
                document = map_index.build_index(
                    manifest, cache, verbose=False)

            inputs = document["inputs"]
            self.assertEqual(
                inputs["sourcePackManifestRawSha256"],
                raw_sha256(manifest.read_bytes()))
            self.assertEqual(
                inputs["sourcePackManifestByteSize"],
                len(manifest.read_bytes()))
            self.assertEqual(
                inputs["refShaderCacheRawSha256"],
                raw_sha256(cache.read_bytes()))
            self.assertEqual(
                inputs["refShaderCacheByteSize"], len(cache.read_bytes()))

            output = root / "map.json"
            map_index.write_index(output, document)
            self.assertNotIn(b"\r\n", output.read_bytes())

    # unittest가 이 테스트 메서드를 실행한다. inputs['refShaderCacheByteSize']의 기댓값은 5이다.
    def test_cooked_receipt_pins_shader_map_and_cache_and_writes_lf(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            cache = root / "cache.upk"
            cache.write_bytes(b"cache")
            rows = [{
                "parentMaterialPath": "fx.parent",
                "occurrenceCount": 1,
                "status": "BLOCKED",
                "blocker": "missing permutation",
            }]
            document = extractor.build_receipt(
                rows,
                {"artifactSha256": "a" * 64},
                {"rawSha256": "b" * 64, "byteSize": 123},
                cache,
                {"rawSha256": raw_sha256(b"cache"), "byteSize": 5},
            )
            inputs = document["inputs"]
            self.assertEqual(inputs["shaderMapArtifactSha256"], "a" * 64)
            self.assertEqual(inputs["shaderMapRawSha256"], "b" * 64)
            self.assertEqual(
                inputs["refShaderCacheRawSha256"], raw_sha256(b"cache"))
            self.assertEqual(inputs["refShaderCacheByteSize"], 5)

            output = root / "receipt.json"
            extractor.write_receipt(output, document)
            self.assertNotIn(b"\r\n", output.read_bytes())


class CookedReceiptVerifierTests(unittest.TestCase):
    # unittest가 각 테스트 직전에 실행한다. 여기서 tempfile.TemporaryDirectory도 호출한다.
    # self.manifest 경로에 바이트를 기록한다.
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        self.manifest = self.root / "source_pack_manifest.json"
        self.cache = self.root / "cache.upk"
        self.shader_map = self.root / "shader-map.json"
        self.receipt = self.root / "cooked.json"
        self.blobs = self.root / "blobs"
        self.blobs.mkdir()
        self.manifest.write_bytes(b'{"packages":[]}\n')
        self.cache.write_bytes(b"cache-payload")
        self.blob_payload = b"DXBC\x00\x01\x02\x03"
        self.blob_sha = raw_sha256(self.blob_payload)
        (self.blobs / f"{self.blob_sha}.dxbc").write_bytes(
            self.blob_payload)
        self._write_valid_contracts()

    # unittest가 각 테스트 종료 후에 실행한다. 여기서 self.temporary.cleanup도 호출한다.
    def tearDown(self):
        self.temporary.cleanup()

    # 대표 호출 위치 · CookedReceiptVerifierTests.setUp
    # self.manifest 경로에서 바이트를 읽어 입력으로 사용한다.
    def _write_valid_contracts(self):
        rows = []
        for parent, occurrence, base_id in (
            ("fx.extracted", 2, "00" * 16),
            ("fx.blocked", 3, "11" * 16),
        ):
            rows.append(attach_row_sha({
                "familyId": "family-" + parent,
                "parentMaterialPath": parent,
                "occurrenceCount": occurrence,
                "classes": {"artist": occurrence},
                "resolution": {
                    "resolvedBy": "DECLARED_PACKAGE_EXPORT",
                    "baseMaterialIdHex": base_id,
                },
                "cookedEvidence": "COOKED_MATERIAL_MAPS_PRESENT",
                "cacheScan": {
                    "rawHitCount": 1,
                    "materialMapContextCount": 1,
                    "materialMapContexts": [],
                },
            }))
        shader_map = attach_artifact({
            "schema": "lostark.effect-family-shader-map-index",
            "formatVersion": 1,
            "identity": {"admits": "NOTHING"},
            "inputs": {
                "sourcePackManifest": str(self.manifest),
                "sourcePackManifestRawSha256":
                    raw_sha256(self.manifest.read_bytes()),
                "sourcePackManifestByteSize":
                    len(self.manifest.read_bytes()),
                "refShaderCacheFileName": self.cache.name,
                "refShaderCacheRawSha256":
                    raw_sha256(self.cache.read_bytes()),
                "refShaderCacheByteSize": len(self.cache.read_bytes()),
            },
            "summary": {
                "parentMaterialCount": 2,
                "occurrenceCount": 5,
                "resolutionCounts": {"DECLARED_PACKAGE_EXPORT": 2},
                "distinctBaseMaterialIdCount": 2,
                "cookedEvidenceCounts": {
                    "COOKED_MATERIAL_MAPS_PRESENT": 2,
                },
                "materialMapContextCount": 2,
            },
            "families": rows,
        })
        write_json_lf(self.shader_map, shader_map)
        map_raw = self.shader_map.read_bytes()
        receipt = attach_artifact({
            "schema": "lostark.effect-family-cooked-pixel-shaders",
            "formatVersion": 1,
            "identity": {"admits": "COOKED_PROGRAM_ONLY"},
            "inputs": {
                "shaderMapIndex": str(self.shader_map),
                "shaderMapArtifactSha256": shader_map["artifactSha256"],
                "shaderMapRawSha256": raw_sha256(map_raw),
                "refShaderCacheFileName": self.cache.name,
                "refShaderCacheRawSha256":
                    raw_sha256(self.cache.read_bytes()),
                "refShaderCacheByteSize": len(self.cache.read_bytes()),
                "blobDirectory": str(self.blobs),
            },
            "summary": {
                "familyCount": 2,
                "extractedCount": 1,
                "blockedCount": 1,
                "extractedOccurrenceCount": 2,
                "blockerCounts": {"no permutation": 1},
            },
            "families": [{
                "parentMaterialPath": "fx.extracted",
                "occurrenceCount": 2,
                "status": "EXTRACTED",
                "dxbcSha256": self.blob_sha,
                "dxbcByteSize": len(self.blob_payload),
            }, {
                "parentMaterialPath": "fx.blocked",
                "occurrenceCount": 3,
                "status": "BLOCKED",
                "blocker": "no permutation: exact static set absent",
            }],
        })
        write_json_lf(self.receipt, receipt)

    # 대표 호출 위치 · CookedReceiptVerifierTests.test_valid_chain_passes
    # 이 단계에서 verifier.verify에 전달하고 그 결과를 반환한다.
    def _verify(self):
        return verifier.verify(
            self.receipt, self.shader_map, self.manifest, self.cache,
            self.blobs)

    # 대표 호출 위치 · CookedReceiptVerifierTests.test_schema_artifact_and_summary_drift_fail_closed (path에 self.receipt 전달)
    # path 경로에서 텍스트를 읽어 입력으로 사용한다.
    def _mutate_contract(self, path, mutation):
        document = json.loads(path.read_text(encoding="utf-8"))
        mutation(document)
        write_json_lf(path, attach_artifact(document))

    # unittest가 이 테스트 메서드를 실행한다.
    def test_valid_chain_passes(self):
        self.assertEqual(self._verify(), {
            "familyCount": 2,
            "extractedCount": 1,
            "blockedCount": 1,
        })

    # unittest가 이 테스트 메서드를 실행한다. verifier.VerificationError 예외를 기대하는 경로를 확인한다.
    def test_schema_artifact_and_summary_drift_fail_closed(self):
        mutations = (
            lambda document: document.__setitem__("schema", "wrong"),
            lambda document: document["summary"].__setitem__(
                "extractedCount", 2),
        )
        for mutation in mutations:
            with self.subTest(mutation=mutation):
                self._write_valid_contracts()
                self._mutate_contract(self.receipt, mutation)
                with self.assertRaises(verifier.VerificationError):
                    self._verify()
        self._write_valid_contracts()
        document = json.loads(self.receipt.read_text(encoding="utf-8"))
        document["artifactSha256"] = "f" * 64
        write_json_lf(self.receipt, document)
        with self.assertRaises(verifier.VerificationError):
            self._verify()

    # unittest가 이 테스트 메서드를 실행한다. verifier.VerificationError 예외를 기대하는 경로를 확인한다.
    def test_blob_raw_sha_and_byte_size_drift_fail_closed(self):
        blob_path = self.blobs / f"{self.blob_sha}.dxbc"
        blob_path.write_bytes(self.blob_payload + b"drift")
        with self.assertRaises(verifier.VerificationError):
            self._verify()

    # unittest가 이 테스트 메서드를 실행한다. verifier.VerificationError 예외를 기대하는 경로를 확인한다.
    def test_duplicate_parent_and_blocked_contradiction_fail_closed(self):
        mutations = (
            lambda document: document["families"][1].__setitem__(
                "parentMaterialPath", "fx.extracted"),
            lambda document: document["families"][1].__setitem__(
                "dxbcSha256", "0" * 64),
        )
        for mutation in mutations:
            with self.subTest(mutation=mutation):
                self._write_valid_contracts()
                self._mutate_contract(self.receipt, mutation)
                with self.assertRaises(verifier.VerificationError):
                    self._verify()

    # unittest가 이 테스트 메서드를 실행한다. verifier.VerificationError 예외를 기대하는 경로를 확인한다.
    def test_current_upstream_raw_drift_fails_closed(self):
        drifts = ("manifest", "cache", "shader-map")
        for drift in drifts:
            with self.subTest(drift=drift):
                self._write_valid_contracts()
                if drift == "manifest":
                    self.manifest.write_bytes(
                        self.manifest.read_bytes() + b" ")
                elif drift == "cache":
                    self.cache.write_bytes(self.cache.read_bytes() + b" ")
                else:
                    self.shader_map.write_bytes(
                        self.shader_map.read_bytes() + b" ")
                with self.assertRaises(verifier.VerificationError):
                    self._verify()


if __name__ == "__main__":
    unittest.main()
