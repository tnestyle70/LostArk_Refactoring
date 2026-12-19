"""Focused headless contracts for request-local, unsaved Kouku playback."""
import copy
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

from Tools.KoukuSaydonPipeline import prepare_kouku_draft_play as subject


ROOT = Path(__file__).resolve().parents[2]
TARGET = "KOUKUSAYDON_G1_PATTERN_1"


# 대표 호출 위치 · KoukuDraftPlayContractTests.setUpClass
# pattern[lane]에 [] 값을 기록한다.
def minimal_draft_source():
    # Python 탐색과 기존 projection 검증이 같은 최소 Pattern을 소비하게 한다.
    # 로드한 사본만 줄이므로 저작 정본/게시 데이터에는 쓰지 않는다.
    source = subject.composition.load_json(ROOT / subject.composition.SOURCE_PATH)
    pattern = next(row for row in source["patterns"] if row["patternId"] == TARGET)
    for lane in ("logicOccurrences", "summonOccurrences", "worldOccurrences",
                 "sceneProfileOccurrences", "presentationOccurrences", "patternOccurrences"):
        pattern[lane] = []
    pattern["stages"] = pattern["stages"][:1]
    pattern["durationMs"] = pattern["stages"][0]["durationMs"]
    pattern.pop("bossMotion", None)
    pattern.pop("resetBossYawDegrees", None)
    pattern["authoringStatus"] = "DRAFT"
    return source


class KoukuDraftEncodingTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. 본문에서 subject.prepare 호출 경로를 검사한다.
    def test_draft_keeps_canonical_projected_bytes(self):
        source = {"revision": 1, "patterns": [{"patternId": TARGET,
            "gateId": "G1", "targetBossPlacementId": "boss.1"}], "bundles": []}
        inventory = {"patterns": [{"patternId": TARGET, "unavailableReason": ""}], "bundles": []}
        encounter = (json.dumps({"patterns": [{"patternId": TARGET}], "bundles": []},
                                separators=(",", ":")) + "\n").encode()
        presentation = b'{"patterns":[]}\n'
        outputs = {subject.composition.ENCOUNTER_PATH: encounter,
                   subject.composition.PRESENTATION_PATH: presentation}
        with mock.patch.object(subject.composition, "_saved_pattern_inventory", return_value=inventory), \
             mock.patch.object(subject.composition, "_pattern_dependencies", return_value=set()), \
             mock.patch.object(subject.composition, "_publication_candidate", return_value=source), \
             mock.patch.object(subject.composition, "prepare_publication", return_value=(source, inventory)), \
             mock.patch.object(subject.composition, "projected_outputs", return_value=outputs) as project, \
             mock.patch.object(subject.composition, "validate_document") as validate_document, \
             mock.patch.object(subject.composition, "validate_publishable") as validate_publishable:
            metadata, artifacts = subject.prepare(source, ROOT, pattern_id=TARGET)
        validate_document.assert_not_called()
        validate_publishable.assert_not_called()
        project.assert_called_once_with(source, ROOT, inventory)
        self.assertEqual([TARGET], metadata["patternIds"])
        self.assertEqual(encounter, artifacts[Path("encounter.json")])
        self.assertEqual(presentation, artifacts[Path("presentation.json")])


class KoukuDraftDiagnosticTests(unittest.TestCase):
    # unittest가 이 테스트 메서드를 실행한다. subject.composition.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_publication_failure_recovers_selected_target_reason(self):
        # 0개 PRODUCT 공통 오류에 가려진 실제 검증 단계별 사유와 Bundle 대상 ID를 보존한다.
        bundle_id = "koukusaydon.bundle.diagnostic"
        source = {"revision": 1, "patterns": [{"patternId": TARGET}],
                  "bundles": [{"bundleId": bundle_id, "members": [{"patternId": TARGET}]}]}
        before = copy.deepcopy(source)
        generic = "composition must retain at least one PRODUCT pattern before publish"
        for phase in ("validate_document", "validate_publishable", "projected_outputs"):
            for selector in ({"pattern_id": TARGET}, {"bundle_id": bundle_id}):
                reason = "invalid target at " + phase + ": 카드비 occurrence.001"
                with self.subTest(phase=phase, selector=selector), \
                     mock.patch.object(subject.composition, "_saved_pattern_inventory", return_value={}), \
                     mock.patch.object(subject.composition, "_pattern_dependencies", return_value=set()), \
                     mock.patch.object(subject.composition, "_publication_candidate", return_value=source), \
                     mock.patch.object(subject.composition, "prepare_publication", side_effect=subject.composition.CompositionError(generic)), \
                     mock.patch.object(subject.composition, "validate_document") as validate_document, \
                     mock.patch.object(subject.composition, "validate_publishable") as validate_publishable, \
                     mock.patch.object(subject.composition, "projected_outputs") as projected_outputs:
                    {"validate_document": validate_document, "validate_publishable": validate_publishable,
                     "projected_outputs": projected_outputs}[phase].side_effect = subject.composition.CompositionError(reason)
                    with self.assertRaises(subject.composition.CompositionError) as failure:
                        subject.prepare(source, ROOT, **selector)
                self.assertEqual("Draft target is unavailable: " + next(iter(selector.values())) + ": " + reason,
                                 str(failure.exception))
                self.assertNotIn(generic, str(failure.exception))
                self.assertEqual(before, source)

    # unittest가 이 테스트 메서드를 실행한다. subject.composition.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_publication_failure_without_target_error_preserves_original(self):
        # 진단용 재검증으로 실패를 재현하지 못하면 다른 오류를 꾸미거나 성공으로 바꾸지 않는다.
        source = {"patterns": [{"patternId": TARGET}], "bundles": []}
        original = subject.composition.CompositionError("publication-only failure")
        with mock.patch.object(subject.composition, "_saved_pattern_inventory", return_value={}), \
             mock.patch.object(subject.composition, "_pattern_dependencies", return_value=set()), \
             mock.patch.object(subject.composition, "_publication_candidate", return_value=source), \
             mock.patch.object(subject.composition, "prepare_publication", side_effect=original), \
             mock.patch.object(subject.composition, "validate_document"), \
             mock.patch.object(subject.composition, "validate_publishable"), \
             mock.patch.object(subject.composition, "projected_outputs"):
            with self.assertRaises(subject.composition.CompositionError) as failure:
                subject.prepare(source, ROOT, pattern_id=TARGET)
        self.assertIs(original, failure.exception)


class KoukuDraftPlayContractTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 sys.path.insert도 호출한다.
    @classmethod
    def setUpClass(cls):
        # The canonical projector also supports direct script entry and imports
        # its raid helper from this directory.
        sys.path.insert(0, str(ROOT / "Tools/KoukuSaydonPipeline"))
        cls.source = minimal_draft_source()

    # unittest가 이 클래스의 마지막 테스트 후에 실행한다. 여기서 sys.path.pop도 호출한다.
    @classmethod
    def tearDownClass(cls):
        sys.path.pop(0)

    # unittest가 이 테스트 메서드를 실행한다. subject.composition.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_target_validation_and_projection_leave_snapshot_immutable(self):
        source = copy.deepcopy(self.source)
        before = copy.deepcopy(source)
        for target in ({}, {"pattern_id": TARGET, "bundle_id": "koukusaydon.bundle.1"},
                       {"pattern_id": "missing.pattern"}, {"bundle_id": "missing.bundle"}):
            with self.subTest(target=target), self.assertRaises(subject.composition.CompositionError):
                subject.prepare(source, ROOT, **target)
            self.assertEqual(before, source)
        metadata, artifacts = subject.prepare(source, ROOT, pattern_id=TARGET)
        self.assertEqual(before, source)
        self.assertEqual(source["revision"], metadata["sourceRevision"])
        self.assertEqual([TARGET], metadata["patternIds"])
        self.assertEqual("PATTERN", metadata["targetKind"])
        self.assertEqual({Path("encounter.json"), Path("presentation.json")}, set(artifacts))

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 new_id.encode 호출 경로를 검사한다.
    def test_cli_does_not_publish_and_distinguishes_equal_revision_drafts(self):
        canonical_paths = [subject.composition.SOURCE_PATH, subject.composition.ENCOUNTER_PATH,
                           subject.composition.PRESENTATION_PATH,
                           Path("Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap")]
        before = {path: (ROOT / path).read_bytes() for path in canonical_paths}
        # 게시 이력이 없는 새 ID를 메모리 사본에만 추가한다. 기존 ID의 편집만
        # 성공하는 경로와 구분하고 Save/Publish 없이 실제 launcher까지 검증한다.
        new_id = "KOUKUSAYDON_DRAFT_CONTRACT_UNPUBLISHED"
        self.assertTrue(all(new_id.encode() not in data for data in before.values()))
        with tempfile.TemporaryDirectory(prefix="KoukuDraftContract-", dir=ROOT / "out") as directory:
            scratch = Path(directory)
            admissions = []
            # 같은 요청 폴더를 재사용해 두 번째 실행의 기존 rows 원자 교체까지 확인한다.
            output = scratch / "request"
            for index in range(2):
                source = copy.deepcopy(self.source)
                pattern = copy.deepcopy(next(row for row in source["patterns"] if row["patternId"] == TARGET))
                pattern["patternId"] = new_id
                pattern["displayName"] = "Unpublished draft contract"
                for stage in pattern["stages"]:
                    stage["actionId"] = stage["actionId"].replace(TARGET, new_id)
                    for animation in stage["animationOccurrences"]:
                        animation["occurrenceId"] = animation["occurrenceId"].replace(TARGET, new_id)
                source["patterns"].append(pattern)
                pattern["durationMs"] += index * 333
                pattern["stages"][0]["durationMs"] += index * 333
                snapshot = scratch / f"snapshot-{index}.json"
                source_bytes = subject.composition.serialize_json(source)
                snapshot.write_bytes(source_bytes)
                result = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                    str(ROOT / "Tools/KoukuSaydonPipeline/Prepare-KoukuDraftPlay.ps1"),
                    "-RepoRoot", str(ROOT), "-SourcePath", str(snapshot),
                    "-OutputDirectory", str(output), "-PatternId", new_id],
                    capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60)
                self.assertEqual(0, result.returncode, result.stdout + result.stderr)
                self.assertEqual([], list(output.glob("*.tmp")))
                self.assertEqual(source_bytes, snapshot.read_bytes())
                admission = json.loads((output / "admission.json").read_text(encoding="utf-8-sig"))
                self.assertEqual(new_id, admission["targetId"])
                self.assertEqual([new_id], admission["patternIds"])
                rows = (output / "gameplay.rows").read_bytes()
                self.assertIn(new_id.encode(), rows)
                self.assertFalse(rows.startswith(b"\xef\xbb\xbf"))
                self.assertNotIn(b"\r", rows)
                self.assertEqual(hashlib.sha256(rows).hexdigest(), admission["rowsSha256"])
                self.assertEqual(hashlib.sha256(source_bytes).hexdigest(), admission["sourceSha256"])
                self.assertEqual(len(rows), admission["rowsBytes"])
                admissions.append(admission)
            self.assertEqual(admissions[0]["sourceRevision"], admissions[1]["sourceRevision"])
            self.assertNotEqual(admissions[0]["sourceSha256"], admissions[1]["sourceSha256"])
            self.assertNotEqual(admissions[0]["rowsSha256"], admissions[1]["rowsSha256"])
        self.assertEqual(before, {path: (ROOT / path).read_bytes() for path in canonical_paths})

    # unittest가 이 테스트 메서드를 실행한다. subject.composition.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_invalid_target_reports_original_validation_reason(self):
        # 실제 publisher의 0개 PRODUCT 집계 오류와 개별 Stage 오류를 대조한다.
        source = copy.deepcopy(self.source)
        pattern = next(row for row in source["patterns"] if row["patternId"] == TARGET)
        pattern["stages"][0]["durationMs"] = 0
        before = copy.deepcopy(source)
        candidate = subject.composition._publication_candidate(source, {TARGET})
        with self.assertRaises(subject.composition.CompositionError) as original:
            subject.composition.validate_document(candidate, ROOT)
        self.assertIn("durationMs", str(original.exception))
        with self.assertRaisesRegex(subject.composition.CompositionError, "at least one PRODUCT"):
            subject.composition.prepare_publication(candidate, ROOT)
        with self.assertRaises(subject.composition.CompositionError) as failure:
            subject.prepare(source, ROOT, pattern_id=TARGET)
        self.assertEqual("Draft target is unavailable: " + TARGET + ": " + str(original.exception),
                         str(failure.exception))
        self.assertEqual(before, source)

    # unittest가 이 테스트 메서드를 실행한다. result.stderr에서 'missing'의 존재를 확인한다.
    def test_cli_rejects_bad_target_and_stale_completion_marker(self):
        with tempfile.TemporaryDirectory(prefix="KoukuDraftReject-", dir=ROOT / "out") as directory:
            scratch = Path(directory)
            source_path = scratch / "snapshot.json"
            source_bytes = subject.composition.serialize_json(self.source)
            source_path.write_bytes(source_bytes)
            (scratch / "admission.json").write_text("stale completion", encoding="utf-8")
            result = subprocess.run([sys.executable, "-B", str(ROOT / "Tools/KoukuSaydonPipeline/prepare_kouku_draft_play.py"),
                "--repository-root", str(ROOT), "--source-path", str(source_path),
                "--output-directory", str(scratch), "--pattern-id", "missing.pattern"],
                capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
            self.assertNotEqual(0, result.returncode)
            self.assertIn("missing", result.stderr)
            self.assertFalse((scratch / "admission.json").exists())
            self.assertEqual(source_bytes, source_path.read_bytes())
        with self.assertRaises(subject.composition.CompositionError):
            subject.output_directory(ROOT, ROOT / "Data")


@unittest.skipUnless(sys.platform == "win32", "Windows PowerShell launcher contract")
class KoukuDraftPythonResolutionTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 minimal_draft_source도 호출한다.
    @classmethod
    def setUpClass(cls):
        cls.source = minimal_draft_source()
        cls.powershell = Path(os.environ["SystemRoot"]) / "System32/WindowsPowerShell/v1.0/powershell.exe"
        cls.canonical_paths = [ROOT / subject.composition.SOURCE_PATH,
            ROOT / subject.composition.ENCOUNTER_PATH, ROOT / subject.composition.PRESENTATION_PATH,
            ROOT / "Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap"]

    # 대표 호출 위치 · KoukuDraftPythonResolutionTests.test_explicit_python_succeeds_without_path_lookup
    # path 경로에서 바이트를 읽어 입력으로 사용한다.
    def invoke_request(self, environment, *, python_path=None, succeeds=True):
        # 실제 PS wrapper의 해석기 탐색부터 admission까지 실행한다. mock Python이나
        # 제품 Client를 쓰지 않으며 환경 변경은 소유한 hidden child에만 한정한다.
        canonical_before = {path: path.read_bytes() for path in self.canonical_paths}
        with tempfile.TemporaryDirectory(prefix="Kouku Python 탐색 ", dir=ROOT / "out") as directory:
            scratch = Path(directory)
            source_path = scratch / "snapshot.json"
            source_bytes = subject.composition.serialize_json(self.source)
            source_path.write_bytes(source_bytes)
            output = scratch / "request artifacts"
            arguments = [str(self.powershell), "-NoLogo", "-NoProfile", "-NonInteractive",
                "-ExecutionPolicy", "Bypass", "-File",
                str(ROOT / "Tools/KoukuSaydonPipeline/Prepare-KoukuDraftPlay.ps1"),
                "-RepoRoot", str(ROOT), "-SourcePath", str(source_path),
                "-OutputDirectory", str(output), "-PatternId", TARGET]
            if python_path is not None:
                arguments += ["-PythonPath", str(python_path)]
            result = subprocess.run(arguments, cwd=ROOT, env=environment, capture_output=True,
                text=True, encoding="utf-8", errors="strict", timeout=90,
                creationflags=subprocess.CREATE_NO_WINDOW)
            diagnostics = result.stdout + result.stderr
            self.assertEqual(source_bytes, source_path.read_bytes())
            if succeeds:
                self.assertEqual(0, result.returncode, diagnostics)
                admission = json.loads((output / "admission.json").read_text(encoding="utf-8-sig"))
                rows = (output / "gameplay.rows").read_bytes()
                self.assertEqual(TARGET, admission["targetId"])
                self.assertEqual(hashlib.sha256(source_bytes).hexdigest(), admission["sourceSha256"])
                self.assertEqual(hashlib.sha256(rows).hexdigest(), admission["rowsSha256"])
                self.assertGreater(len(rows), 0)
            else:
                self.assertNotEqual(0, result.returncode, diagnostics)
                self.assertFalse((output / "admission.json").exists(), diagnostics)
                self.assertFalse((output / "gameplay.rows").exists(), diagnostics)
                self.assertEqual(1, result.returncode, diagnostics)
                self.assertEqual("", result.stdout)
                self.assertIn("Python", diagnostics)
                self.assertEqual(1, diagnostics.count("Draft playback preparation failed:"))
                self.assertIn(str(python_path), diagnostics)
                for noise in ("CategoryInfo", "FullyQualifiedErrorId", "Traceback", "\ufffd"):
                    self.assertNotIn(noise, diagnostics)
        self.assertEqual(canonical_before, {path: path.read_bytes() for path in self.canonical_paths})

    # unittest가 이 테스트 메서드를 실행한다. subject.composition.CompositionError 예외를 기대하는 경로를 확인한다.
    def test_wrapper_invalid_draft_reports_one_utf8_target_error(self):
        # 사용자의 Client가 호출하는 실제 wrapper를 out 사본에만 실행한다.
        # 잘못된 Stage는 PRODUCT가 0개여도 원래 원인으로 돌아와야 하며 완료 marker를 남기지 않는다.
        canonical_before = {path: path.read_bytes() for path in self.canonical_paths}
        source = copy.deepcopy(self.source)
        pattern = next(row for row in source["patterns"] if row["patternId"] == TARGET)
        pattern["stages"][0]["durationMs"] = 0
        candidate = subject.composition._publication_candidate(source, {TARGET})
        with self.assertRaises(subject.composition.CompositionError) as original:
            subject.composition.validate_document(candidate, ROOT)
        self.assertIn("durationMs", str(original.exception))
        with tempfile.TemporaryDirectory(prefix="Kouku 진단 실패 ", dir=ROOT / "out") as directory:
            scratch = Path(directory)
            snapshot = scratch / "편집 사본.json"
            source_bytes = subject.composition.serialize_json(source)
            snapshot.write_bytes(source_bytes)
            output = scratch / "request artifacts"
            output.mkdir()
            (output / "admission.json").write_text("stale completion", encoding="utf-8")
            result = subprocess.run([str(self.powershell), "-NoLogo", "-NoProfile", "-NonInteractive",
                "-ExecutionPolicy", "Bypass", "-File",
                str(ROOT / "Tools/KoukuSaydonPipeline/Prepare-KoukuDraftPlay.ps1"),
                "-RepoRoot", str(ROOT), "-SourcePath", str(snapshot), "-OutputDirectory", str(output),
                "-PatternId", TARGET, "-PythonPath", str(Path(sys.executable).resolve())],
                cwd=ROOT, capture_output=True, timeout=90, creationflags=subprocess.CREATE_NO_WINDOW)
            stdout = result.stdout.decode("utf-8", errors="strict")
            stderr = result.stderr.decode("utf-8", errors="strict")
            self.assertEqual(1, result.returncode, stdout + stderr)
            self.assertEqual("", stdout)
            self.assertEqual("Draft playback preparation failed: Draft target is unavailable: " +
                             TARGET + ": " + str(original.exception), stderr.strip())
            for noise in ("at least one PRODUCT", "CategoryInfo", "FullyQualifiedErrorId", "Traceback", "\ufffd"):
                self.assertNotIn(noise, stderr)
            for name in ("admission.json", "projection.json", "encounter.json", "presentation.json", "gameplay.rows"):
                self.assertFalse((output / name).exists(), name)
            self.assertEqual([], list(output.glob("*.tmp")))
            self.assertEqual(source_bytes, snapshot.read_bytes())
        self.assertEqual(canonical_before, {path: path.read_bytes() for path in self.canonical_paths})

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 path.is_file 호출 경로를 검사한다.
    def test_windowsapps_alias_path_uses_verified_fallback(self):
        alias_directory = Path(os.environ.get("LOCALAPPDATA", "")) / "Microsoft/WindowsApps"
        if not (alias_directory / "python.exe").exists():
            self.skipTest("This Windows host has no actual WindowsApps Python alias")
        fallback_candidates = [ROOT / ".venv/Scripts/python.exe",
            Path(os.environ["USERPROFILE"]) / ".cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe"]
        if not any(path.is_file() for path in fallback_candidates):
            self.skipTest("This host has no repository/user-profile fallback to exercise")
        environment = os.environ.copy()
        environment["PATH"] = str(alias_directory)
        self.invoke_request(environment)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_explicit_python_succeeds_without_path_lookup(self):
        environment = os.environ.copy()
        environment["PATH"] = ""
        self.invoke_request(environment, python_path=Path(sys.executable).resolve())

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 missing.exists 호출 경로를 검사한다.
    def test_missing_explicit_python_fails_without_fallback_or_admission(self):
        # 자동 탐색 가능한 정상 해석기가 있어도 잘못 지정한 명시 경로를 우회하면 안 된다.
        environment = os.environ.copy()
        environment["PATH"] = str(Path(sys.executable).resolve().parent)
        missing = ROOT / "out/nonexistent-python-resolution-contract/없는 해석기/python.exe"
        self.assertFalse(missing.exists())
        self.invoke_request(environment, python_path=missing, succeeds=False)


if __name__ == "__main__":
    unittest.main()
