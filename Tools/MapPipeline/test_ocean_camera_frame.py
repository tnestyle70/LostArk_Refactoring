"""Numerical regression for ocean-42's translated-world PS inputs (no UI)."""
from pathlib import Path
import math
import unittest

ROOT = Path(__file__).resolve().parents[2]


# 대표 호출 위치 · OceanCameraFrameTests.test_depth_projection_is_unchanged
# v[0] * 100.0, -v[2] * 100.0, v[1] * 100.0 값을 이 순서의 튜플로 돌려준다.
def source(v):
    return (v[0] * 100.0, -v[2] * 100.0, v[1] * 100.0)


# 대표 호출 위치 · OceanCameraFrameTests.test_world_uv_and_camera_view_are_distinct
# (x + y for x, y in zip(a, b))의 원소를 순서가 고정된 튜플로 반환한다.
def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


# 대표 호출 위치 · OceanCameraFrameTests.test_depth_projection_is_unchanged
# (x - y for x, y in zip(a, b))의 원소를 순서가 고정된 튜플로 반환한다.
def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


# 호출 위치 · OceanCameraFrameTests.test_depth_projection_is_unchanged
# tuple의 계산 결과를 반환한다.
def mul(v, matrix):
    return tuple(sum(v[i] * matrix[i][j] for i in range(4)) for j in range(4))


class OceanCameraFrameTests(unittest.TestCase):
    # 대표 호출 위치 · OceanCameraFrameTests.test_depth_projection_is_unchanged
    # 두 벡터에서 짝을 이룬 각 성분을 소수점 이하 일곱 자리까지 비교한다.
    def assertVector(self, a, b):
        for x, y in zip(a, b):
            self.assertAlmostEqual(x, y, places=7)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_world_uv_and_camera_view_are_distinct(self):
        for world, camera in [((75, 19.63, -993), (75, 80, -930)),
                              ((140, 42, -70), (125, 68, -42)),
                              ((0, 0, 0), (3, 4, 5))]:
            origin = source(camera)
            translated = sub(source(world), origin)
            native_world = add(translated, origin)
            native_view = sub(origin, native_world)
            self.assertVector(native_world, source(world))
            self.assertVector(native_view, source(sub(camera, world)))

    # unittest가 이 테스트 메서드를 실행한다.
    def test_fresnel_does_not_depend_on_map_origin(self):
        world, camera = (75, 19.63, -993), (75, 80, -930)
        shift = (10000, -700, 5000)
        # 호출 위치 · OceanCameraFrameTests.test_fresnel_does_not_depend_on_map_origin
        # 전달받은 c 값을 source 호출에 넘겨 하위 처리를 수행한다.
        def fresnel(w, c):
            view = sub(source(c), source(w))
            return (1 - view[2] / math.sqrt(sum(x*x for x in view))) ** 5
        self.assertAlmostEqual(fresnel(world, camera),
                               fresnel(add(world, shift), add(camera, shift)), places=10)
        wrong_view = tuple(-x for x in source(world))
        wrong = (1 - wrong_view[2] / math.sqrt(sum(x*x for x in wrong_view))) ** 5
        self.assertGreater(abs(wrong - fresnel(world, camera)), 0.5)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_depth_projection_is_unchanged(self):
        world, camera = (75, 19.63, -993), (80, 83, -920)
        # Nontrivial rows exercise every sign/axis and homogeneous translation.
        vp = ((1.1, .2, .3, .4), (.5, 1.2, .6, .7),
              (.8, .9, 1.3, 1.4), (-70, 20, 100, 1))
        translated = sub(source(world), source(camera)) + (1,)
        projection = (vp[0], tuple(-v for v in vp[2]), vp[1],
                      tuple(v*100 for v in mul(camera+(1,), vp)))
        self.assertVector(mul(translated, projection),
                          tuple(v*100 for v in mul(world+(1,), vp)))

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 water.split 호출 경로를 검사한다.
    def test_both_shader_paths_consume_camera_origin(self):
        water = (ROOT/'Client/Bin/ShaderFiles/Shader_SourceMapWaterPrograms.hlsli').read_text()
        for name in ('SourceMapWater42', 'SourceMapWater42Baked'):
            block = water.split(name+'(', 1)[1].split('return output;', 1)[0]
            self.assertIn('source[0]=float4(input.values[9].xyz,1.f);', block)
        client = (ROOT/'Client/Bin/ShaderFiles/Shader_SourceMapForwardPrograms.hlsli').read_text()
        engine = (ROOT/'Engine/Bin/ShaderFiles/Shader_SourceMapForwardPrograms.hlsli').read_text()
        # 호출 위치 · OceanCameraFrameTests.test_both_shader_paths_consume_camera_origin
        # 셰이더 원문에서 EvaluateSourceMapWater 선언과 다음 include 사이를 잘라 물 재질 래퍼를 검사한다.
        def wrapper(text):
            return text.split('float4 EvaluateSourceMapWater(', 1)[1].split(
                '#include "Shader_SourceMapTranslucentPrograms.hlsli"', 1)[0]
        self.assertEqual(wrapper(client), wrapper(engine))
        for line in ('input.values[8]=float4(sourcePosition.xyz-sourceCamera,1.f);',
                     'input.values[9]=float4(sourceCamera,1.f);',
                     'input.projection[3]=mul(float4(cameraPosition,1.f),vp)*100.f;'):
            self.assertIn(line, wrapper(client))


if __name__ == '__main__':
    unittest.main()
