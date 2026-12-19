import hashlib
import struct
import unittest

import extract_source_map_component_lighting as subject


# 호출 위치 · ComponentLightingTests.test_shadow_reference_still_reads_the_rnm_lightmap_that_follows_it
# 반환 사전에는 packageIndex, objectPath, sourceObject 항목이 들어간다.
def reference(index):
    names = {1: "normalizedaveragecolor0_12", 2: "directionalmaxcomponent0_12", 3: "third0_12"}
    return {"packageIndex": index, "objectPath": names.get(index),
            "sourceObject": f"MAP.{names[index]}" if index else None,
            "className": "lightmaptexture2d" if index else None}


# 대표 호출 위치 · ComponentLightingTests.test_invalid_counts_uv_and_truncation_are_failures
# 이진 형식 '<5i'에 맞춰 필드를 바이트로 기록한다.
def rnm_tail(color=b"", third=0, coordinates=(0.25, 0.5, 0.125, 0.25)):
    value = bytearray(struct.pack("<5i", 1, 0, 0, 2, 1))
    value.extend(bytes(range(16)))
    for index, scale in ((1, (1, 1, 1)), (2, (7, 5, 6)), (third, (2, 2, 2))):
        value.extend(struct.pack("<i3f", index, *scale))
    value.extend(struct.pack("<4f", *coordinates))
    value.append(1 if color else 0)
    if color:
        value.extend(struct.pack("<4I", 4, len(color) // 4, 4, len(color) // 4))
        value.extend(color)
    value.extend(bytes(4))
    return bytes(value)


# 대표 호출 위치 · ComponentLightingTests.test_shadow_reference_with_inexact_tail_is_still_unsupported
# 이진 형식 '<3i'에 맞춰 필드를 바이트로 기록한다.
def shadowed(body, shadow_index=3):
    """Wrap an RNM body with one ShadowMap2D reference and no vertex shadows."""
    head = struct.pack("<3i", 1, 1, shadow_index) + struct.pack("<i", 0)
    return head + body[12:]


class ComponentLightingTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. result['averageTexture']의 기댓값은 'MAP.normalizedaveragecolor0_12'이다.
    def test_rnm_all_coefficients_guids_uv_and_native_color_are_exact(self):
        color = bytes([0, 1, 2, 3, 254, 253, 252, 251])
        result = subject.decode_native_lighting(rnm_tail(color), reference)
        self.assertEqual(result["averageTexture"], "MAP.normalizedaveragecolor0_12")
        self.assertEqual(result["directionalScale"], [7.0, 5.0, 6.0])
        self.assertEqual(result["coefficients"][2]["scale"], [2.0, 2.0, 2.0])
        self.assertEqual(result["bakedLightGuids"], [bytes(range(16)).hex()])
        self.assertEqual(result["coordinateScale"], [0.25, 0.5])
        self.assertEqual(result["coordinateBias"], [0.125, 0.25])
        self.assertEqual(result["colorVertexCount"], 2)
        self.assertEqual(result["colorSHA256"], hashlib.sha256(color).hexdigest())
        self.assertTrue(result["nativeTailCompletelyConsumed"])

    # unittest가 이 테스트 메서드를 실행한다. null['status']의 기댓값은 'NULL_LIGHTMAP'이다.
    def test_no_lod_and_exact_null_lightmap_preserve_distinct_source_absence(self):
        self.assertEqual(subject.decode_native_lighting(bytes(4), reference)["status"], "NO_LOD_LIGHTING_DATA")
        no_lightmap = struct.pack("<4i", 1, 0, 0, 0) + bytes(5)
        null = subject.decode_native_lighting(no_lightmap, reference)
        self.assertEqual(null["status"], "NULL_LIGHTMAP")
        self.assertEqual(null["lodCount"], 1)
        self.assertEqual(null["lightMapKind"], 0)
        self.assertTrue(null["nativeTailCompletelyConsumed"])
        for unknown in (no_lightmap+b"\0", no_lightmap[:-1]+b"\1", no_lightmap[:16]+b"\1"+bytes(4)):
            with self.assertRaises(subject.UnsupportedNative):
                subject.decode_native_lighting(unknown, reference)
        with self.assertRaises(ValueError):
            subject.decode_native_lighting(bytes(8), reference)

    # unittest가 이 테스트 메서드를 실행한다. subject.UnsupportedNative 예외를 기대하는 경로를 확인한다.
    def test_vertex_shadow_third_channel_and_unknown_terminal_are_not_silent_absence(self):
        vertex = struct.pack("<4i", 1, 0, 0, 1) + b"unknown vertex stream"
        shadow = struct.pack("<4i", 1, 1, 1, 0) + b"unknown shadow stream"
        for tail in (vertex, shadow, rnm_tail(third=3), rnm_tail() + b"new ABI tail"):
            with self.subTest(tail=tail[:20]):
                with self.assertRaises(subject.UnsupportedNative) as context:
                    subject.decode_native_lighting(tail, reference)
                self.assertGreater(context.exception.offset, 0)
                self.assertTrue(context.exception.decoded)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.decode_native_lighting 호출 경로를 검사한다.
    def test_invalid_counts_uv_and_truncation_are_failures(self):
        for tail in (struct.pack("<i", -1), struct.pack("<2i", 1, 5000),
                     rnm_tail(coordinates=(float("nan"), 0.5, 0, 0)),
                     rnm_tail(coordinates=(1.1, 0.5, 0, 0)), rnm_tail()[:30]):
            with self.subTest(tail=tail[:20]):
                with self.assertRaises((ValueError, subject.ue.ExtractionError)):
                    subject.decode_native_lighting(tail, reference)

    # unittest가 이 테스트 메서드를 실행한다. result['angleDegrees']['value']의 기댓값은 0.0이다.
    def test_environment_zero_and_empty_array_are_serialized_values(self):
        extractor = subject.ComponentLightingExtractor.__new__(subject.ComponentLightingExtractor)
        props = {"pbrenvironmentmapoverrides": {"value": []},
                 "pbrenvironmentcoloroverride": {"structType": "linearcolor", "value": {"hex": bytes(16).hex()}},
                 "pbrenvironmentcubemapangleoverride": {"value": 0.0}}
        result = extractor.environment(props)
        self.assertTrue(result["maps"]["propertyPresent"])
        self.assertEqual(result["maps"]["references"], [])
        self.assertEqual(result["color"]["value"], [0.0] * 4)
        self.assertEqual(result["angleDegrees"]["value"], 0.0)
        self.assertFalse(result["componentMinRoughnessTag"]["propertyPresent"])
        self.assertIsNone(result["componentMinRoughnessTag"]["value"])

    # unittest가 이 테스트 메서드를 실행한다. result['angleDegrees']['status']의 기댓값은 'INSTANCE_PROPERTY_ABSENT'이다.
    def test_missing_component_tag_differs_from_unread_external_cube_property(self):
        extractor = subject.ComponentLightingExtractor.__new__(subject.ComponentLightingExtractor)
        extractor.reference = lambda index: {"packageIndex": index, "sourceObject": "source.tex.cube", "className": "texturecube"}
        extractor.texture = lambda _: None
        result = extractor.environment({"pbrenvironmentmapoverrides": {"value": [-1]}})
        self.assertEqual(result["angleDegrees"]["status"], "INSTANCE_PROPERTY_ABSENT")
        self.assertEqual(result["cubeInputs"][0]["minimumRoughness"]["status"], "EXTERNAL_TEXTURE_PROPERTY_NOT_READ")
        self.assertIsNone(result["cubeInputs"][0]["minimumRoughness"]["propertyPresent"])

    # unittest가 이 테스트 메서드를 실행한다. result['status']의 기댓값은 'RNM_TEXTURE_LIGHTMAP'이다.
    def test_shadow_reference_still_reads_the_rnm_lightmap_that_follows_it(self):
        # A ShadowMap2D reference is serialized before the FLightMap. The shadow payload itself is
        # not decoded, but the lightmap after it is, so the component is not reported as absent.
        tail = shadowed(rnm_tail())
        result = subject.decode_native_lighting(tail, reference)
        self.assertEqual(result["status"], "RNM_TEXTURE_LIGHTMAP")
        self.assertEqual(result["shadowReferences"], [reference(3)])
        self.assertEqual(result["vertexShadowCount"], 0)
        self.assertFalse(result["shadowPayloadDecoded"])
        self.assertEqual(result["averageTexture"], "MAP.normalizedaveragecolor0_12")
        self.assertEqual(result["coordinateScale"], [0.25, 0.5])
        self.assertTrue(result["nativeTailCompletelyConsumed"])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.decode_native_lighting 호출 경로를 검사한다.
    def test_shadow_reference_with_inexact_tail_is_still_unsupported(self):
        for broken in (shadowed(rnm_tail()) + b"new ABI tail", shadowed(rnm_tail())[:-1],
                       shadowed(b"unknown shadow stream")):
            with self.subTest(tail=broken[-12:]):
                with self.assertRaises((subject.UnsupportedNative, ValueError,
                                        subject.ue.ExtractionError)):
                    subject.decode_native_lighting(broken, reference)

    # unittest가 이 테스트 메서드를 실행한다. subject.UnsupportedNative 예외를 기대하는 경로를 확인한다.
    def test_vertex_shadow_payload_is_still_refused_even_with_a_valid_lightmap(self):
        body = rnm_tail()[12:]
        tail = struct.pack("<3i", 1, 0, 4) + body
        with self.assertRaises(subject.UnsupportedNative) as context:
            subject.decode_native_lighting(tail, reference)
        self.assertIn("vertex-shadow", str(context.exception))
        self.assertEqual(context.exception.decoded["vertexShadowCount"], 4)
        self.assertNotIn("shadowPayloadDecoded", context.exception.decoded)

    # unittest가 이 테스트 메서드를 실행한다. plain['status']의 기댓값은 'RNM_TEXTURE_LIGHTMAP'이다.
    def test_components_without_shadows_do_not_gain_the_shadow_marker(self):
        plain = subject.decode_native_lighting(rnm_tail(), reference)
        self.assertEqual(plain["status"], "RNM_TEXTURE_LIGHTMAP")
        self.assertEqual(plain["shadowReferences"], [])
        self.assertNotIn("shadowPayloadDecoded", plain)
        no_lightmap = struct.pack("<4i", 1, 0, 0, 0) + bytes(5)
        null = subject.decode_native_lighting(no_lightmap, reference)
        self.assertEqual(null["status"], "NULL_LIGHTMAP")
        self.assertNotIn("shadowPayloadDecoded", null)
        empty = subject.decode_native_lighting(bytes(4), reference)
        self.assertEqual(empty["status"], "NO_LOD_LIGHTING_DATA")
        self.assertNotIn("shadowPayloadDecoded", empty)


if __name__ == "__main__":
    unittest.main()
