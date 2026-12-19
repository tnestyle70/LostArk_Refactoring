#!/usr/bin/env python3
"""Focused contracts for the remaining native Composition descriptor reader.

The removed read-only Sequencer facade and automatic Animation-window deep link
have no UI oracles here; the shared Workbench has a separate editor contract.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from Tools.CompositionPipeline import composition_pipeline as pipeline  # noqa: E402


# 호출 위치 · NativeCompositionFacadeContractTests.setUpClass
# (ROOT / relative)에서 텍스트를 읽는다.
def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


# 대표 호출 위치 · NativeCompositionFacadeContractTests.test_uint_fields_and_actor_pattern_references_fail_closed (source에 self.document_cpp 전달)
# depth == 0 조건에 해당하면 source[start:cursor + 1]를 즉시 반환한다.
def body(source: str, signature: str) -> str:
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 0
    for cursor in range(opening, len(source)):
        if source[cursor] == "{":
            depth += 1
        elif source[cursor] == "}":
            depth -= 1
            if depth == 0:
                return source[start : cursor + 1]
    raise AssertionError(f"unterminated function: {signature}")


class NativeCompositionFacadeContractTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.document_h = read("Client/Public/BossCompositionDocument.h")
        cls.sequence_format_h = read("Client/Public/SequenceDataFormat.h")
        cls.document_cpp = read("Client/Private/BossCompositionDocument.cpp")
        cls.harness_project = read(
            "Tools/BossToolTests/Default/"
            "BossToolTests.vcxproj"
        )
        cls.harness_main = read(
            "Tools/BossToolTests/Private/"
            "Main.cpp"
        )
        cls.harness_contract = read(
            "Tools/BossToolTests/Private/"
            "BossCompositionDocumentContractTests.cpp"
        )

    # unittest가 발견해 실행하는 계약 검사다. self.document_h에서 'Load_All'의 부재를 확인한다.
    def test_selected_pair_is_staged_without_loading_the_unrelated_boss(self) -> None:
        self.assertIn("bool_t Load_Pair(", self.document_h)
        self.assertNotIn("Load_All", self.document_h)
        load_pair = body(
            self.document_cpp,
            "bool_t Client::CCompositionDocumentCatalog::Load_Pair(",
        )
        for token in (
            '"boss.composition.valtan" == compositionId',
            '"boss.composition.koukusaydon" == compositionId',
            'L"Compositions/Bosses/KoukuSaydonGate1.bosscomposition.json"',
            'L"Compositions/Sequences/KoukuSaydonArena.sequencer.json"',
            "stagedBoss.Load(bossPath, status)",
            "stagedArena.Load(arenaPath, status)",
            "m_BossDocuments = std::move(stagedBosses)",
            "m_ArenaDocuments = std::move(stagedArenas)",
        ):
            self.assertIn(token, load_pair)
        self.assertNotIn("KakulSaydon", load_pair)
        self.assertLess(
            load_pair.index("stagedArena.Load(arenaPath, status)"),
            load_pair.index("m_BossDocuments = std::move(stagedBosses)"),
        )

    # unittest가 이 테스트 메서드를 실행한다. self.document_h 안에 token가 있는지 확인한다.
    def test_uint_fields_and_actor_pattern_references_fail_closed(self) -> None:
        read_u32 = body(self.document_cpp, "bool_t Read_U32(")
        self.assertIn("value->Was_FloatingPointToken()", read_u32)
        for token in (
            "ARENA_WORLD_SEQUENCE_REFERENCE",
            "ARENA_CAMERA_SHOT_REFERENCE",
            "ARENA_ACTOR_PATTERN_REFERENCE",
            "ARENA_SEQUENCER_TRACK_REFERENCE",
        ):
            self.assertIn(token, self.sequence_format_h)
        load_pair = body(
            self.document_cpp,
            "bool_t Client::CCompositionDocumentCatalog::Load_Pair(",
        )
        self.assertIn("std::get_if<ARENA_ACTOR_PATTERN_REFERENCE>", load_pair)
        self.assertIn("stagedBoss.Find_Pattern(actor->patternId)", load_pair)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 source_contract.items 호출 경로를 검사한다.
    def test_fixed_source_closure_has_an_executable_native_contract(self) -> None:
        for token in (
            "Has_ExactSourceClosure",
            "Has_KoukuSaydonSourceClosure",
        ):
            self.assertIn(token, self.document_cpp)
        for source_contract in (
            pipeline.VALTAN_SOURCE_DOCUMENTS,
            pipeline.VALTAN_ARENA_SOURCE_DOCUMENTS,
            pipeline.KOUKU_SAYDON_ARENA_SOURCE_DOCUMENTS,
        ):
            for role, path in source_contract.items():
                self.assertIn(f'{{ "{role}", "{path}" }}', self.document_cpp)
        for token in (
            "BossCompositionDocumentContractTests.cpp",
            r"Client\Private\BossCompositionDocument.cpp",
        ):
            self.assertIn(token, self.harness_project)
        self.assertIn(
            "Run_BossCompositionDocumentContractTests();", self.harness_main
        )
        for token in (
            "LOSTARK_PROJECT_DATA_ROOT",
            "Data/Items/ItemCatalog.json",
            "ACTION_REFERENCE_WRONG",
            "source role/path closure",
            "RequirePreserved",
        ):
            self.assertIn(token, self.harness_contract)


class SequencerSelectionCommandTests(unittest.TestCase):
    def test_world_duplicate_and_effect_preview_route_to_the_selected_owner(self):
        compiler = next((path for name in ("cl", "clang++", "g++") if (path := shutil.which(name))), None)
        if compiler is None:
            self.skipTest("Run in a C++20 developer shell to compile the selection commands")

        canvas = body(read("Client/Private/Tools/Sequencer/CompositionSequencer.cpp"), "void CCompositionSequencer::Render(")
        self.assertIn("frame.bCanEdit && frame.bOwnsDuplicateShortcut", canvas)
        self.assertIn("outEdits.emplace_back().operation = COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION", canvas)
        kouku = read("Client/Private/KoukuSaydonActionWorkbench_Timeline.cpp")
        self.assertIn("frame.bOwnsDuplicateShortcut = !m_bSharedWorkspaceActive", kouku)
        self.assertIn("edit.Dispatch_DocumentCommand(*this, status)", kouku)
        valtan = read("Client/Private/ValtanActionWorkbench_Composition.cpp")
        self.assertIn("Edit.Dispatch_DocumentCommand(*this, m_strStatus)", valtan)

        timeline = read("Client/Private/EffectAuthoringSequencer_Timeline.cpp")
        world = read("Client/Private/WorldObjectTool.cpp")
        production = "\n\n".join([
            body(world, "bool CWorldObjectTool::Execute_CompositionEdit("),
            body(world, "bool CWorldObjectTool::Execute_WorkbenchAction("),
            body(timeline, "bool CEffectAuthoringSequencer::Execute_WorkbenchAction("),
            body(timeline, "void CEffectAuthoringSequencer::Select_TimelineRow("),
            body(timeline, "void CEffectAuthoringSequencer::Select_EffectPreviewBox("),
            body(timeline, "bool CEffectAuthoringSequencer::Execute_CompositionEdit("),
        ])
        fixture = read("Tools/CompositionPipeline/native/selection_commands_fixture.cpp")
        marker = "// @PRODUCTION_SELECTION_COMMANDS@"
        self.assertEqual(fixture.count(marker), 1)
        with tempfile.TemporaryDirectory(prefix="sequencer-selection-") as temporary:
            directory = Path(temporary)
            source = directory / "selection.cpp"
            source.write_text(fixture.replace(marker, production), encoding="utf-8")
            executable = directory / ("selection.exe" if os.name == "nt" else "selection")
            include = ROOT / "Client/Public"
            commands = ROOT / "Client/Private/Tools/Sequencer/SequencerDocument.cpp"
            if Path(compiler).name.lower() in ("cl", "cl.exe"):
                flags = ["/nologo", "/EHsc", "/std:c++20", "/utf-8", f"/I{include}", str(source), str(commands), f"/Fe:{executable}"]
            else:
                flags = ["-std=c++20", "-I", str(include), str(source), str(commands), "-o", str(executable)]
            built = subprocess.run([compiler, *flags], cwd=directory, capture_output=True, timeout=90)
            self.assertEqual(built.returncode, 0, (built.stdout + built.stderr).decode(errors="replace"))
            executed = subprocess.run([str(executable)], cwd=directory, capture_output=True, timeout=20)
            self.assertEqual(executed.returncode, 0, executed.stderr.decode(errors="replace"))

    def test_shell_dispatches_one_action_after_panes_and_before_owner_commit(self):
        shell = read("Client/Private/SequencerTool.cpp")
        toolbar = body(shell, "void Client::CSequencerTool::Render_Toolbar(")
        for action in ("PLAY_PREVIEW", "STOP_PREVIEW", "DELETE_SELECTION"):
            self.assertIn(f"frame.action = COMPOSITION_WORKBENCH_ACTION::{action}", toolbar)
        render = body(shell, "void Client::CSequencerTool::Render()")
        self.assertLess(render.index("Render_SessionPanes(*session, frame)"), render.index("End_EditFrame(*session, frame)"))
        end = body(shell, "void Client::CSequencerTool::End_EditFrame(")
        self.assertLess(end.index("session.Execute_WorkbenchAction("), end.index("session.End_WorkbenchFrame()"))
        self.assertIn("if (!frame.action)", end)

    def test_toolbar_keeps_resource_context_and_character_clip_clone_uses_its_owner(self):
        shell = read("Client/Private/SequencerTool.cpp")
        pane = body(shell, "void Client::CSequencerTool::Render_Pane(")
        self.assertIn("m_bResourcePaneWasFocused = pane == PANE::RESOURCES", pane)
        toolbar = body(shell, "void Client::CSequencerTool::Render_Toolbar(")
        guarded = toolbar.split("ImGui::BeginDisabled(m_bResourcePaneWasFocused);", 1)[1].split("ImGui::EndDisabled();", 1)[0]
        self.assertIn("DELETE_SELECTION", guarded)
        self.assertIn("DUPLICATE_SELECTION", guarded)
        world = read("Client/Private/WorldObjectTool.cpp")
        for name in ("Render_EffectResources", "Render_AnimationResources", "Render_PhysicalResources"):
            with self.subTest(name=name):
                resource = body(world, f"void CWorldObjectTool::{name}(")
                self.assertEqual(resource.count("m_NativeResourceSelected = true"), resource.count("m_SelectedBoxKind = BOX_KIND::NONE;"))
                self.assertGreater(resource.count("m_NativeResourceSelected = true"), 0)
        character = read("Client/Private/CharacterActionWorkbench.cpp")
        self.assertIn("Duplicate_AnimationClip(m_SelectedRow)", body(character, "bool CCharacterActionWorkbench::Execute_CompositionEdit("))
        self.assertIn("Duplicate_AnimationClip(row.id)", body(character, "void CCharacterActionWorkbench::Render_AnimationDetail("))

    def test_effect_preview_uses_its_own_detail_and_expires_on_stop(self):
        source = read("Client/Private/EffectAuthoringSequencer.cpp")
        for name in ("Preview", "Preview_Elements", "Preview_MaharakaWorldEffect"):
            with self.subTest(name=name):
                self.assertIn("Select_EffectPreviewBox();", body(source, f"bool CEffectAuthoringSequencer::{name}("))
        detail = body(read("Client/Private/EffectAuthoringSequencer_Resources.cpp"),
                      "void CEffectAuthoringSequencer::Render_SelectedBoxDetail(")
        self.assertLess(detail.index("m_bEffectPreviewSelected && m_Transient"), detail.index("Read_SelectedBox()"))
        removal = body(read("Client/Private/EffectAuthoringSequencer_Timeline.cpp"),
                       "bool CEffectAuthoringSequencer::Remove_SelectedRow(")
        self.assertLess(removal.index("if (m_bEffectPreviewSelected)"), removal.index("TIMELINE_EDIT edit"))
        stop = body(read("Client/Private/Tools/Effect/EffectPreviewPlayback.cpp"), "void CEffectAuthoringSequencer::Stop(")
        self.assertIn("m_bEffectPreviewSelected = false", stop)
        self.assertNotIn("m_SelectedRowId.clear()", stop)


@unittest.skipUnless(os.name == "nt" and shutil.which("cl"), "requires an MSVC x64 developer shell")
class SequencerHeaderDependencyTests(unittest.TestCase):
    def test_public_values_and_hosts_compile_without_editor_implementations(self):
        # 헤더 하나만 쓰는 외부 호출자를 실제로 컴파일한다. MSVC의 의존 목록은
        # 주석/전방 선언과 무관하며 SDK 진단 메시지의 언어에도 영향을 받지 않는다.
        forbidden_by_header = {
            "ClientEntry.h": {"ClientFrameHost.h", "ILevelFrameTools.h", "Engine_Defines.h"},
            "SequencerTool.h": {"EffectRecoveryCamera.h", "ValtanCinematicCameraController.h",
                                "SequencerAnimationBrowser.h", "ClassSelectionPresentation.h"},
            "CompositionSequencerHost.h": {"CompositionSequencer.h", "imgui.h",
                                                          "TimelineMarquee.h"},
            "SequencerDocument.h": {"CompositionEditing.h", "CompositionAnimationResource.h"},
            "CompositionSequencer.h": {"CompositionModel.h", "SequencerDocument.h"},
            "SequenceDataFormat.h": {"KoukuWorldData.h", "KoukuPresentationData.h", "imgui.h"},
            "MovieDataFormat.h": {"ClassSelectionPresentation.h", "WorldSequencePlayer.h"},
            "KoukuPresentationData.h": {"KoukuSaydonCompositionDocument.h", "SequencerDocument.h"},
            "KoukuSaydonPresentationPlayer.h": {"KoukuSaydonCompositionDocument.h"},
            "Channel.h": {"ModelAssetData.h"},
        }
        includes = [ROOT / p for p in ("Client/Public", "Engine/Public", "Shared/Public",
                                       "EngineSDK/Inc", "Engine/External/imgui")]
        with tempfile.TemporaryDirectory() as tmp:
            cwd = Path(tmp)
            for header, forbidden in forbidden_by_header.items():
                with self.subTest(header=header):
                    source = cwd / "consumer.cpp"
                    manifest = cwd / "includes.json"
                    manifest.unlink(missing_ok=True)
                    source.write_text(f'#include "{header}"\\n', encoding="utf-8")
                    command = ["cl", "/nologo", "/c", "/utf-8", "/std:c++20", "/EHsc",
                               "/DNOMINMAX", "/DUNICODE", "/D_UNICODE", "/D_HAS_STD_BYTE=0",
                               *[f"/I{path}" for path in includes], "/sourceDependencies",
                               str(manifest), str(source)]
                    result = subprocess.run(command, cwd=cwd, capture_output=True, timeout=90)
                    self.assertEqual(result.returncode, 0, (result.stdout + result.stderr).decode(errors="replace")[-4000:])
                    paths = json.loads(manifest.read_text(encoding="utf-8-sig"))["Data"]["Includes"]
                    names = {Path(path).name.lower() for path in paths}
                    self.assertIn(Path(header).name.lower(), names)
                    self.assertFalse(names.intersection(name.lower() for name in forbidden), header)


if __name__ == "__main__":
    unittest.main()
