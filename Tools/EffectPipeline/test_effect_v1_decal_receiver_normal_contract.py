from __future__ import annotations

import math
import pathlib
import re
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
V1_SHADER = ROOT / "Client/Bin/ShaderFiles/Shader_VtxEffectDecal.hlsl"
V2_SHADER = ROOT / "Client/Bin/ShaderFiles/Shader_EffectDecalV2.hlsl"
RENDERER = ROOT / "Engine/Private/Renderer.cpp"
GBUFFER_WRITERS = (
    ROOT / "Client/Bin/ShaderFiles/Shader_VtxMeshBinary/PS_MAIN.hlsli",
    ROOT / "Client/Bin/ShaderFiles/Shader_VtxMeshMapInstance.hlsl",
    ROOT / "Client/Bin/ShaderFiles/Shader_VtxAnimMeshBinary/Evaluate_Material.hlsli",
    ROOT / "Client/Bin/ShaderFiles/Shader_VtxAnimMesh.hlsl",
    ROOT / "Client/Bin/ShaderFiles/Shader_VtxEstherNpc.hlsl",
)


# 대표 호출 위치 · _receiver_normal
# length <= 1e-06 조건에 해당하면 (0.0, 1.0, 0.0)를 즉시 반환한다.
def _normalize(value: tuple[float, float, float]) -> tuple[float, float, float]:
    length = math.sqrt(sum(component * component for component in value))
    if length <= 1.0e-6:
        return (0.0, 1.0, 0.0)
    return tuple(component / length for component in value)


# 대표 호출 위치 · _receiver_normal
# sum의 계산 결과를 반환한다.
def _dot(
    left: tuple[float, float, float],
    right: tuple[float, float, float],
) -> float:
    return sum(a * b for a, b in zip(left, right))


# 호출 위치 · _receiver_normal
# 두 3차원 벡터의 외적을 구해 데칼이 투영되는 표면의 법선 방향을 검사할 때 쓴다.
def _cross(
    left: tuple[float, float, float],
    right: tuple[float, float, float],
) -> tuple[float, float, float]:
    return (
        left[1] * right[2] - left[2] * right[1],
        left[2] * right[0] - left[0] * right[2],
        left[0] * right[1] - left[1] * right[0],
    )


# 호출 위치 · EffectV1DecalReceiverNormalContractTests.test_flat_floor_passes_cutoff_despite_perturbed_lighting_normal
# 전달받은 shading_normal 값을 _normalize 호출에 넘겨 하위 처리를 수행한다.
def _receiver_normal(
    shading_normal: tuple[float, float, float],
    position_dx: tuple[float, float, float],
    position_dy: tuple[float, float, float],
) -> tuple[float, float, float]:
    shading = _normalize(shading_normal)
    geometric = _normalize(_cross(position_dx, position_dy))
    if _dot(geometric, shading) < 0.0:
        geometric = tuple(-component for component in geometric)
    return geometric


class EffectV1DecalReceiverNormalContractTests(unittest.TestCase):
    # unittest가 발견해 실행하는 계약 검사다. shader에서 'Resolve_DecalReceiverNormalV1'의 존재를 확인한다.
    def test_v1_uses_depth_derived_receiver_plane_after_background_rejection(self) -> None:
        shader = V1_SHADER.read_text(encoding="utf-8-sig")
        self.assertIn("clip(0.99999f - depth.x);", shader)
        self.assertIn("clip(0.99999f - depth.y);", shader)
        self.assertIn("Resolve_DecalReceiverNormalV1", shader)
        self.assertIn("ddx(worldPosition)", shader)
        self.assertIn("ddy(worldPosition)", shader)
        self.assertIn("encodedSceneNormal * 2.f - 1.f", shader)
        self.assertIn(
            "dot(geometricNormal, normalizedShadingNormal) < 0.f", shader
        )
        self.assertIn(
            "clip(dot(receiverNormal, normalize(g_DecalUp)) -", shader
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_flat_floor_passes_cutoff_despite_perturbed_lighting_normal(self) -> None:
        cutoff = 0.75
        up = (0.0, 1.0, 0.0)
        perturbed_shading_normal = _normalize((0.8, 0.4, 0.4472135955))
        self.assertLess(_dot(perturbed_shading_normal, up), cutoff)

        floor_receiver = _receiver_normal(
            perturbed_shading_normal,
            (1.0, 0.0, 0.0),
            (0.0, 0.0, -1.0),
        )
        self.assertGreaterEqual(_dot(floor_receiver, up), cutoff)

        wall_receiver = _receiver_normal(
            (1.0, 0.0, 0.0),
            (0.0, 1.0, 0.0),
            (0.0, 0.0, 1.0),
        )
        self.assertLess(_dot(wall_receiver, up), cutoff)

    # unittest가 발견해 실행하는 계약 검사다. renderer에서 'DXGI_FORMAT_R16G16B16A16_UNORM'의 존재를 확인한다.
    def test_target_normal_is_encoded_lighting_normal_not_receiver_plane(self) -> None:
        renderer = RENDERER.read_text(encoding="utf-8-sig")
        self.assertIn('TEXT("Target_Normal")', renderer)
        self.assertIn("DXGI_FORMAT_R16G16B16A16_UNORM", renderer)
        # Follow the explicit include chain so an orphaned function cannot satisfy the contract.
        for stem, function in (
            ("Shader_VtxMeshBinary", "PS_MAIN"),
            ("Shader_VtxAnimMeshBinary", "Evaluate_Material"),
        ):
            shader_root = ROOT / "Client/Bin/ShaderFiles"
            owner = (shader_root / f"{stem}.hlsl").read_text(encoding="utf-8-sig")
            interface = (shader_root / f"{stem}_Interface.hlsli").read_text(encoding="utf-8-sig")
            self.assertIn(f'#include "{stem}_Interface.hlsli"', owner)
            self.assertIn(f'#include "{stem}_Passes.hlsli"', owner)
            self.assertIn(f'#include "{stem}/{function}.hlsli"', interface)
        for writer_path in GBUFFER_WRITERS:
            with self.subTest(writer=writer_path.name):
                writer = writer_path.read_text(encoding="utf-8-sig")
                self.assertRegex(
                    writer,
                    re.compile(
                        r"(?:output|Out)\.vNormal\s*=.*?"
                        r"\*\s*0\.5f\)?\s*\+\s*0\.5f",
                        re.DOTALL,
                    ),
                )
        map_writer = GBUFFER_WRITERS[1].read_text(encoding="utf-8-sig")
        self.assertIn("g_HasNormalTexture", map_writer)
        self.assertIn("tangentNormal", map_writer)
        self.assertIn("normal * 0.5f + 0.5f", map_writer)

    # unittest가 발견해 실행하는 계약 검사다. shader에서 'Resolve_DecalReceiverNormalV1'의 부재를 확인한다.
    def test_v2_receiver_rule_is_not_changed_by_the_v1_fix(self) -> None:
        shader = V2_SHADER.read_text(encoding="utf-8-sig")
        self.assertNotIn("Resolve_DecalReceiverNormalV1", shader)
        self.assertIn(
            "g_NormalTexture.Sample(PointSampler, input.vTexcoord).xyz * 2.f - 1.f",
            shader,
        )
        self.assertIn(
            "clip(dot(normalize(sceneNormal), normalize(g_DecalUp))",
            shader,
        )


if __name__ == "__main__":
    unittest.main()
