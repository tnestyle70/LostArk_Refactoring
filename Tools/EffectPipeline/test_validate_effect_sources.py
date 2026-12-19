from __future__ import annotations

try:
    from Tools.EffectPipeline.effect_authoring_paths import resolve_effect_path
except ModuleNotFoundError:
    from effect_authoring_paths import resolve_effect_path

import hashlib
import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


MODULE_PATH = Path(__file__).with_name("validate_effect_sources.py")
SPEC = importlib.util.spec_from_file_location("validate_effect_sources", MODULE_PATH)
assert SPEC is not None and SPEC.loader is not None
MODULE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = MODULE
SPEC.loader.exec_module(MODULE)


class EffectSourceValidatorTests(unittest.TestCase):
    # unittest가 각 테스트 직전에 실행한다. 여기서 tempfile.TemporaryDirectory도 호출한다.
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / "Data/Effects/Authored").mkdir(parents=True)
        (self.root / "Data/Effects/ScreenOverlays").mkdir(parents=True)
        (self.root / "Client/Private").mkdir(parents=True)
        (self.root / "Tools/EffectPipeline").mkdir(parents=True)
        self.effect_id = "effect.test.source"
        self.row = {
            "effectAssetId": self.effect_id,
            "payloadKind": MODULE.DIRECT_KIND,
            "authoringPath": f"Effects/Authored/{self.effect_id}.effect.json",
        }
        self._write_catalog([self.row])
        self._write_audition_catalog([])
        self._write_source(self.effect_id)
        self._write_consumers()

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_authored_module_override_ownership_is_optional_and_typed(self) -> None:
        source = {"version": 13, "elements": [{"sourceRecipe": {"enabled": True}}]}
        MODULE._validate_authored_module_overrides(source, "fixture")
        recipe = source["elements"][0]["sourceRecipe"]
        for flag in (False, True):
            recipe["authoredModuleOverrides"] = flag
            MODULE._validate_authored_module_overrides(source, "fixture")
        for flag in (0, 1, "true", None):
            recipe["authoredModuleOverrides"] = flag
            with self.assertRaisesRegex(MODULE.ContractError, "must be a boolean"):
                MODULE._validate_authored_module_overrides(source, "fixture")
        recipe["authoredModuleOverrides"] = True
        source["version"] = 14
        with self.assertRaisesRegex(MODULE.ContractError, "portable authored"):
            MODULE._validate_authored_module_overrides(source, "fixture")

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_element_display_name_uses_utf8_byte_boundary(self) -> None:
        for version in (6, 13, 14, 15):
            for name in ("a" * 64, "가" * 21 + "a", "😀" * 16, "\u00a0"):
                with self.subTest(version=version, name=name):
                    MODULE.validate_element_display_names({
                        "version": version, "displayName": "document label " * 10,
                        "elements": [{"id": "element.one", "displayName": name}],
                    }, "fixture")
            for name in ("a" * 65, "가" * 21 + "ab", "😀" * 16 + "a", "", " \t\r\n\v\f"):
                with self.subTest(version=version, name=name):
                    with self.assertRaisesRegex(MODULE.ContractError, "1-64 UTF-8 bytes"):
                        MODULE.validate_element_display_names({
                            "version": version,
                            "elements": [{"id": "element.one", "displayName": name}],
                        }, "fixture")

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_element_display_name_requires_string_in_current_versions(self) -> None:
        for value in (None, False, 7, [], {}):
            with self.subTest(value=value):
                with self.assertRaisesRegex(MODULE.ContractError, "displayName must be a string"):
                    MODULE.validate_element_display_names({
                        "version": 13, "elements": [{"id": "element.one", "displayName": value}],
                    }, "fixture")
        with self.assertRaisesRegex(MODULE.ContractError, "displayName must be a string"):
            MODULE.validate_element_display_names({"version": 15, "elements": [{"id": "element.one"}]}, "fixture")
        with self.assertRaisesRegex(MODULE.ContractError, "valid UTF-8"):
            MODULE.validate_element_display_names({
                "version": 13, "elements": [{"displayName": "\ud800"}],
            }, "fixture")

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_legacy_element_name_comes_from_id(self) -> None:
        for version in (3, 4, 5):
            MODULE.validate_element_display_names({
                "version": version, "elements": [{"id": "a" * 64, "displayName": None}],
            }, "legacy")
            with self.assertRaisesRegex(MODULE.ContractError, "1-64 UTF-8 bytes"):
                MODULE.validate_element_display_names({
                    "version": version, "elements": [{"id": "a" * 65, "displayName": "short"}],
                }, "legacy")

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_repository_validation_rejects_overlong_element_label(self) -> None:
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        source["elements"] = [{"id": "element.one", "displayName": "가" * 22}]
        self._write_json(path, source)
        with self.assertRaisesRegex(MODULE.ContractError, "element.one.*66 bytes"):
            MODULE.validate_repository(self.root)

    # unittest가 각 테스트 종료 후에 실행한다. 여기서 self.temporary.cleanup도 호출한다.
    def tearDown(self) -> None:
        self.temporary.cleanup()

    # 대표 호출 위치 · EffectSourceValidatorTests._write_source
    # path 경로에 텍스트를 기록한다.
    def _write_json(self, path: Path, value: object) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(value, ensure_ascii=False), encoding="utf-8")

    # 대표 호출 위치 · EffectSourceValidatorTests.setUp
    # 수신한 행들로 형식 버전 1의 제품 이펙트 카탈로그를 테스트 저장소의 실제 상대 경로에 기록한다.
    def _write_catalog(self, rows: list[dict[str, object]]) -> None:
        self._write_json(
            self.root / "Data/Effects/EffectCatalog.json",
            {"formatVersion": 1, "effects": rows},
        )

    # 대표 호출 위치 · EffectSourceValidatorTests.setUp
    # 전달받은 행들로 테스트 저장소에 별도 오디션 카탈로그를 만들어 제품 목록과 독립된 조회 경로를 검증한다.
    def _write_audition_catalog(self, rows: list[dict[str, object]]) -> None:
        self._write_json(
            self.root / "Data/Effects/EffectTestCatalog.json",
            {"formatVersion": 1, "effects": rows},
        )

    # 대표 호출 위치 · EffectSourceValidatorTests.setUp
    # 지정한 파일명 아래 빈 모델 큐·요소를 갖는 버전 13 저작 문서를 만든다. document_id를 주면 파일명과 내부 에셋 ID를 다르게 시험할 수 있다.
    def _write_source(self, effect_id: str, *, document_id: str | None = None) -> None:
        self._write_json(
            resolve_effect_path(self.root / f"Data/Effects/Authored/{effect_id}.effect.json"),
            {
                "schema": "lostark.effect-authoring",
                "version": 13,
                "effectAssetId": document_id or effect_id,
                "displayName": effect_id,
                "particleSystem": {},
                "modelCues": [],
                "elements": [],
            },
        )

    # 대표 호출 위치 · EffectSourceValidatorTests.test_test_source_must_be_an_ordinary_product_row
    # source_path 경로에서 바이트를 읽어 입력으로 사용한다.
    def _audition_row(
        self,
        effect_id: str,
        *,
        source_effect_id: str | None = None,
        source_hash: str | None = None,
    ) -> dict[str, object]:
        source_effect_id = source_effect_id or self.effect_id
        source_path = (
            resolve_effect_path(self.root
            / f"Data/Effects/Authored/{source_effect_id}.effect.json")
        )
        if source_hash is None:
            source_hash = hashlib.sha256(source_path.read_bytes()).hexdigest()
        return {
            "effectAssetId": effect_id,
            "payloadKind": MODULE.DIRECT_KIND,
            "authoringPath": f"Effects/Authored/{effect_id}.effect.json",
            "runtimeAdmission": "REGISTRY_BOUND_AUDITION_ONLY",
            "fidelityClass": "PROJECT_TUNED_APPROX",
            "sourceEffectAssetId": source_effect_id,
            "sourceDocumentRawSha256": source_hash,
        }

    # 대표 호출 위치 · EffectSourceValidatorTests.test_dds_magic_is_required
    # path 경로에서 텍스트를 읽어 입력으로 사용한다.
    def _set_source_resource(self, resource_id: str, *, model: bool = False) -> None:
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        if model:
            source["modelCues"] = [{"modelAssetId": resource_id}]
        else:
            source["elements"] = [{"displayName": "Resource fixture", "resources": [{"assetId": resource_id}]}]
        self._write_json(path, source)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_native_particle_options_validate_without_source_fallback(self) -> None:
        element = {
            "id": "manual.hand.fire",
            "kind": "particle",
            "material": {"templateId": "effect.standard"},
            "resources": [],
            "detail": {
                "uv": {"tileColumns": 4, "tileRows": 4},
                "particle": {
                    "billboard": True,
                    "drag": 1,
                    "rotationRangeDegrees": [0, 0],
                    "spinRangeDegreesPerSecond": [55, 65],
                    "subUVOverLife": True,
                    "initialVelocity": {"mode": "cone", "speed": [0.2, 0.5], "uniformSolidAngle": True},
                },
            },
        }
        source = {"elements": [element]}
        MODULE._validate_native_sprite_particle_options(source, "fixture")
        cases = [
            ("negative-drag", lambda e: e["detail"]["particle"].update(drag=-1)),
            ("nonfinite-drag", lambda e: e["detail"]["particle"].update(drag=float("nan"))),
            ("inverted-spin", lambda e: e["detail"]["particle"].update(spinRangeDegreesPerSecond=[65, 55])),
            ("boolean-rotation", lambda e: e["detail"]["particle"].update(rotationRangeDegrees=[False, 1])),
            ("numeric-life-uv", lambda e: e["detail"]["particle"].update(subUVOverLife=1)),
            ("source-recipe", lambda e: e.update(sourceRecipe={"enabled": True})),
            ("typed-material", lambda e: e["material"].update(execution={"enabled": True})),
            ("non-billboard", lambda e: e["detail"]["particle"].update(billboard=False)),
            ("emitter-clock", lambda e: e["detail"]["uv"].update(sequence=True)),
            ("no-atlas", lambda e: e["detail"]["uv"].update(tileColumns=1, tileRows=1)),
            ("non-cone", lambda e: e["detail"]["particle"]["initialVelocity"].update(mode="outward")),
            ("invalid-cone-angle", lambda e: e["detail"]["particle"]["initialVelocity"].update(coneAngleDegrees=181)),
            ("malformed-material", lambda e: e.update(material=[])),
            ("malformed-resources", lambda e: e.update(resources={})),
        ]
        for label, mutate in cases:
            with self.subTest(label=label):
                candidate = json.loads(json.dumps(element))
                mutate(candidate)
                with self.assertRaises(MODULE.ContractError):
                    MODULE._validate_native_sprite_particle_options({"elements": [candidate]}, "fixture")

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 MODULE._validate_native_sprite_particle_options 호출 경로를 검사한다.
    def test_native_particle_defaults_do_not_reject_existing_source_rows(self) -> None:
        MODULE._validate_native_sprite_particle_options({"elements": [{
            "kind": "particle",
            "sourceRecipe": {"enabled": True},
            "detail": {"particle": {
                "drag": 0, "rotationRangeDegrees": [0, 0],
                "spinRangeDegreesPerSecond": [0, 0], "subUVOverLife": False,
                "initialVelocity": {"uniformSolidAngle": False},
            }},
        }]}, "legacy")

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 path.read_text 호출 경로를 검사한다.
    def test_material_color_space_omission_false_and_true_are_compatible(self) -> None:
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        for flag in (None, False, True):
            with self.subTest(flag=flag):
                material = {"templateId": "effect.standard"}
                if flag is not None:
                    material["colorTexturesSRGB"] = flag
                source["elements"] = [{"displayName": "Material fixture", "material": material}]
                self._write_json(path, source)
                self.assertEqual(MODULE.validate_repository(self.root).direct_source_count, 1)
        MODULE._validate_authored_material_color_space({"elements": [{
            "material": {
                "templateId": "effect.source_material",
                "colorTexturesSRGB": False,
                "sourceProfile": {"enabled": True},
                "execution": {"enabled": True, "failClosed": True},
            },
            "sourceRecipe": {"enabled": True},
        }]}, "legacy")

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_material_color_space_presence_requires_boolean(self) -> None:
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        for invalid in (None, 0, 1, "true", [], {}):
            with self.subTest(value=invalid):
                source["elements"] = [{"displayName": "Material fixture", "material": {
                    "templateId": "effect.standard", "colorTexturesSRGB": invalid,
                }}]
                self._write_json(path, source)
                with self.assertRaisesRegex(MODULE.ContractError, "colorTexturesSRGB must be a boolean"):
                    MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_material_color_space_true_rejects_source_owned_execution(self) -> None:
        element = {"material": {"templateId": "effect.standard", "colorTexturesSRGB": True}}
        cases = (
            ("source-template", lambda e: e["material"].update(templateId="effect.source_material")),
            ("typed-template", lambda e: e["material"].update(templateId="effect.standard_color_v1")),
            ("missing-template", lambda e: e["material"].pop("templateId")),
            ("source-profile", lambda e: e["material"].update(sourceProfile={"enabled": True})),
            ("source-recipe", lambda e: e.update(sourceRecipe={"enabled": True})),
            ("execution-enabled", lambda e: e["material"].update(execution={"enabled": True})),
            ("execution-fail-closed", lambda e: e["material"].update(execution={"failClosed": True})),
            ("malformed-profile", lambda e: e["material"].update(sourceProfile=None)),
            ("malformed-recipe", lambda e: e.update(sourceRecipe=[])),
            ("malformed-execution", lambda e: e["material"].update(execution="disabled")),
        )
        for label, mutate in cases:
            with self.subTest(label=label):
                candidate = json.loads(json.dumps(element))
                mutate(candidate)
                with self.assertRaisesRegex(MODULE.ContractError, "ordinary authored standard material"):
                    MODULE._validate_authored_material_color_space({"elements": [candidate]}, "fixture")

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 MODULE._validate_attachment_orientations 호출 경로를 검사한다.
    def test_owner_yaw_attachment_allows_shared_pair_and_default_bone(self) -> None:
        attachment = {
            "enabled": True, "follow": True, "orientation": "owner_yaw",
            "sourceAnchorSlotId": "bip001-l-hand", "runtimeAnchorSlotId": "manual.hand",
            "runtimeBoneName": "bip001-l-hand",
            "socketLocalTransform": {"position": [0, 0, 0], "rotationDegrees": [0, 0, 0], "scale": [1, 1, 1]},
        }
        source = {"version": 13, "elements": [
            {"id": "manual.hand.fire", "actionCueAttachment": attachment},
            {"id": "manual.hand.smoke", "actionCueAttachment": json.loads(json.dumps(attachment))},
        ]}
        MODULE._validate_attachment_orientations(source, "fixture")
        for element in source["elements"]:
            element["actionCueAttachment"].pop("orientation")
        MODULE._validate_attachment_orientations(source, "legacy")

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_owner_yaw_attachment_rejects_wrong_mode_and_conflicting_shared_id(self) -> None:
        attachment = {
            "enabled": True, "follow": True, "orientation": "owner_yaw",
            "sourceAnchorSlotId": "bip001-l-hand", "runtimeAnchorSlotId": "manual.hand",
            "runtimeBoneName": "bip001-l-hand",
            "socketLocalTransform": {"position": [0, 0, 0], "rotationDegrees": [0, 0, 0], "scale": [1, 1, 1]},
        }
        element = {"id": "manual.hand.fire", "actionCueAttachment": attachment}
        cases = [
            ("unknown", lambda s: s["elements"][0]["actionCueAttachment"].update(orientation="camera")),
            ("non-string", lambda s: s["elements"][0]["actionCueAttachment"].update(orientation=1)),
            ("disabled", lambda s: s["elements"][0]["actionCueAttachment"].update(enabled=False)),
            ("snapshot", lambda s: s["elements"][0]["actionCueAttachment"].update(follow=False)),
            ("source-version", lambda s: s.update(version=14)),
            ("source-recipe", lambda s: s["elements"][0].update(sourceRecipe={"enabled": True})),
            ("runtime-carrier", lambda s: s["elements"][0].update(runtimeCarrier={"kind": "cascadeRibbonV1"})),
            ("conflicting-bone", lambda s: s["elements"][1]["actionCueAttachment"].update(runtimeBoneName="bip001-r-hand")),
            ("conflicting-orientation", lambda s: s["elements"][1]["actionCueAttachment"].update(orientation="bone")),
            ("conflicting-socket", lambda s: s["elements"][1]["actionCueAttachment"]["socketLocalTransform"].update(position=[0, 1, 0])),
        ]
        baseline = {"version": 13, "elements": [element, json.loads(json.dumps(element))]}
        baseline["elements"][1]["id"] = "manual.hand.smoke"
        for label, mutate in cases:
            with self.subTest(label=label):
                candidate = json.loads(json.dumps(baseline))
                mutate(candidate)
                with self.assertRaises(MODULE.ContractError):
                    MODULE._validate_attachment_orientations(candidate, "fixture")
                MODULE._validate_attachment_orientations(baseline, "unchanged baseline")

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_camera_view_attachment_preserves_native_recipe_and_shared_camera_slot(self) -> None:
        attachment = {
            "enabled": True, "follow": True, "orientation": "camera_view",
            "sourceAnchorSlotId": "source.camera.01", "runtimeAnchorSlotId": "camera.01",
            "runtimeBoneName": "",
            "socketLocalTransform": {"position": [0, 0, 0.5], "rotationDegrees": [0, 180, 0], "scale": [1, 1, 1]},
        }
        element = {"id": "camera.one", "actionCueAttachment": attachment, "sourceRecipe": {"enabled": True}}
        baseline = {"version": 13, "elements": [element, json.loads(json.dumps(element))]}
        baseline["elements"][1]["id"] = "camera.two"
        MODULE._validate_attachment_orientations(baseline, "camera fixture")
        for field, value in (("enabled", False), ("follow", False), ("runtimeBoneName", "root"),
                             ("sourceAnchorSlotId", ""), ("runtimeAnchorSlotId", "")):
            with self.subTest(field=field):
                candidate = json.loads(json.dumps(baseline))
                candidate["elements"][0]["actionCueAttachment"][field] = value
                with self.assertRaises(MODULE.ContractError):
                    MODULE._validate_attachment_orientations(candidate, "invalid camera fixture")
                MODULE._validate_attachment_orientations(baseline, "preserved camera fixture")
        candidate = json.loads(json.dumps(baseline))
        candidate["elements"][1]["actionCueAttachment"]["socketLocalTransform"]["position"][2] = 0.6
        with self.assertRaisesRegex(MODULE.ContractError, "conflicting"):
            MODULE._validate_attachment_orientations(candidate, "conflicting camera fixture")

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_repository_validation_consumes_attachment_orientation(self) -> None:
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        source["elements"] = [{"displayName": "Attachment fixture", "actionCueAttachment": {"orientation": "unknown"}}]
        self._write_json(path, source)
        with self.assertRaisesRegex(MODULE.ContractError, "attachment orientation"):
            MODULE.validate_repository(self.root)

    # 호출 위치 · EffectSourceValidatorTests.test_tracked_source_and_overlay_resource_closure_is_reported
    # 제품 카탈로그 행에 화면 오버레이 경로를 연결하고 resource_id를 텍스처로 참조하는 오버레이 문서를 같은 테스트 저장소에 쓴다.
    def _write_overlay(self, resource_id: str) -> None:
        self.row["screenOverlayPresentationPath"] = (
            f"Effects/ScreenOverlays/{self.effect_id}.screen-overlay.json"
        )
        self._write_catalog([self.row])
        self._write_json(
            self.root
            / f"Data/Effects/ScreenOverlays/{self.effect_id}.screen-overlay.json",
            {
                "schema": "lostark.effect-screen-overlay",
                "formatVersion": 1,
                "presentationId": f"{self.effect_id}.screen-overlay",
                "overlays": [{"textureAssetId": resource_id}],
            },
        )

    # 대표 호출 위치 · EffectSourceValidatorTests.test_dds_magic_is_required
    # path 경로에 바이트를 기록한다.
    def _write_resource(self, resource_id: str, payload: bytes) -> Path:
        path = self.root / "Client/Bin/Resources" / Path(resource_id)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(payload)
        return path

    # 대표 호출 위치 · EffectSourceValidatorTests._initialize_git
    # 외부 프로그램을 실행한다. 명령과 인자는 ['git', '-C', str(self.root), *args]에서 가져온다.
    def _git(self, *args: str) -> None:
        completed = subprocess.run(
            ["git", "-C", str(self.root), *args],
            check=False,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        self.assertEqual(completed.returncode, 0, completed.stderr)

    # 호출 위치 · EffectSourceValidatorTests._stage_index_blob
    # 외부 프로그램을 실행한다. 명령과 인자는 ['git', '-C', str(self.root), *args]에서 가져온다.
    def _git_bytes(self, *args: str, input_bytes: bytes) -> bytes:
        completed = subprocess.run(
            ["git", "-C", str(self.root), *args],
            check=False,
            input=input_bytes,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self.assertEqual(
            completed.returncode,
            0,
            completed.stderr.decode("utf-8", errors="replace"),
        )
        return completed.stdout

    # 대표 호출 위치 · EffectSourceValidatorTests.test_dds_magic_is_required
    # path 경로에 텍스트를 기록한다.
    def _initialize_git(self, attributes: str | None = None) -> None:
        self._git("init", "--quiet")
        if attributes is not None:
            path = self.root / ".gitattributes"
            path.write_text(attributes, encoding="utf-8", newline="\n")
            self._git("add", "--", ".gitattributes")

    # 대표 호출 위치 · EffectSourceValidatorTests._stage_lfs_resource
    # payload 바이트를 Git 객체로 저장하고 대상 경로의 인덱스 엔트리를 해당 객체로 지정해 작업 파일과 별개의 스테이징 상태를 시험한다.
    def _stage_index_blob(self, path: Path, payload: bytes) -> None:
        object_id = self._git_bytes(
            "hash-object", "-w", "--stdin", input_bytes=payload
        ).decode("ascii").strip()
        relative = path.relative_to(self.root).as_posix()
        self._git(
            "update-index",
            "--add",
            "--cacheinfo",
            f"100644,{object_id},{relative}",
        )

    # 대표 호출 위치 · EffectSourceValidatorTests._stage_lfs_resource
    # payload 바이트로 SHA-256 계산을 시작한다.
    @staticmethod
    def _lfs_pointer(payload: bytes) -> bytes:
        return (
            b"version https://git-lfs.github.com/spec/v1\n"
            + b"oid sha256:"
            + hashlib.sha256(payload).hexdigest().encode("ascii")
            + b"\nsize "
            + str(len(payload)).encode("ascii")
            + b"\n"
        )

    # 대표 호출 위치 · EffectSourceValidatorTests.test_dds_magic_is_required
    # 전달받은 path 값을 self._stage_index_blob 호출에 넘겨 하위 처리를 수행한다.
    def _stage_lfs_resource(self, path: Path, payload: bytes) -> None:
        self._stage_index_blob(path, self._lfs_pointer(payload))

    # 대표 호출 위치 · EffectSourceValidatorTests._write_v15_baked_history
    # 제한된 Cascade 리본 캐리어, 원본 리본 모듈과 빈 재생 확장을 포함하는 버전 15 이펙트 문서를 테스트 저장소에 쓴다.
    def _write_v15_source(self, effect_id: str) -> None:
        self._write_json(
            resolve_effect_path(self.root / f"Data/Effects/Authored/{effect_id}.effect.json"),
            {
                "schema": "lostark.effect-authoring",
                "version": 15,
                "effectAssetId": effect_id,
                "displayName": effect_id,
                "particleSystem": {},
                "modelCues": [],
                "runtimeExtensions": {
                    "formatVersion": 1,
                    "bakedEdgeHistories": [],
                },
                "elements": [
                    {
                        "id": "source.ribbon.1",
                        "displayName": "Ribbon fixture",
                        "visible": True,
                        "kind": "trail",
                        "runtimeCarrier": {
                            "formatVersion": 1,
                            "kind": "cascadeRibbonV1",
                            "admission": "bounded",
                            "typeDataModuleStableId": "Source:Ribbon@1",
                        },
                        "sourceRecipe": {
                            "enabled": True,
                            "modules": [
                                {
                                    "stableId": "Source:Ribbon@1",
                                    "className": "ParticleModuleTypeDataRibbon",
                                }
                            ],
                        },
                    }
                ],
            },
        )

    # 대표 호출 위치 · EffectSourceValidatorTests.setUp
    # (self.root / 'Client/Private/Loading_EffectCatalog.cpp')에 텍스트 결과를 기록한다.
    def _write_consumers(self, *, forbidden: str = "") -> None:
        (self.root / "Client/Private/Loading_EffectCatalog.cpp").write_text(
            "bool_t Client::CEffectCatalog::Load(std::string& s) { "
            f"{forbidden} return true; }}\n"
            "bool_t Client::CEffectCatalog::Stage_DebugDirectAuthoredReplacement() { return true; }\n",
            encoding="utf-8",
        )
        (self.root / "Client/Private/Effect_Tool.cpp").write_text(
            "Data/Effects/Authored is canonical\n", encoding="utf-8"
        )

    # 대표 호출 위치 · EffectSourceValidatorTests.test_declared_draft_source_is_accepted
    # 전달한 바인딩을 발탄 보스 아키타입에 연결해 형식 버전 1의 패턴 이펙트 저작 초안을 테스트 경로에 저장한다.
    def _write_valtan_draft(self, bindings: list[dict[str, object]]) -> None:
        self._write_json(
            self.root / MODULE.VALTAN_DRAFT_PATH,
            {
                "schema": "lostark.valtan-pattern-authoring-effects",
                "formatVersion": 1,
                "bossArchetypeId": "BOSS_VALTAN",
                "bindings": bindings,
            },
        )

    # 대표 호출 위치 · EffectSourceValidatorTests.test_product_reference_cannot_target_an_test_row
    # path 경로에 텍스트를 기록한다.
    def _write_runtime_reachability_contract(self, effect_id: str) -> None:
        for relative in MODULE.PLAYER_EFFECT_EVENT_PATHS:
            path = self.root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(
                f'"clip" EFFECT startms=0 payload="{effect_id}" effectref=asset\n',
                encoding="utf-8",
            )
        self._write_json(
            self.root / MODULE.VALTAN_CUE_PATH,
            {
                "schema": "lostark.valtan-pattern-effect-cues",
                "formatVersion": 4,
                "ownerArchetypeId": "BOSS_VALTAN",
                "cues": [],
            },
        )
        self._write_json(
            self.root / MODULE.VALTAN_BOSS_CATALOG_PATH,
            {
                "schema": "lostark.boss-catalog",
                "formatVersion": 5,
                "bosses": [
                    {"archetypeId": "BOSS_VALTAN", "combatObjectVisuals": []}
                ],
            },
        )
        self._write_json(
            self.root / MODULE.VALTAN_V1_ALIAS_PATH,
            {
                "schema": "lostark.valtan-pattern-effect-v1-aliases",
                "formatVersion": 1,
                "ownerArchetypeId": "BOSS_VALTAN",
                "aliases": [],
            },
        )

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_product_catalog_schema_and_integer_version(self) -> None:
        catalog = self.root / "Data/Effects/EffectCatalog.json"
        header = {"schema": "lostark.effect-catalog", "formatVersion": 1, "effects": [self.row]}
        self._write_json(catalog, header)
        self.assertEqual(MODULE.validate_repository(self.root).direct_source_count, 1)
        for change in ({"schema": "other.catalog"}, {"formatVersion": 1.0}, {"formatVersion": True}):
            with self.subTest(change=change):
                self._write_json(catalog, {**header, **change})
                with self.assertRaises(MODULE.ContractError):
                    MODULE.validate_repository(self.root)
        self._write_catalog([self.row])
        self._write_json(self.root / "Data/Effects/EffectTestCatalog.json", {**header, "effects": []})
        with self.assertRaises(MODULE.ContractError):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. report.direct_source_count의 기댓값은 1이다.
    def test_positive_is_read_only_and_reports_unbound_references(self) -> None:
        self._write_source("effect.reference.baseline")
        report = MODULE.validate_repository(self.root)
        self.assertEqual(report.direct_source_count, 1)
        self.assertEqual(report.unbound_reference_count, 1)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_empty_draft_contract_rejects_orphaned_authored_source(self) -> None:
        self._write_valtan_draft([])
        self._write_source("effect.test.orphan")
        with self.assertRaisesRegex(MODULE.ContractError, "no Product or draft owner"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. report.unbound_reference_count의 기댓값은 1이다.
    def test_declared_draft_source_is_accepted(self) -> None:
        draft_id = "effect.test.draft"
        self._write_source(draft_id)
        self._write_valtan_draft(
            [
                {
                    "patternId": "VALTAN_TEST_DRAFT",
                    "effectAssetId": draft_id,
                    "authoringPath": f"Effects/Authored/{draft_id}.effect.json",
                    "state": "DRAFT_ATTACHED",
                }
            ]
        )
        report = MODULE.validate_repository(self.root)
        self.assertEqual(report.unbound_reference_count, 1)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 MODULE._editor_recovery_ids 호출 경로를 검사한다.
    def test_editor_recovery_requires_exact_ordinary_player_sibling(self) -> None:
        self._write_json(self.root / MODULE.PLAYER_SKILLS_PATH, {"skills": [
            {"characterClass": "DIMENSIONMASTER", "skillId": 2050010},
            {"characterClass": "DIMENSIONMASTER", "skillId": 2050100},
        ]})
        q = "effect.dimensionmaster.skill.2050100"
        ba = "effect.dimensionmaster.skill.2050010.ba0"
        product = {q + ".unified", ba + ".restore"}
        valid = {q + ".restore", q + ".full.restore", q + ".tuning.restore",
                 ba + ".full.restore"}
        invalid = {q + ".wrong.tuning.restore", "effect.dimensionmaster.skill.99999.full.restore",
                   "effect.valtan.skill.2050100.full.restore"}
        self.assertEqual(MODULE._editor_recovery_ids(self.root, valid | invalid, product), valid)
        self.assertEqual(MODULE._editor_recovery_ids(self.root, valid, set()), set())

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_player_skill_effect_must_resolve_to_product_catalog(self) -> None:
        self._write_json(
            self.root / MODULE.PLAYER_SKILLS_PATH,
            {"skills": [{"effectId": "effect.test.retired"}]},
        )
        with self.assertRaisesRegex(MODULE.ContractError, "PlayerSkills Effect references"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_product_catalog_must_equal_runtime_reachability_set(self) -> None:
        self._write_runtime_reachability_contract(self.effect_id)
        self._write_valtan_draft([])
        self.assertEqual(MODULE.validate_repository(self.root).direct_source_count, 1)

        unused_id = "effect.test.unused"
        unused_row = {
            "effectAssetId": unused_id,
            "payloadKind": MODULE.DIRECT_KIND,
            "authoringPath": f"Effects/Authored/{unused_id}.effect.json",
        }
        self._write_source(unused_id)
        self._write_catalog([self.row, unused_row])
        with self.assertRaisesRegex(MODULE.ContractError, "no runtime consumer"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. report.direct_source_count의 기댓값은 2이다.
    def test_unbound_test_row_is_excluded_from_product_reachability(self) -> None:
        audition_id = "effect.test.audition.unified"
        self._write_source(audition_id)
        self._write_audition_catalog([self._audition_row(audition_id)])
        self._write_runtime_reachability_contract(self.effect_id)
        self._write_valtan_draft([])

        report = MODULE.validate_repository(self.root)

        self.assertEqual(report.direct_source_count, 2)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_test_source_must_be_an_ordinary_product_row(self) -> None:
        source_audition_id = "effect.test.source-audition.unified"
        target_audition_id = "effect.test.target-audition.unified"
        self._write_source(source_audition_id)
        self._write_source(target_audition_id)
        source_row = self._audition_row(source_audition_id)
        target_row = self._audition_row(
            target_audition_id,
            source_effect_id=source_audition_id,
        )
        self._write_audition_catalog([source_row, target_row])

        with self.assertRaisesRegex(
            MODULE.ContractError, "source is not an ordinary Product row"
        ):
            MODULE.validate_repository(self.root)

    def test_legacy_catalog_is_read_only_when_current_is_absent(self) -> None:
        canonical = self.root / "Data/Effects/EffectTestCatalog.json"
        legacy = canonical.with_name("EffectAuditionCatalog.json")
        canonical.rename(legacy)
        self.assertEqual(MODULE.validate_repository(self.root).direct_source_count, 1)

        canonical.write_bytes(legacy.read_bytes())
        legacy.write_bytes(b"{")
        self.assertEqual(MODULE.validate_repository(self.root).direct_source_count, 1)

    def test_invalid_current_catalog_is_reported_with_valid_legacy_present(self) -> None:
        canonical = self.root / "Data/Effects/EffectTestCatalog.json"
        legacy = canonical.with_name("EffectAuditionCatalog.json")
        legacy.write_bytes(canonical.read_bytes())
        canonical.write_bytes(b"{")
        with self.assertRaisesRegex(MODULE.ContractError, r"invalid UTF-8 JSON: .*EffectTestCatalog\.json"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_test_source_hash_must_match_current_raw_document(self) -> None:
        audition_id = "effect.test.audition.unified"
        self._write_source(audition_id)
        canonical = self.root / "Data/Effects/EffectTestCatalog.json"
        canonical.with_name("EffectAuditionCatalog.json").write_bytes(canonical.read_bytes())
        row = self._audition_row(audition_id, source_hash="0" * 64)
        self._write_audition_catalog([row])

        with self.assertRaisesRegex(
            MODULE.ContractError, "source hash mismatches current source document"
        ):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_product_reference_cannot_target_an_test_row(self) -> None:
        audition_id = "effect.test.audition.unified"
        self._write_source(audition_id)
        self._write_audition_catalog([self._audition_row(audition_id)])
        self._write_runtime_reachability_contract(audition_id)
        self._write_valtan_draft([])

        with self.assertRaisesRegex(
            MODULE.ContractError, "runtime Effect references are missing from catalog"
        ):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_runtime_effect_reference_must_resolve_to_product_catalog(self) -> None:
        self._write_runtime_reachability_contract("effect.test.missing")
        self._write_valtan_draft([])
        with self.assertRaisesRegex(MODULE.ContractError, "missing from catalog"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_duplicate_id_is_rejected(self) -> None:
        self._write_catalog([self.row, dict(self.row)])
        with self.assertRaisesRegex(MODULE.ContractError, "duplicate direct Effect ID"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_authored_path_cannot_escape_its_root(self) -> None:
        self._write_catalog([{**self.row, "authoringPath": "Effects/Authored/../other.effect.json"}])
        with self.assertRaisesRegex(MODULE.ContractError, "invalid Effect filename"):
            MODULE.validate_repository(self.root)

    def test_named_source_keeps_its_document_id(self) -> None:
        named_path = "Effects/Authored/effect.test.spark.effect.json"
        source = self.root / "Data" / self.row["authoringPath"]
        target = self.root / "Data" / named_path
        source.rename(target)
        self._write_catalog([{**self.row, "authoringPath": named_path}])
        MODULE.validate_repository(self.root)
        document = json.loads(target.read_text(encoding="utf-8"))
        document["effectAssetId"] = "effect.test.wrong"
        target.write_text(json.dumps(document), encoding="utf-8")
        with self.assertRaisesRegex(MODULE.ContractError, "Effect ID mismatches"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_source_document_id_must_match(self) -> None:
        self._write_source(self.effect_id, document_id="effect.test.wrong")
        with self.assertRaisesRegex(MODULE.ContractError, "mismatches"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. report.direct_source_count의 기댓값은 1이다.
    def test_typed_v15_runtime_carrier_source_is_accepted(self) -> None:
        self._write_v15_source(self.effect_id)
        report = MODULE.validate_repository(self.root)
        self.assertEqual(report.direct_source_count, 1)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_v15_beam_carrier_matches_native_codec_kind_and_typedata(self) -> None:
        self._write_v15_source(self.effect_id)
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        element = source["elements"][0]
        element["runtimeCarrier"]["kind"] = "cascadeBeamV1"
        recipe = element["sourceRecipe"]
        recipe["rendererShape"] = "beam"
        recipe["modules"][0]["className"] = "Engine.ParticleModuleTypeDataBeam2"
        self._write_json(path, source)
        self.assertEqual(MODULE.validate_repository(self.root).direct_source_count, 1)
        for class_name in ("ParticleModuleTypeDataRibbon", "UnsupportedParticleModuleTypeDataBeam2"):
            with self.subTest(class_name=class_name):
                recipe["modules"][0]["className"] = class_name
                self._write_json(path, source)
                with self.assertRaisesRegex(MODULE.ContractError, "TypeData join is not unique"):
                    MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_v15_beam_carrier_rejects_wrong_shape_and_ambiguous_join(self) -> None:
        self._write_v15_source(self.effect_id)
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        element = source["elements"][0]
        element["runtimeCarrier"]["kind"] = "cascadeBeamV1"
        recipe = element["sourceRecipe"]
        recipe["modules"][0]["className"] = "ParticleModuleTypeDataBeam2"
        for shape in (None, "ribbon"):
            with self.subTest(shape=shape):
                recipe["rendererShape"] = shape
                self._write_json(path, source)
                with self.assertRaisesRegex(MODULE.ContractError, "Beam target shape is invalid"):
                    MODULE.validate_repository(self.root)
        recipe["rendererShape"] = "beam"
        module = dict(recipe["modules"][0])
        for modules in ([], [module, dict(module)]):
            with self.subTest(module_count=len(modules)):
                recipe["modules"] = modules
                self._write_json(path, source)
                with self.assertRaisesRegex(MODULE.ContractError, "TypeData join is not unique"):
                    MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 path.read_text 호출 경로를 검사한다.
    def test_v15_empty_runtime_extensions_do_not_require_a_carrier(self) -> None:
        self._write_v15_source(self.effect_id)
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        del source["elements"][0]["runtimeCarrier"]
        self._write_json(path, source)
        self.assertEqual(MODULE.validate_repository(self.root).direct_source_count, 1)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_v15_without_carriers_still_rejects_orphaned_history(self) -> None:
        self._write_v15_source(self.effect_id)
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        del source["elements"][0]["runtimeCarrier"]
        source["runtimeExtensions"]["bakedEdgeHistories"] = [{
            "historyId": "orphan.history",
            "coordinateBasis": "UE3_CM_X_Z_NEG_Y_TO_RUNTIME_METERS",
            "sourceEndTimeSeconds": 1.0,
            "playbackClampSeconds": 0.5,
            "samples": [{
                "relativeTimeSeconds": time,
                "firstEdgeUE3Cm": [0, 0, 0],
                "controlPointUE3Cm": [0, 0, 0],
                "secondEdgeUE3Cm": [0, 0, 0],
            } for time in (0.0, 1.0)],
        }]
        self._write_json(path, source)
        with self.assertRaisesRegex(MODULE.ContractError, "histories are orphaned"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_v15_runtime_carrier_requires_closed_history(self) -> None:
        self._write_v15_source(self.effect_id)
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        carrier = source["elements"][0]["runtimeCarrier"]
        carrier.clear()
        carrier.update(
            {
                "formatVersion": 1,
                "kind": "animationTrailBakedEdgeV1",
                "admission": "bounded",
                "historyId": "missing.history",
            }
        )
        source["elements"][0]["sourceRecipe"]["enabled"] = False
        self._write_json(path, source)
        with self.assertRaisesRegex(MODULE.ContractError, "history is missing"):
            MODULE.validate_repository(self.root)

    # 대표 호출 위치 · EffectSourceValidatorTests.test_v15_baked_history_accepts_clamp_at_last_sample
    # path 경로에서 텍스트를 읽어 입력으로 사용한다.
    def _write_v15_baked_history(
        self,
        *,
        sample_times: tuple[float, ...] = (0.0, 1.0),
        source_end: float = 1.0,
        clamp: float = 0.5,
    ) -> None:
        self._write_v15_source(self.effect_id)
        path = resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")
        source = json.loads(path.read_text(encoding="utf-8"))
        source["runtimeExtensions"]["bakedEdgeHistories"] = [{
            "historyId": "trail.fixture.history",
            "coordinateBasis": "UE3_CM_X_Z_NEG_Y_TO_RUNTIME_METERS",
            "sourceEndTimeSeconds": source_end,
            "playbackClampSeconds": clamp,
            "samples": [{
                "relativeTimeSeconds": time,
                "firstEdgeUE3Cm": [0, 0, 0],
                "controlPointUE3Cm": [0, 0, 0],
                "secondEdgeUE3Cm": [0, 0, 0],
            } for time in sample_times],
        }]
        source["elements"][0]["runtimeCarrier"] = {
            "formatVersion": 1,
            "kind": "animationTrailBakedEdgeV1",
            "admission": "bounded",
            "historyId": "trail.fixture.history",
        }
        source["elements"][0]["sourceRecipe"]["enabled"] = False
        self._write_json(path, source)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 MODULE.validate_repository 호출 경로를 검사한다.
    def test_v15_baked_history_accepts_clamp_at_last_sample(self) -> None:
        for source_end, clamp in ((1.0, 0.5), (1.0, 1.0),
                                  (0.16666650772094727, 0.16666650772094727)):
            with self.subTest(source_end=source_end, clamp=clamp):
                self._write_v15_baked_history(
                    sample_times=(0.0, source_end), source_end=source_end, clamp=clamp
                )
                self.assertEqual(MODULE.validate_repository(self.root).direct_source_count, 1)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 MODULE.validate_repository 호출 경로를 검사한다.
    def test_v15_baked_history_accepts_native_interval_tolerance(self) -> None:
        for sample_times in ((5.0e-7, 1.0), (0.0, 1.0 - 4.0e-5), (0.0, 1.0 + 4.0e-5)):
            with self.subTest(sample_times=sample_times):
                self._write_v15_baked_history(sample_times=sample_times, clamp=1.0)
                self.assertEqual(MODULE.validate_repository(self.root).direct_source_count, 1)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_v15_baked_history_rejects_invalid_interval_and_clamp(self) -> None:
        cases = (
            ((2.0e-6, 1.0), 0.5, "clamp/sample closure"),
            ((0.0, 1.0 - 1.0e-4), 0.5, "clamp/sample closure"),
            ((0.0, 1.0 + 6.0e-5), 0.5, "clamp/sample closure"),
            ((0.0, 1.0), 1.0 + 1.0e-5, "timing is invalid"),
            ((0.0, 1.0, 1.0), 0.5, "not strictly increasing"),
        )
        for sample_times, clamp, error in cases:
            with self.subTest(sample_times=sample_times, clamp=clamp):
                self._write_v15_baked_history(sample_times=sample_times, clamp=clamp)
                with self.assertRaisesRegex(MODULE.ContractError, error):
                    MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_retired_payload_kind_is_rejected(self) -> None:
        bad = dict(self.row)
        bad["payloadKind"] = "DIRECT_AUTHORED_DOCUMENT_V13"
        self._write_catalog([bad])
        with self.assertRaisesRegex(MODULE.ContractError, "retired Effect payloadKind"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_retired_runtime_artifact_directory_is_rejected(self) -> None:
        path = self.root / "Client/Bin/DataFiles/Effect/EffectCatalog.runtime.json"
        path.parent.mkdir(parents=True)
        path.write_text("{}", encoding="utf-8")
        with self.assertRaisesRegex(MODULE.ContractError, "retired Effect publish artifact"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_missing_catalog_source_is_rejected(self) -> None:
        (resolve_effect_path(self.root / f"Data/Effects/Authored/{self.effect_id}.effect.json")).unlink()
        with self.assertRaisesRegex(MODULE.ContractError, "missing or unreadable"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_retired_runtime_catalog_read_is_rejected(self) -> None:
        self._write_consumers(forbidden='auto p = "EffectCatalog.runtime.json";')
        with self.assertRaisesRegex(MODULE.ContractError, "retired runtime input"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_retired_sidecar_builder_is_rejected(self) -> None:
        (self.root / "Tools/EffectPipeline/stale_builder.py").write_text(
            'PATH = "Data/Effects/VisualPrograms/effect-visual-program-runtime.v1.json"\n',
            encoding="utf-8",
        )
        with self.assertRaisesRegex(MODULE.ContractError, "retired runtime input"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_missing_runtime_resource_is_rejected(self) -> None:
        self._set_source_resource("Effect/Test/missing.dds")
        with self.assertRaisesRegex(MODULE.ContractError, "resource files are missing"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. report.resource_file_count의 기댓값은 1이다.
    def test_external_runtime_resource_root_supports_lightweight_worktree(self) -> None:
        resource_id = "Effect/Test/shared.dds"
        self._set_source_resource(resource_id)
        with tempfile.TemporaryDirectory() as external_directory:
            external_root = Path(external_directory)
            resource_path = external_root / Path(resource_id)
            resource_path.parent.mkdir(parents=True)
            resource_path.write_bytes(b"DDS shared-worktree-resource")
            report = MODULE.validate_repository(
                self.root,
                resource_root=external_root,
                allow_local_resources=True,
            )
        self.assertEqual(report.resource_file_count, 1)
        self.assertGreater(report.resource_bytes, 4)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_unsafe_runtime_resource_id_is_rejected(self) -> None:
        self._set_source_resource("../outside.dds")
        with self.assertRaisesRegex(MODULE.ContractError, "unsafe Resources-relative"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. report.resource_file_count의 기댓값은 1이다.
    def test_drive_owned_runtime_resource_is_validated_in_git_worktree(self) -> None:
        resource_id = "Effect/Test/untracked.dds"
        self._set_source_resource(resource_id)
        self._write_resource(resource_id, b"DDS untracked")
        self._git("init", "--quiet")
        report = MODULE.validate_repository(self.root)
        self.assertEqual(report.resource_file_count, 1)
        self.assertEqual(report.local_untracked_resource_count, 1)
        self.assertTrue(json.loads(report.as_json())["allowLocalResources"])
        with self.assertRaisesRegex(MODULE.ContractError, "not tracked by Git"):
            MODULE.validate_repository(self.root, allow_local_resources=False)
        self._write_resource(resource_id, b"not-a-dds")
        with self.assertRaisesRegex(MODULE.ContractError, "DDS magic is invalid"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. report.resource_file_count의 기댓값은 2이다.
    def test_tracked_source_and_overlay_resource_closure_is_reported(self) -> None:
        model_id = "Effect/Test/model.wmodel"
        overlay_id = "Effect/Test/overlay.dds"
        model_payload = b"WINTwmodel-payload"
        overlay_payload = b"DDS dds-payload"
        self._set_source_resource(model_id, model=True)
        self._write_overlay(overlay_id)
        model_path = self._write_resource(model_id, model_payload)
        overlay_path = self._write_resource(overlay_id, overlay_payload)
        self._initialize_git(
            "*.dds filter=lfs diff=lfs merge=lfs -text\n"
        )
        self._git("add", "--", model_path.relative_to(self.root).as_posix())
        self._stage_lfs_resource(overlay_path, overlay_payload)

        report = MODULE.validate_repository(self.root)

        self.assertEqual(report.resource_file_count, 2)
        self.assertEqual(
            report.resource_bytes, len(model_payload) + len(overlay_payload)
        )
        serialized = json.loads(report.as_json())
        self.assertEqual(serialized["resourceFileCount"], 2)
        self.assertEqual(
            serialized["resourceBytes"], len(model_payload) + len(overlay_payload)
        )

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_unhydrated_lfs_pointer_working_copy_is_rejected(self) -> None:
        resource_id = "Effect/Test/pointer.dds"
        hydrated_payload = b"DDS hydrated"
        pointer = self._lfs_pointer(hydrated_payload)
        self._set_source_resource(resource_id)
        resource_path = self._write_resource(resource_id, pointer)
        self._initialize_git(
            "*.dds filter=lfs diff=lfs merge=lfs -text\n"
        )
        self._stage_index_blob(resource_path, pointer)

        with self.assertRaisesRegex(MODULE.ContractError, "unhydrated Git LFS pointer"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_dds_magic_is_required(self) -> None:
        resource_id = "Effect/Test/not-dds.dds"
        payload = b"not-a-dds"
        self._set_source_resource(resource_id)
        resource_path = self._write_resource(resource_id, payload)
        self._initialize_git(
            "*.dds filter=lfs diff=lfs merge=lfs -text\n"
        )
        self._stage_lfs_resource(resource_path, payload)

        with self.assertRaisesRegex(MODULE.ContractError, "DDS magic is invalid"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_wmodel_magic_is_required(self) -> None:
        resource_id = "Effect/Test/not-wmodel.wmodel"
        payload = b"not-a-wmodel"
        self._set_source_resource(resource_id, model=True)
        resource_path = self._write_resource(resource_id, payload)
        self._initialize_git()
        self._stage_index_blob(resource_path, payload)

        with self.assertRaisesRegex(MODULE.ContractError, "WModel magic is invalid"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_dds_lfs_pointer_must_match_working_bytes(self) -> None:
        resource_id = "Effect/Test/mismatch.dds"
        working_payload = b"DDS working"
        staged_payload = b"DDS staged"
        self._set_source_resource(resource_id)
        resource_path = self._write_resource(resource_id, working_payload)
        self._initialize_git(
            "*.dds filter=lfs diff=lfs merge=lfs -text\n"
        )
        self._stage_lfs_resource(resource_path, staged_payload)

        for allow_local in (False, True):
            with self.subTest(allow_local_resources=allow_local):
                with self.assertRaisesRegex(MODULE.ContractError, "does not match working bytes"):
                    MODULE.validate_repository(self.root, allow_local_resources=allow_local)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_dds_index_blob_must_be_an_lfs_pointer(self) -> None:
        resource_id = "Effect/Test/plain-index.dds"
        payload = b"DDS plain-index"
        self._set_source_resource(resource_id)
        resource_path = self._write_resource(resource_id, payload)
        self._initialize_git(
            "*.dds filter=lfs diff=lfs merge=lfs -text\n"
        )
        self._stage_index_blob(resource_path, payload)

        with self.assertRaisesRegex(MODULE.ContractError, "not a canonical LFS pointer"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_wmodel_index_blob_must_match_working_bytes(self) -> None:
        resource_id = "Effect/Test/mismatch.wmodel"
        staged_payload = b"WINTstaged"
        working_payload = b"WINTworking"
        self._set_source_resource(resource_id, model=True)
        resource_path = self._write_resource(resource_id, staged_payload)
        self._initialize_git()
        self._stage_index_blob(resource_path, staged_payload)
        resource_path.write_bytes(working_payload)

        with self.assertRaisesRegex(MODULE.ContractError, "does not match working bytes"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_intent_to_add_resource_is_rejected(self) -> None:
        resource_id = "Effect/Test/intent.wmodel"
        payload = b"WINTintent"
        self._set_source_resource(resource_id, model=True)
        resource_path = self._write_resource(resource_id, payload)
        self._initialize_git()
        self._git(
            "add",
            "--intent-to-add",
            "--",
            resource_path.relative_to(self.root).as_posix(),
        )

        with self.assertRaisesRegex(MODULE.ContractError, "does not match working bytes"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_dds_filter_must_be_lfs(self) -> None:
        resource_id = "Effect/Test/filter.dds"
        payload = b"DDS filter"
        self._set_source_resource(resource_id)
        resource_path = self._write_resource(resource_id, payload)
        self._initialize_git()
        self._stage_lfs_resource(resource_path, payload)

        with self.assertRaisesRegex(MODULE.ContractError, "filter must be lfs"):
            MODULE.validate_repository(self.root)

    # unittest가 이 테스트 메서드를 실행한다. MODULE.ContractError 예외를 기대하는 경로를 확인한다.
    def test_wmodel_filter_must_be_unspecified(self) -> None:
        resource_id = "Effect/Test/filter.wmodel"
        payload = b"WINTfilter"
        self._set_source_resource(resource_id, model=True)
        resource_path = self._write_resource(resource_id, payload)
        self._initialize_git("*.wmodel filter=lfs\n")
        self._stage_index_blob(resource_path, payload)

        with self.assertRaisesRegex(MODULE.ContractError, "filter must be unspecified"):
            MODULE.validate_repository(self.root)


if __name__ == "__main__":
    unittest.main()
