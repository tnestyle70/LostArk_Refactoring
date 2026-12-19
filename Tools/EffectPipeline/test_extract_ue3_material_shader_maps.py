#!/usr/bin/env python3
"""Focused tests for the class-neutral UE3 material-map extractor."""

from __future__ import annotations

import copy
import struct
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent))
import extract_ue3_material_shader_maps as subject


# 대표 호출 위치 · SourceEmitterVertexFactoryPassTests.target
# 반환 사전에는 schema, formatVersion, identity 항목이 들어간다.
def minimal_manifest() -> dict:
    target = {
        "targetId": "fixture",
        "familyId": "fixture.family",
        "rendererType": "SpriteParticle",
        "occurrenceIds": ["fixture.occurrence"],
        "sourcePackageFileName": "fixture.upk",
        "sourceMaterialPath": "fixture.source",
        "parentMaterialPath": "fixture.parent",
        "micObjectPath": "fixture.mic",
        "baseMaterialIdHex": "00112233445566778899aabbccddeeff",
        "staticParameterPolicy": subject.POLICY_REQUIRE_NATIVE,
        "expectedStatus": subject.STATUS_EXACT,
    }
    return {
        "schema": subject.TARGET_SCHEMA,
        "formatVersion": subject.TARGET_FORMAT_VERSION,
        "identity": {"fixture": True, "effectAssetId": "fixture.effect"},
        "inputs": {
            "authoredEffectDocument": {
                "repoRelativePath": "Data/Effects/Authored/fixture.effect.json",
                "schema": "lostark.effect-authoring",
                "version": 13,
                "effectAssetId": "fixture.effect",
            },
            "officialRefShaderCache": {},
            "sourcePackages": [
                {
                    "fileName": "fixture.upk",
                    "rawSha256": "0" * 64,
                }
            ],
        },
        "vertexFactoryPolicies": {
            "SpriteParticle": {
                "family": "PARTICLE_SPRITE",
                "excludeNameContains": ["beamtrail"],
                "passPixelShaderType": "basepass",
                "actualVfPassAdmission": False,
            }
        },
        "nativeShaderObjectBindingPolicy": {
            "candidateAdmission": "EXACTLY_ONE_STRUCTURAL_CLOSURE",
            "actualVfPassAdmission": False,
            "runtimeAdmission": False,
        },
        "targets": [target],
        "summary": {
            "targetCount": 1,
            "occurrenceCount": 1,
            "expectedExactCount": 1,
            "expectedBlockedCount": 0,
            "expectedExactDxbcCount": 1,
            "expectedExactNativeBindingCount": 1,
            "expectedSourceEmitterVertexFactoryPassCount": 0,
        },
    }


# 대표 호출 위치 · SourceEmitterVertexFactoryPassTests.target
# 반환 사전에는 occurrenceId, requiredModule, dynamicModule 항목이 들어간다.
def source_vf_pass_contract() -> dict:
    return {
        "occurrenceId": "fixture.occurrence",
        "requiredModule": {
            "boffsetcenter": True,
            "screenalignment": "psa_rectangle",
        },
        "dynamicModule": {
            "className": "particlemoduleparameterdynamic",
            "updateflags": 15,
        },
        "vertexFactoryType": "fparticleoffsetcenterdynamicparametervertexfactory",
        "densityPolicy": subject.DENSITY_NO_DENSITY_AUTHORING_BOUNDED,
        "vertexShaderType": "nodensityvs",
        "vertexShaderIdHex": "2" * 32,
        "expectedDxbc": {"byteSize": 6500, "sha256": "d" * 64},
        "expectedConstantBufferFloat4Counts": {"0": 27, "1": 5},
    }


# 대표 호출 위치 · SourceEmitterVertexFactoryPassTests.test_required_module_mutation_fails_closed
# 반환 사전에는 elements 항목이 들어간다.
def source_authored_document() -> dict:
    return {
        "elements": [
            {
                "id": "fixture.occurrence",
                "kind": "particle",
                "material": {"sourceMaterialPath": "fixture.source"},
                "sourceRecipe": {
                    "enabled": True,
                    "rendererShape": "sprite",
                    "modules": [
                        {
                            "stableId": "required",
                            "className": "particlemodulerequired",
                            "literals": [
                                {
                                    "propertyPath": "boffsetcenter",
                                    "kind": "boolean",
                                    "value": True,
                                },
                                {
                                    "propertyPath": "screenalignment",
                                    "kind": "string",
                                    "value": "psa_rectangle",
                                },
                            ],
                        },
                        {
                            "stableId": "dynamic",
                            "className": "particlemoduleparameterdynamic",
                            "literals": [
                                {
                                    "propertyPath": "updateflags",
                                    "kind": "number",
                                    "value": 15,
                                }
                            ],
                        },
                    ],
                },
            }
        ]
    }


# 대표 호출 위치 · SourceEmitterVertexFactoryPassTests.test_required_module_mutation_fails_closed
# 반환 사전에는 vertexFactories 항목이 들어간다.
def source_material_map() -> dict:
    return {
        "vertexFactories": [
            {
                "vertexFactoryType": (
                    "fparticleoffsetcenterdynamicparametervertexfactory"
                ),
                "shaderReferences": [
                    {"shaderType": "basepass", "shaderIdHex": "3" * 32},
                    {"shaderType": "nodensityvs", "shaderIdHex": "2" * 32},
                ],
            },
            {
                "vertexFactoryType": "fparticledynamicparametervertexfactory",
                "shaderReferences": [
                    {"shaderType": "basepass", "shaderIdHex": "3" * 32},
                    {"shaderType": "nodensityvs", "shaderIdHex": "5" * 32},
                ],
            },
        ]
    }


# 대표 호출 위치 · valid_binding_triple
# 이진 형식 '<IHHH'에 맞춰 필드를 바이트로 기록한다.
def wire_row(key: int, base: int, size: int, buffer_or_sampler: int) -> bytes:
    return struct.pack("<IHHH", key, base, size, buffer_or_sampler)


# 대표 호출 위치 · valid_binding_triple
# 이진 형식 '<I'에 맞춰 필드를 바이트로 기록한다.
def wire_array(rows: list[bytes]) -> bytes:
    return struct.pack("<I", len(rows)) + b"".join(rows)


# 대표 호출 위치 · NativeShaderObjectBindingTests.test_zero_structural_candidate_fails_closed
# b''를 구분자로 사용해 원소를 문자열로 합친다.
def valid_binding_triple(*, vector_keys: tuple[int, int] = (0, 1)) -> bytes:
    return b"".join(
        (
            wire_array([wire_row(0, 48, 16, 0)]),
            wire_array(
                [
                    wire_row(vector_keys[0], 16, 16, 0),
                    wire_row(vector_keys[1], 32, 16, 0),
                ]
            ),
            wire_array([wire_row(0, 0, 1, 0)]),
        )
    )


# 대표 호출 위치 · TexturelessNativeBindingTests.closure
# 반환 사전에는 declaredTextureRegisters, declaredSamplerRegisters, observedSamplePairCounts 항목이 들어간다.
def binding_closure(
    *,
    observed: dict[str, int] | None = None,
    textures: list[int] | None = None,
    samplers: list[int] | None = None,
) -> dict:
    return {
        "declaredConstantBuffer0Float4Count": 4,
        "declaredTextureRegisters": [0] if textures is None else textures,
        "declaredSamplerRegisters": [0] if samplers is None else samplers,
        "observedSamplePairCounts": {"t0/s0": 1} if observed is None else observed,
    }


UNIFORM_COUNTS = {
    "pixelScalarExpressions": 4,
    "pixelVectorExpressions": 2,
    "pixelTexture2DExpressions": 1,
}


class BytesRangeReader:
    # BytesRangeReader 인스턴스 생성 시 Python이 호출한다. 전달받은 payload 값을 이후 메서드에서 사용할 인스턴스에 보관한다.
    def __init__(self, payload: bytes) -> None:
        self.payload = payload
        self.logical_size = len(payload)

    # 입력 검사에서 len(result) != size 조건이 성립하면 ValueError 예외를 발생시킨다.
    # 정적 호출 미확정 · 조사한 Python 본문에서 이 정의로 해소되는 호출 식이나 함수 참조를 확인하지 못했다.
    def read_logical_range(self, offset: int, size: int) -> bytes:
        result = self.payload[offset : offset + size]
        if len(result) != size:
            raise ValueError("fixture range is truncated")
        return result


# 대표 호출 위치 · NativeShaderObjectBindingTests.test_shader_object_zero_table_member_fails_closed
# 이진 형식 '<II'에 맞춰 필드를 바이트로 기록한다.
def shader_object_table(
    rows: list[tuple[int, bytes, bytes]],
    *,
    platform: int = 4,
) -> tuple[dict, dict]:
    payload = bytearray(struct.pack("<II", platform, len(rows)))
    for type_index, shader_id, body in rows:
        start = len(payload)
        end = start + 48 + len(body)
        payload.extend(struct.pack("<ii", type_index, 0))
        payload.extend(shader_id)
        payload.extend(bytes.fromhex("22" * 20))
        payload.extend(struct.pack("<I", end))
        payload.extend(body)
    payload.extend(struct.pack("<I", 1))
    package = {
        "reader": BytesRangeReader(bytes(payload)),
        "names": ["basepass", "other"],
    }
    layout = {
        "shaderCodeSectionEndLogicalOffset": 0,
        "platform": platform,
        "shaderObjectCount": len(rows),
    }
    return package, layout


class TargetManifestTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. rows[0]['targetId']의 기댓값은 'fixture'이다.
    def test_accepts_class_neutral_single_target(self) -> None:
        rows = subject.validate_target_manifest(minimal_manifest())
        self.assertEqual(rows[0]["targetId"], "fixture")

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_rejects_duplicate_occurrence_assignment(self) -> None:
        document = minimal_manifest()
        duplicate = copy.deepcopy(document["targets"][0])
        duplicate["targetId"] = "fixture-two"
        document["targets"].append(duplicate)
        document["summary"]["targetCount"] = 2
        document["summary"]["expectedExactCount"] = 2
        with self.assertRaisesRegex(ValueError, "multiple targets"):
            subject.validate_target_manifest(document)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 target.update 호출 경로를 검사한다.
    def test_accepts_direct_material_without_synthetic_parent(self) -> None:
        document = minimal_manifest()
        target = document["targets"][0]
        target.update(
            {
                "sourceObjectKind": subject.SOURCE_KIND_DIRECT_MATERIAL,
                "sourceObjectPath": "fx_m.fx_direct",
                "sourceClassName": "material",
                "parentMaterialPath": None,
                "staticParameterPolicy": subject.POLICY_DIRECT_MATERIAL,
                "expectedBaseMaterialIdOffsetInNativeTail": 16,
                "expectedDefaultStaticParameterSetRawSha256": "1" * 64,
                "expectedEngineEqualityStaticParameterSetSha256": "2" * 64,
            }
        )
        rows = subject.validate_target_manifest(document)
        self.assertEqual(
            rows[0]["sourceObjectKind"], subject.SOURCE_KIND_DIRECT_MATERIAL
        )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_direct_material_rejects_synthetic_parent(self) -> None:
        document = minimal_manifest()
        target = document["targets"][0]
        target.update(
            {
                "sourceObjectKind": subject.SOURCE_KIND_DIRECT_MATERIAL,
                "sourceObjectPath": "fx_m.fx_direct",
                "sourceClassName": "material",
                "staticParameterPolicy": subject.POLICY_DIRECT_MATERIAL,
                "expectedBaseMaterialIdOffsetInNativeTail": 16,
                "expectedDefaultStaticParameterSetRawSha256": "1" * 64,
                "expectedEngineEqualityStaticParameterSetSha256": "2" * 64,
            }
        )
        with self.assertRaisesRegex(ValueError, "cannot declare a parent"):
            subject.validate_target_manifest(document)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.validate_target_manifest 호출 경로를 검사한다.
    def test_accepts_one_source_emitter_vf_pass_contract(self) -> None:
        document = minimal_manifest()
        document["targets"][0][subject.SOURCE_EMITTER_VF_PASS_FIELD] = (
            source_vf_pass_contract()
        )
        document["summary"]["expectedSourceEmitterVertexFactoryPassCount"] = 1
        rows = subject.validate_target_manifest(document)
        self.assertEqual(
            rows[0][subject.SOURCE_EMITTER_VF_PASS_FIELD]["densityPolicy"],
            subject.DENSITY_NO_DENSITY_AUTHORING_BOUNDED,
        )


class SourceEmitterVertexFactoryPassTests(unittest.TestCase):
    # 대표 호출 위치 · SourceEmitterVertexFactoryPassTests.test_required_module_mutation_fails_closed
    # 최소 매니페스트의 첫 대상에 원본 방출기의 정점 팩토리·패스 정보를 붙여 셰이더 추출 검사 입력을 만든다.
    def target(self) -> dict:
        target = minimal_manifest()["targets"][0]
        target[subject.SOURCE_EMITTER_VF_PASS_FIELD] = source_vf_pass_contract()
        return target

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.select_source_emitter_vertex_factory_pass 호출 경로를 검사한다.
    def test_required_offset_center_and_dynamic_module_select_exact_vf(self) -> None:
        result = subject.select_source_emitter_vertex_factory_pass(
            source_authored_document(),
            self.target(),
            source_material_map(),
        )
        self.assertEqual(
            result["sourceEmitterVertexFactorySelection"]["vertexFactoryType"],
            "fparticleoffsetcenterdynamicparametervertexfactory",
        )
        self.assertEqual(
            result["selectedVertexShaderReference"]["shaderIdHex"],
            "2" * 32,
        )
        self.assertEqual(
            result["sourceEmitterVertexFactorySelection"][
                "rejectedCompetingVertexFactoryTypes"
            ],
            ["fparticledynamicparametervertexfactory"],
        )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_required_module_mutation_fails_closed(self) -> None:
        document = source_authored_document()
        required = document["elements"][0]["sourceRecipe"]["modules"][0]
        required["literals"][0]["value"] = False
        with self.assertRaisesRegex(ValueError, "Required module literal changed"):
            subject.select_source_emitter_vertex_factory_pass(
                document,
                self.target(),
                source_material_map(),
            )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_dynamic_updateflags_mutation_fails_closed(self) -> None:
        document = source_authored_document()
        dynamic = document["elements"][0]["sourceRecipe"]["modules"][1]
        dynamic["literals"][0]["value"] = 7
        with self.assertRaisesRegex(ValueError, "updateflags changed"):
            subject.select_source_emitter_vertex_factory_pass(
                document,
                self.target(),
                source_material_map(),
            )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_regular_dynamic_vf_cannot_replace_offset_center_vf(self) -> None:
        material_map = source_material_map()
        material_map["vertexFactories"] = material_map["vertexFactories"][1:]
        with self.assertRaisesRegex(ValueError, "row is absent or ambiguous"):
            subject.select_source_emitter_vertex_factory_pass(
                source_authored_document(),
                self.target(),
                material_map,
            )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_vertex_shader_reference_identity_mutation_fails_closed(self) -> None:
        material_map = source_material_map()
        material_map["vertexFactories"][0]["shaderReferences"][1][
            "shaderIdHex"
        ] = "4" * 32
        with self.assertRaisesRegex(ValueError, "shader identity changed"):
            subject.select_source_emitter_vertex_factory_pass(
                source_authored_document(),
                self.target(),
                material_map,
            )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_exact_vertex_dxbc_identity_mutation_fails_closed(self) -> None:
        expected = source_vf_pass_contract()
        extracted = {
            "shaderType": expected["vertexShaderType"],
            "shaderIdHex": expected["vertexShaderIdHex"],
            "exactOneDxbcContainer": True,
            "dxbc": dict(expected["expectedDxbc"]),
        }
        subject.validate_expected_vertex_shader_identity(extracted, expected)
        extracted["dxbc"]["sha256"] = "e" * 64
        with self.assertRaisesRegex(ValueError, "DXBC identity changed"):
            subject.validate_expected_vertex_shader_identity(extracted, expected)

    # unittest가 이 테스트 메서드를 실행한다. closure['linkedSemanticCount']의 기댓값은 1이다.
    def test_vertex_output_closes_pixel_input_and_rasterizer_value(self) -> None:
        vertex_outputs = [
            {
                "semanticName": "TEXCOORD",
                "semanticIndex": 0,
                "systemValueType": 0,
                "componentType": 3,
                "register": 2,
                "mask": 15,
                "readWriteMask": 15,
                "stream": 0,
            }
        ]
        pixel_inputs = [
            {
                "semanticName": "TEXCOORD",
                "semanticIndex": 0,
                "systemValueType": 0,
                "componentType": 3,
                "register": 0,
                "mask": 3,
                "readWriteMask": 3,
                "stream": 0,
            },
            {
                "semanticName": "SV_IsFrontFace",
                "semanticIndex": 0,
                "systemValueType": 9,
                "componentType": 1,
                "register": 1,
                "mask": 1,
                "readWriteMask": 1,
                "stream": 0,
            },
        ]
        closure = subject.close_vertex_pixel_signatures(
            vertex_outputs, pixel_inputs
        )
        self.assertTrue(closure["pass"])
        self.assertEqual(closure["linkedSemanticCount"], 1)
        self.assertEqual(closure["rasterizerOwnedSystemValueCount"], 1)

        vertex_outputs[0]["mask"] = 1
        with self.assertRaisesRegex(ValueError, "does not cover"):
            subject.close_vertex_pixel_signatures(vertex_outputs, pixel_inputs)


class StaticSetPolicyTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. result['baseMaterialIdOccurrenceCount']의 기댓값은 0이다.
    def test_absent_tail_is_explicit_blocker_not_parent_fallback(self) -> None:
        result = subject.decode_static_set_from_tail(
            b"",
            bytes.fromhex("00112233445566778899aabbccddeeff"),
            [],
            subject.POLICY_BLOCK_ABSENT,
        )
        self.assertEqual(result["status"], subject.STATUS_BLOCKED)
        self.assertEqual(result["baseMaterialIdOccurrenceCount"], 0)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_required_tail_cannot_silently_fallback(self) -> None:
        with self.assertRaisesRegex(ValueError, "required MIC"):
            subject.decode_static_set_from_tail(
                b"",
                bytes.fromhex("00112233445566778899aabbccddeeff"),
                [],
                subject.POLICY_REQUIRE_NATIVE,
            )

    # unittest가 이 테스트 메서드를 실행한다. result['status']의 기댓값은 'MIC_NATIVE_STATIC_SET_DECODED'이다.
    def test_zero_row_static_set_decodes_by_engine_identity(self) -> None:
        base_id = bytes.fromhex("00112233445566778899aabbccddeeff")
        payload = base_id + b"\x00\x00\x00\x00" * 4
        result = subject.decode_static_set_from_tail(
            payload,
            base_id,
            [],
            subject.POLICY_REQUIRE_NATIVE,
        )
        self.assertEqual(result["status"], "MIC_NATIVE_STATIC_SET_DECODED")
        self.assertEqual(
            result["engineEqualityStaticParameterSet"]["baseMaterialIdHex"],
            base_id.hex(),
        )


class MapSelectionTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.select_unique_map_context 호출 경로를 검사한다.
    def test_selects_one_engine_equality_context(self) -> None:
        scan = {
            "materialMapContexts": [
                {"engineEqualityStaticParameterSetSha256": "a", "logicalOffset": 1},
                {"engineEqualityStaticParameterSetSha256": "b", "logicalOffset": 2},
            ]
        }
        self.assertEqual(subject.select_unique_map_context(scan, "b")["logicalOffset"], 2)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_rejects_ambiguous_engine_equality_context(self) -> None:
        scan = {
            "materialMapContexts": [
                {"engineEqualityStaticParameterSetSha256": "a"},
                {"engineEqualityStaticParameterSetSha256": "a"},
            ]
        }
        with self.assertRaisesRegex(ValueError, "absent or ambiguous"):
            subject.select_unique_map_context(scan, "a")

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.select_pinned_direct_material_map_context 호출 경로를 검사한다.
    def test_direct_default_map_requires_raw_and_engine_equality_pins(self) -> None:
        scan = {
            "materialMapContexts": [
                {
                    "logicalOffset": 10,
                    "logicalEndOffset": 20,
                    "vertexFactoryCount": 1,
                    "staticParameterSetRawSha256": "a" * 64,
                    "engineEqualityStaticParameterSetSha256": "b" * 64,
                },
                {
                    "logicalOffset": 10,
                    "logicalEndOffset": 20,
                    "vertexFactoryCount": 1,
                    "staticParameterSetRawSha256": "c" * 64,
                    "engineEqualityStaticParameterSetSha256": "b" * 64,
                },
            ]
        }
        target = {
            "expectedMaterialMap": {
                "logicalOffset": 10,
                "logicalEndOffset": 20,
                "vertexFactoryCount": 1,
            },
            "expectedDefaultStaticParameterSetRawSha256": "a" * 64,
            "expectedEngineEqualityStaticParameterSetSha256": "b" * 64,
        }
        selected = subject.select_pinned_direct_material_map_context(scan, target)
        self.assertEqual(selected["staticParameterSetRawSha256"], "a" * 64)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_direct_default_map_rejects_engine_equal_nondefault_raw_set(self) -> None:
        scan = {
            "materialMapContexts": [
                {
                    "logicalOffset": 10,
                    "logicalEndOffset": 20,
                    "vertexFactoryCount": 1,
                    "staticParameterSetRawSha256": "c" * 64,
                    "engineEqualityStaticParameterSetSha256": "b" * 64,
                }
            ]
        }
        target = {
            "expectedMaterialMap": {
                "logicalOffset": 10,
                "logicalEndOffset": 20,
                "vertexFactoryCount": 1,
            },
            "expectedDefaultStaticParameterSetRawSha256": "a" * 64,
            "expectedEngineEqualityStaticParameterSetSha256": "b" * 64,
        }
        with self.assertRaisesRegex(ValueError, "absent or ambiguous"):
            subject.select_pinned_direct_material_map_context(scan, target)

    # unittest가 이 테스트 메서드를 실행한다. result['vertexFactoryCandidateCount']의 기댓값은 2이다.
    def test_multiple_sprite_vfs_can_converge_on_one_pixel_shader(self) -> None:
        material_map = {
            "vertexFactories": [
                {
                    "vertexFactoryType": "fparticledynamicparametervertexfactory",
                    "shaderReferences": [
                        {"shaderType": "basepass", "shaderIdHex": "a" * 32}
                    ],
                },
                {
                    "vertexFactoryType": "fparticlesubuvdynamicparametervertexfactory",
                    "shaderReferences": [
                        {"shaderType": "basepass", "shaderIdHex": "a" * 32}
                    ],
                },
                {
                    "vertexFactoryType": "fparticlebeamtrailvertexfactory",
                    "shaderReferences": [
                        {"shaderType": "basepass", "shaderIdHex": "b" * 32}
                    ],
                },
            ]
        }
        policy = {
            "family": "PARTICLE_SPRITE",
            "excludeNameContains": ["beamtrail"],
            "passPixelShaderType": "basepass",
            "actualVfPassAdmission": False,
        }
        result = subject.select_structural_vf_pass_candidate(
            material_map, "SpriteParticle", policy
        )
        self.assertEqual(result["vertexFactoryCandidateCount"], 2)
        self.assertEqual(result["uniquePixelPassReferenceCount"], 1)
        self.assertEqual(
            result["selectedPixelPassReference"]["shaderIdHex"], "a" * 32
        )
        self.assertFalse(result["actualVfPassAdmission"])

    # unittest가 이 테스트 메서드를 실행한다. result['vertexFactoryCandidateCount']의 기댓값은 1이다.
    def test_local_mesh_policy_selects_only_local_vf(self) -> None:
        material_map = {
            "vertexFactories": [
                {
                    "vertexFactoryType": "flocalvertexfactory",
                    "shaderReferences": [
                        {"shaderType": "basepass", "shaderIdHex": "c" * 32}
                    ],
                },
                {
                    "vertexFactoryType": "fgpuskinvertexfactory",
                    "shaderReferences": [
                        {"shaderType": "basepass", "shaderIdHex": "c" * 32}
                    ],
                },
            ]
        }
        policy = {
            "family": "LOCAL_MESH",
            "vertexFactoryType": "flocalvertexfactory",
            "passPixelShaderType": "basepass",
            "actualVfPassAdmission": False,
        }
        result = subject.select_structural_vf_pass_candidate(
            material_map, "MeshParticle", policy
        )
        self.assertEqual(result["vertexFactoryCandidateCount"], 1)
        self.assertEqual(
            result["selectedPixelPassReference"]["shaderIdHex"], "c" * 32
        )

    # unittest가 이 테스트 메서드를 실행한다. result['vertexFactoryCandidateCount']의 기댓값은 1이다.
    def test_local_decal_policy_never_selects_local_mesh_vf(self) -> None:
        material_map = {
            "vertexFactories": [
                {
                    "vertexFactoryType": "flocalvertexfactory",
                    "shaderReferences": [
                        {"shaderType": "basepass", "shaderIdHex": "a" * 32}
                    ],
                },
                {
                    "vertexFactoryType": "flocaldecalvertexfactory",
                    "shaderReferences": [
                        {"shaderType": "basepass", "shaderIdHex": "b" * 32}
                    ],
                },
            ]
        }
        policy = {
            "family": "LOCAL_DECAL",
            "vertexFactoryType": "flocaldecalvertexfactory",
            "passPixelShaderType": "basepass",
            "actualVfPassAdmission": False,
        }
        result = subject.select_structural_vf_pass_candidate(
            material_map, "LocalDecal", policy
        )
        self.assertEqual(result["vertexFactoryCandidateCount"], 1)
        self.assertEqual(
            result["selectedPixelPassReference"]["shaderIdHex"], "b" * 32
        )

    # unittest가 이 테스트 메서드를 실행한다. result['vertexFactoryCandidateCount']의 기댓값은 1이다.
    def test_exact_sprite_vf_policy_does_not_merge_other_particle_vfs(self) -> None:
        material_map = {
            "vertexFactories": [
                {
                    "vertexFactoryType": "fparticleoffsetcentervertexfactory",
                    "shaderReferences": [
                        {"shaderType": "basepass", "shaderIdHex": "a" * 32}
                    ],
                },
                {
                    "vertexFactoryType": "fparticlevertexfactory",
                    "shaderReferences": [
                        {"shaderType": "basepass", "shaderIdHex": "a" * 32}
                    ],
                },
            ]
        }
        policy = {
            "family": "PARTICLE_SPRITE",
            "vertexFactoryType": "fparticleoffsetcentervertexfactory",
            "passPixelShaderType": "basepass",
            "actualVfPassAdmission": False,
        }
        result = subject.select_structural_vf_pass_candidate(
            material_map, "OffsetCenterSprite", policy
        )
        self.assertEqual(result["vertexFactoryCandidateCount"], 1)

    # unittest가 이 테스트 메서드를 실행한다. result['codeBlobIndex']의 기댓값은 1이다.
    def test_artist_packed_descriptor_primitive_decodes_dword_slice(self) -> None:
        shader_id = bytes.fromhex("11" * 16)
        word0 = 1 | (3 << 18)
        word1 = 5 << 18
        descriptor = shader_id + struct.pack("<II", word0, word1)
        positions = [
            {"uncompressedByteSize": 16},
            {"uncompressedByteSize": 64},
        ]
        result = subject.decode_packed_shader_code_slice(descriptor, positions)
        self.assertEqual(result["codeBlobIndex"], 1)
        self.assertEqual(result["sliceOffsetInUncompressedBlob"], 12)
        self.assertEqual(result["sliceByteSize"], 20)


class UniformExpressionTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. expression['typeName']의 기댓값은 'fmaterialuniformexpressionperiodic'이다.
    def test_periodic_wraps_one_expression_without_artist_mutation(self) -> None:
        names = [
            "fmaterialuniformexpressionperiodic",
            "fmaterialuniformexpressionscalarparameter",
            "speed",
        ]
        payload = (
            struct.pack("<ii", 0, 0)
            + struct.pack("<ii", 1, 0)
            + struct.pack("<ii", 2, 0)
            + struct.pack("<f", 1.25)
        )
        expression = subject.parse_uniform_expression(payload, 0, names)
        self.assertEqual(
            expression["typeName"],
            "fmaterialuniformexpressionperiodic",
        )
        self.assertEqual(expression["input"]["parameterName"], "speed")
        self.assertEqual(expression["endOffset"], len(payload))

    # unittest가 이 테스트 메서드를 실행한다. expression['parameterName']의 기댓값은 'color'이다.
    def test_numbered_parameter_fname_is_preserved(self) -> None:
        names = [
            "fmaterialuniformexpressionvectorparameter",
            "color",
        ]
        payload = (
            struct.pack("<ii", 0, 0)
            + struct.pack("<ii", 1, 3)
            + struct.pack("<4f", 1.0, 2.0, 3.0, 4.0)
        )
        expression = subject.parse_uniform_expression(payload, 0, names)
        self.assertEqual(expression["parameterName"], "color")
        self.assertEqual(expression["parameterNameNumber"], 3)


class NativeShaderObjectBindingTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_shader_object_zero_table_member_fails_closed(self) -> None:
        wanted = bytes.fromhex("11" * 16)
        package, layout = shader_object_table(
            [(0, bytes.fromhex("33" * 16), b"\x00" * 70)]
        )
        with self.assertRaisesRegex(ValueError, "denominator changed"):
            subject.extract_selected_shader_objects(
                package,
                layout,
                [{"shaderType": "basepass", "shaderIdHex": wanted.hex()}],
            )

    # unittest가 이 테스트 메서드를 실행한다. result['table']['shaderObjectCount']의 기댓값은 2이다.
    def test_shader_object_one_table_member_ignores_embedded_pattern(self) -> None:
        wanted = bytes.fromhex("11" * 16)
        embedded_pattern = struct.pack("<ii", 0, 0) + wanted
        package, layout = shader_object_table(
            [
                (0, wanted, b"\x00" * 70),
                (1, bytes.fromhex("33" * 16), embedded_pattern + b"\x00" * 50),
            ]
        )
        result = subject.extract_selected_shader_objects(
            package,
            layout,
            [{"shaderType": "basepass", "shaderIdHex": wanted.hex()}],
        )
        self.assertEqual(result["byShaderId"][wanted.hex()]["shaderObjectIndex"], 0)
        self.assertEqual(result["table"]["shaderObjectCount"], 2)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_shader_object_two_table_members_with_same_identity_fail_closed(self) -> None:
        wanted = bytes.fromhex("11" * 16)
        package, layout = shader_object_table(
            [(0, wanted, b"\x00" * 70), (0, wanted, b"\x00" * 80)]
        )
        with self.assertRaisesRegex(ValueError, "duplicated"):
            subject.extract_selected_shader_objects(
                package,
                layout,
                [{"shaderType": "basepass", "shaderIdHex": wanted.hex()}],
            )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_zero_structural_candidate_fails_closed(self) -> None:
        payload = b"\x00" * 73 + valid_binding_triple(vector_keys=(0, 0))
        candidates = subject.scan_native_binding_array_candidates(
            payload, 1000, UNIFORM_COUNTS, binding_closure()
        )
        self.assertEqual(candidates, [])
        with self.assertRaisesRegex(ValueError, "absent or ambiguous: 0"):
            subject.select_unique_native_binding_arrays(
                payload, 1000, UNIFORM_COUNTS, binding_closure()
            )

    # unittest가 이 테스트 메서드를 실행한다. selected['candidateCount']의 기댓값은 1이다.
    def test_one_candidate_is_discovered_without_fixed_188_offset(self) -> None:
        payload = b"\x00" * 73 + valid_binding_triple() + b"\x00" * 19
        selected = subject.select_unique_native_binding_arrays(
            payload, 1000, UNIFORM_COUNTS, binding_closure()
        )
        self.assertEqual(selected["candidateCount"], 1)
        self.assertEqual(selected["bindingArraysOffsetInShaderObject"], 73)
        self.assertEqual(
            selected["constantBufferClosure"][
                "declaredConstantBuffer0Float4Count"
            ],
            4,
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.select_unique_native_binding_arrays 호출 경로를 검사한다.
    def test_pass_may_bind_only_the_vector_expressions_it_uses(self) -> None:
        payload = b"\x00" * 73 + b"".join(
            (
                wire_array([wire_row(0, 32, 16, 0)]),
                wire_array([wire_row(1, 16, 16, 0)]),
                wire_array([wire_row(0, 0, 1, 0)]),
            )
        )
        counts = dict(UNIFORM_COUNTS)
        counts["pixelVectorExpressions"] = 2
        closure = binding_closure()
        closure["declaredConstantBuffer0Float4Count"] = 3

        selected = subject.select_unique_native_binding_arrays(
            payload, 1000, counts, closure
        )

        self.assertEqual(
            [row["expressionIndexOrGroup"] for row in selected["vectors"]],
            [1],
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.select_unique_native_binding_arrays 호출 경로를 검사한다.
    def test_pass_may_omit_vectors_and_bind_a_texture_subset(self) -> None:
        payload = b"\x00" * 73 + b"".join(
            (
                wire_array([wire_row(0, 0, 16, 0)]),
                wire_array([]),
                wire_array([wire_row(1, 0, 1, 0)]),
            )
        )
        counts = dict(UNIFORM_COUNTS)
        counts["pixelTexture2DExpressions"] = 2
        closure = binding_closure(
            observed={"t0/s0": 1, "t1/s1": 1},
            textures=[0, 1],
            samplers=[0, 1],
        )
        closure["declaredConstantBuffer0Float4Count"] = 1

        selected = subject.select_unique_native_binding_arrays(
            payload, 1000, counts, closure
        )

        self.assertEqual(selected["vectors"], [])
        self.assertEqual(
            [row["expressionIndexOrGroup"] for row in selected["textures"]],
            [1],
        )
        self.assertEqual(
            selected["textureSampleClosure"]["unownedEngineSamplePairs"],
            ["t1/s1"],
        )

    # unittest가 이 테스트 메서드를 실행한다. selected['bindingArraysOffsetInShaderObject']의 기댓값은 73이다.
    def test_zero_scalar_direct_material_binding_is_supported(self) -> None:
        direct_material_triple = b"".join(
            (
                wire_array([]),
                wire_array(
                    [
                        wire_row(0, 16, 16, 0),
                        wire_row(1, 32, 16, 0),
                    ]
                ),
                wire_array(
                    [
                        wire_row(0, 0, 1, 0),
                        wire_row(1, 1, 1, 1),
                    ]
                ),
            )
        )
        uniform_counts = {
            "pixelScalarExpressions": 0,
            "pixelVectorExpressions": 2,
            "pixelTexture2DExpressions": 2,
        }
        closure = binding_closure(
            observed={"t0/s0": 1, "t1/s1": 1},
            textures=[0, 1],
            samplers=[0, 1],
        )
        closure["declaredConstantBuffer0Float4Count"] = 3

        selected = subject.select_unique_native_binding_arrays(
            b"\xff" * 73 + direct_material_triple + b"\xff" * 19,
            1000,
            uniform_counts,
            closure,
        )

        self.assertEqual(selected["bindingArraysOffsetInShaderObject"], 73)
        self.assertEqual(selected["scalarGroups"], [])
        self.assertEqual(
            selected["constantBufferClosure"]["boundConstantBuffer0Slots"],
            [1, 2],
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.scan_native_binding_array_candidates 호출 경로를 검사한다.
    def test_zero_scalar_direct_material_rejects_a_scalar_wire(self) -> None:
        invalid = b"".join(
            (
                wire_array([wire_row(0, 0, 16, 0)]),
                wire_array(
                    [
                        wire_row(0, 16, 16, 0),
                        wire_row(1, 32, 16, 0),
                    ]
                ),
                wire_array(
                    [
                        wire_row(0, 0, 1, 0),
                        wire_row(1, 1, 1, 1),
                    ]
                ),
            )
        )
        uniform_counts = {
            "pixelScalarExpressions": 0,
            "pixelVectorExpressions": 2,
            "pixelTexture2DExpressions": 2,
        }
        closure = binding_closure(
            observed={"t0/s0": 1, "t1/s1": 1},
            textures=[0, 1],
            samplers=[0, 1],
        )
        closure["declaredConstantBuffer0Float4Count"] = 3

        self.assertEqual(
            subject.scan_native_binding_array_candidates(
                b"\xff" * 73 + invalid + b"\xff" * 19,
                1000,
                uniform_counts,
                closure,
            ),
            [],
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.select_unique_native_binding_arrays 호출 경로를 검사한다.
    def test_nonzero_scalar_expressions_may_have_zero_native_scalar_wires(self) -> None:
        smoke_triple = b"".join(
            (
                wire_array([]),
                wire_array(
                    [
                        wire_row(0, 16, 16, 0),
                        wire_row(1, 32, 16, 0),
                        wire_row(2, 48, 16, 0),
                    ]
                ),
                wire_array(
                    [
                        wire_row(0, 2, 1, 1),
                        wire_row(1, 3, 1, 2),
                        wire_row(2, 0, 1, 3),
                    ]
                ),
            )
        )
        uniform_counts = {
            "pixelScalarExpressions": 9,
            "pixelVectorExpressions": 3,
            "pixelTexture2DExpressions": 3,
        }
        closure = binding_closure(
            observed={"t0/s3": 1, "t1/s0": 1, "t2/s1": 1, "t3/s2": 1},
            textures=[0, 1, 2, 3],
            samplers=[0, 1, 2, 3],
        )

        selected = subject.select_unique_native_binding_arrays(
            b"\xff" * 73 + smoke_triple + b"\xff" * 19,
            1000,
            uniform_counts,
            closure,
        )

        self.assertEqual(selected["scalarGroups"], [])
        self.assertEqual(
            selected["constantBufferClosure"]["unownedConstantBuffer0Slots"],
            [0],
        )
        self.assertEqual(
            selected["constantBufferClosure"][
                "scalarExpressionGroupsWithoutNativeWire"
            ],
            [0, 1, 2],
        )
        self.assertEqual(
            selected["textureSampleClosure"]["unownedEngineSamplePairs"],
            ["t1/s0"],
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.select_unique_native_binding_arrays 호출 경로를 검사한다.
    def test_engine_owned_cb0_prefix_and_suffix_are_preserved(self) -> None:
        closure = binding_closure()
        closure["declaredConstantBuffer0Float4Count"] = 8
        selected = subject.select_unique_native_binding_arrays(
            b"\xff" * 73 + valid_binding_triple() + b"\xff" * 19,
            1000,
            UNIFORM_COUNTS,
            closure,
        )

        self.assertEqual(
            selected["constantBufferClosure"]["boundConstantBuffer0Slots"],
            [1, 2, 3],
        )
        self.assertEqual(
            selected["constantBufferClosure"]["unownedConstantBuffer0Slots"],
            [0, 4, 5, 6, 7],
        )
        self.assertEqual(
            selected["constantBufferClosure"][
                "leadingUnownedConstantBuffer0Slots"
            ],
            [0],
        )
        self.assertEqual(
            selected["constantBufferClosure"][
                "trailingUnownedConstantBuffer0Slots"
            ],
            [4, 5, 6, 7],
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.scan_native_binding_array_candidates 호출 경로를 검사한다.
    def test_noncontiguous_native_material_cb0_slots_fail_closed(self) -> None:
        gapped = b"".join(
            (
                wire_array([wire_row(0, 64, 16, 0)]),
                wire_array(
                    [
                        wire_row(0, 16, 16, 0),
                        wire_row(1, 48, 16, 0),
                    ]
                ),
                wire_array([wire_row(0, 0, 1, 0)]),
            )
        )
        closure = binding_closure()
        closure["declaredConstantBuffer0Float4Count"] = 6

        self.assertEqual(
            subject.scan_native_binding_array_candidates(
                b"\xff" * 73 + gapped + b"\xff" * 19,
                1000,
                UNIFORM_COUNTS,
                closure,
            ),
            [],
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.scan_native_binding_array_candidates 호출 경로를 검사한다.
    def test_native_material_cb0_slot_outside_declaration_fails_closed(self) -> None:
        closure = binding_closure()
        closure["declaredConstantBuffer0Float4Count"] = 3
        self.assertEqual(
            subject.scan_native_binding_array_candidates(
                b"\xff" * 73 + valid_binding_triple() + b"\xff" * 19,
                1000,
                UNIFORM_COUNTS,
                closure,
            ),
            [],
        )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_two_candidates_are_rejected_as_ambiguous(self) -> None:
        first = b"\x00" * 73 + valid_binding_triple()
        payload = first + b"\x00" * (211 - len(first)) + valid_binding_triple()
        candidates = subject.scan_native_binding_array_candidates(
            payload, 2000, UNIFORM_COUNTS, binding_closure()
        )
        self.assertEqual(
            [row["bindingArraysOffsetInShaderObject"] for row in candidates],
            [73, 211],
        )
        with self.assertRaisesRegex(ValueError, "absent or ambiguous: 2"):
            subject.select_unique_native_binding_arrays(
                payload, 2000, UNIFORM_COUNTS, binding_closure()
            )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.select_unique_native_binding_arrays 호출 경로를 검사한다.
    def test_disjoint_engine_sample_pair_is_preserved(self) -> None:
        payload = b"\x00" * 91 + valid_binding_triple()
        closure = binding_closure(
            observed={"t0/s0": 1, "t1/s1": 2},
            textures=[0, 1],
            samplers=[0, 1],
        )
        selected = subject.select_unique_native_binding_arrays(
            payload, 3000, UNIFORM_COUNTS, closure
        )
        self.assertEqual(
            selected["textureSampleClosure"]["unownedEngineSamplePairs"],
            ["t1/s1"],
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.scan_native_binding_array_candidates 호출 경로를 검사한다.
    def test_engine_pair_conflicting_with_material_register_is_rejected(self) -> None:
        payload = b"\x00" * 91 + valid_binding_triple()
        closure = binding_closure(
            observed={"t0/s0": 1, "t0/s1": 1},
            textures=[0],
            samplers=[0, 1],
        )
        self.assertEqual(
            subject.scan_native_binding_array_candidates(
                payload, 3000, UNIFORM_COUNTS, closure
            ),
            [],
        )


class TexturelessNativeBindingTests(unittest.TestCase):
    # 대표 호출 위치 · TexturelessNativeBindingTests.test_textureless_declarations_require_explicit_opt_in
    # 반환 사전에는 profile, normalizedDisassemblySha256, declarationSha256 항목이 들어간다.
    @staticmethod
    def disassembly() -> dict:
        return {
            "profile": "ps_5_0",
            "normalizedDisassemblySha256": "0" * 64,
            "declarationSha256": "1" * 64,
            "instructionSha256": "2" * 64,
            "instructionCount": 2,
            "declarations": ["dcl_constantbuffer CB0[5], immediateIndexed"],
            "instructions": ["mov o0.xyz, cb0[1].xyzx", "ret"],
        }

    # 대표 호출 위치 · TexturelessNativeBindingTests.test_required_vector_index_must_exist_in_source
    # 텍스처·샘플러·관측값이 빈 바인딩 집합에 cb0의 float4 개수를 지정해 상수 버퍼 선언만 바꿔 시험할 수 있게 한다.
    @staticmethod
    def closure(cb0: int = 5) -> dict:
        closure = binding_closure(observed={}, textures=[], samplers=[])
        closure["declaredConstantBuffer0Float4Count"] = cb0
        return closure

    # 대표 호출 위치 · TexturelessNativeBindingTests.test_required_vector_index_must_exist_in_source
    # b''를 구분자로 사용해 원소를 문자열로 합친다.
    @staticmethod
    def glow_triple() -> bytes:
        return b"".join((
            wire_array([wire_row(i, (i + 2) * 16, 16, 0) for i in range(3)]),
            wire_array([wire_row(0, 16, 16, 0)]),
            wire_array([]),
        ))

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_textureless_declarations_require_explicit_opt_in(self) -> None:
        with self.assertRaisesRegex(ValueError, "no texture/sampler sample pair"):
            subject.parse_dxbc_declaration_closure(self.disassembly())
        closure = subject.parse_dxbc_declaration_closure(
            self.disassembly(), allow_textureless=True
        )
        self.assertEqual(closure["declaredTextureRegisters"], [])
        self.assertEqual(closure["declaredSamplerRegisters"], [])
        self.assertEqual(closure["observedSamplePairCounts"], {})

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_opt_in_rejects_unused_texture_or_sampler_declarations(self) -> None:
        for declaration in (
            "dcl_resource_texture2d (float,float,float,float) t0",
            "dcl_sampler s0, mode_default",
        ):
            with self.subTest(declaration=declaration):
                disassembly = self.disassembly()
                disassembly["declarations"].append(declaration)
                with self.assertRaisesRegex(ValueError, "no texture/sampler sample pair"):
                    subject.parse_dxbc_declaration_closure(
                        disassembly, allow_textureless=True
                    )

    # unittest가 이 테스트 메서드를 실행한다. selected['bindingArraysOffsetInShaderObject']의 기댓값은 73이다.
    def test_zero_texture_source_closes_constant_wires_and_keeps_engine_prefix(self) -> None:
        counts = dict(pixelScalarExpressions=11, pixelVectorExpressions=1,
                      pixelTexture2DExpressions=0)
        payload = b"\xff" * 73 + self.glow_triple() + b"\x00" * 20
        selected = subject.select_unique_native_binding_arrays(
            payload, 1000, counts, self.closure(),
            required_vector_expression_indices={0},
        )
        self.assertEqual(selected["bindingArraysOffsetInShaderObject"], 73)
        self.assertEqual(selected["constantBufferClosure"]["boundConstantBuffer0Slots"],
                         [1, 2, 3, 4])
        self.assertEqual(selected["constantBufferClosure"]["leadingUnownedConstantBuffer0Slots"], [0])
        self.assertEqual(selected["textures"], [])

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_optimized_out_source_textures_need_a_proven_vector_boundary(self) -> None:
        counts = dict(pixelScalarExpressions=9, pixelVectorExpressions=2,
                      pixelTexture2DExpressions=3)
        triple = wire_array([]) + wire_array([wire_row(0, 16, 16, 0)]) + wire_array([])
        payload = b"\xff" * 73 + triple + b"\x00" * 20
        with self.assertRaisesRegex(ValueError, "absent or ambiguous: 2"):
            subject.select_unique_native_binding_arrays(payload, 2000, counts, self.closure(2))
        selected = subject.select_unique_native_binding_arrays(
            payload, 2000, counts, self.closure(2),
            required_vector_expression_indices={0},
        )
        self.assertEqual(selected["bindingArraysOffsetInShaderObject"], 73)
        self.assertEqual(selected["scalarGroups"], [])
        self.assertEqual([row["expressionIndexOrGroup"] for row in selected["vectors"]], [0])
        self.assertEqual(selected["textures"], [])

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_textureless_constraint_cannot_hide_true_ambiguity(self) -> None:
        counts = dict(pixelScalarExpressions=11, pixelVectorExpressions=1,
                      pixelTexture2DExpressions=0)
        payload = b"\xff" * 73 + self.glow_triple() + b"\xff" * 40 + self.glow_triple()
        with self.assertRaisesRegex(ValueError, "absent or ambiguous: 2"):
            subject.select_unique_native_binding_arrays(
                payload, 1000, counts, self.closure(),
                required_vector_expression_indices={0},
            )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_required_vector_index_must_exist_in_source(self) -> None:
        counts = dict(pixelScalarExpressions=11, pixelVectorExpressions=1,
                      pixelTexture2DExpressions=0)
        with self.assertRaisesRegex(ValueError, "outside the uniform expressions"):
            subject.scan_native_binding_array_candidates(
                b"\xff" * 73 + self.glow_triple(), 0, counts, self.closure(),
                required_vector_expression_indices={1},
            )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.scan_native_binding_array_candidates 호출 경로를 검사한다.
    def test_sampled_shader_still_rejects_empty_texture_array(self) -> None:
        counts = dict(pixelScalarExpressions=11, pixelVectorExpressions=1,
                      pixelTexture2DExpressions=1)
        closure = binding_closure()
        closure["declaredConstantBuffer0Float4Count"] = 5
        self.assertEqual(subject.scan_native_binding_array_candidates(
            b"\xff" * 73 + self.glow_triple() + b"\x00" * 20,
            0, counts, closure,
        ), [])


class MaterialGlobalShaderReferenceTests(unittest.TestCase):
    names = ["none", "globalpass", "basepass", "flocalvertexfactory"]

    # 대표 호출 위치 · MaterialGlobalShaderReferenceTests.fixture
    # 이진 형식 '<II'에 맞춰 필드를 바이트로 기록한다.
    @staticmethod
    def reference(type_index: int, shader_id: int) -> bytes:
        return struct.pack("<II", type_index, 0) + bytes([shader_id]) * 16 + struct.pack("<II", type_index, 0)

    # 대표 호출 위치 · MaterialGlobalShaderReferenceTests.test_context_must_pin_nonzero_global_count
    # 이진 형식 '<II'에 맞춰 필드를 바이트로 기록한다.
    def fixture(self, global_count: int) -> tuple[dict, dict, dict, str, bytes]:
        static_set = bytes.fromhex("00112233445566778899aabbccddeeff") + bytes(16)
        global_refs = b"".join(self.reference(1, i + 1) for i in range(global_count))
        body = global_refs + struct.pack("<II", 1, 1) + self.reference(2, 9)
        body += struct.pack("<II", 3, 0) + bytes(16)
        body += struct.pack("<i", 8) + b"fixture\0" + static_set + bytes(13 * 4) + struct.pack("<I", 5)
        data = static_set + struct.pack("<IIII", 868, 16, 100 + 48 + len(body), global_count) + body

        class Reader:
            logical_size = 100 + len(data)

            # 논리 시작점과 끝점을 시험 버퍼의 상대 오프셋으로 바꿔 해당 구간만 반환한다.
            # 정적 호출 미확정 · 조사한 Python 본문에서 이 정의로 해소되는 호출 식이나 함수 참조를 확인하지 못했다.
            def read_logical_range(self, start: int, size: int) -> bytes:
                return data[start - 100 : start - 100 + size]

        package = {"reader": Reader(), "names": self.names,
                   "summary": SimpleNamespace(version=868, licensee_version=16)}
        context = {"logicalOffset": 100, "logicalEndOffset": 100 + len(data), "vertexFactoryCount": 1}
        if global_count:
            context["globalShaderReferenceCount"] = global_count
        parsed = subject.parse_static_parameter_set(data, 0, self.names)
        equality = subject.canonical_json_sha256(subject.engine_equivalent_static_parameter_set(parsed))
        return package, {"platform": 5}, context, equality, data

    # unittest가 이 테스트 메서드를 실행한다. parsed['globalShaderReferenceCount']의 기댓값은 3이다.
    def test_global_references_are_separate_from_mesh_vf_and_uniforms(self) -> None:
        package, layout, context, equality, _ = self.fixture(3)
        parsed = subject.parse_material_map(package, layout, context, equality)
        self.assertEqual(parsed["globalShaderReferenceCount"], 3)
        self.assertEqual([r["shaderType"] for r in parsed["globalShaderReferences"]], ["globalpass"] * 3)
        self.assertEqual(parsed["vertexFactories"][0]["shaderReferences"],
                         [{"shaderType": "basepass", "shaderIdHex": "09" * 16}])
        self.assertEqual(parsed["friendlyName"], "fixture")
        self.assertTrue(all(count == 0 for count in parsed["uniformExpressionCounts"].values()))

    # unittest가 이 테스트 메서드를 실행한다. parsed에서 'globalShaderReferences'의 부재를 확인한다.
    def test_zero_global_keeps_original_public_shape_and_offsets(self) -> None:
        package, layout, context, equality, _ = self.fixture(0)
        parsed = subject.parse_material_map(package, layout, context, equality)
        self.assertNotIn("globalShaderReferences", parsed)
        self.assertNotIn("globalShaderReferenceCount", parsed)
        self.assertEqual(parsed["suffixU32"], [868, 16, context["logicalEndOffset"], 0, 1])
        self.assertEqual(parsed["friendlyName"], "fixture")

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_context_must_pin_nonzero_global_count(self) -> None:
        package, layout, context, equality, _ = self.fixture(3)
        context.pop("globalShaderReferenceCount")
        with self.assertRaisesRegex(ValueError, "suffix changed"):
            subject.parse_material_map(package, layout, context, equality)

    # unittest가 이 테스트 메서드를 실행한다. scan['rawHitCount']의 기댓값은 2이다.
    def test_scan_finds_unique_global_map_without_selecting_repeated_static_set(self) -> None:
        package, _, context, equality, _ = self.fixture(3)
        base_id = "00112233445566778899aabbccddeeff"
        scan = subject.scan_base_material_contexts(
            package, {"materialMapScanStartLogicalOffset": 100}, [base_id]
        )[base_id]
        self.assertEqual(scan["rawHitCount"], 2)
        self.assertEqual(scan["parseableStaticSetCount"], 2)
        self.assertEqual(scan["materialMapContextCount"], 1)
        selected = subject.select_unique_map_context(scan, equality)
        self.assertEqual({key: selected[key] for key in context}, context)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_references_reject_truncation_and_type_mismatch(self) -> None:
        ref = self.reference(1, 1)
        with self.assertRaisesRegex(ValueError, "truncated"):
            subject.parse_shader_references(ref[:-1], 0, 1, self.names)
        with self.assertRaisesRegex(ValueError, "repeat changed"):
            subject.parse_shader_references(ref[:24] + struct.pack("<II", 2, 0), 0, 1, self.names)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_header_rejects_global_count_over_limit_and_missing_vf(self) -> None:
        for count, tail, expected in [(257, bytes(4), "count is invalid"),
                                      (1, self.reference(1, 1), "VF count is truncated")]:
            header = struct.pack("<IIII", 868, 16, 200, count) + tail
            with self.assertRaisesRegex(ValueError, expected):
                subject.parse_material_map_header(header, 0, self.names, 868, 16, 100, 200)


if __name__ == "__main__":
    unittest.main()
