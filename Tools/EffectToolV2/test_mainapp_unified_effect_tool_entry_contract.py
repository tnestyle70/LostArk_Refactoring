from __future__ import annotations
import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import read_source_text


import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
AUTHORING_HEADER = ROOT / "Client/Public/DevTool_Manager.h"
MAIN_SOURCE = ROOT / "Client/Private/MainApp.cpp"


# 대표 호출 위치 · MainAppSplitEffectToolEntryContractTests.setUpClass
# path 인자를 read_source_text에 전달하고 그 결과를 반환한다.
def read(path: Path) -> str:
    return read_source_text(path, encoding="utf-8-sig")


# 대표 호출 위치 · MainAppSplitEffectToolEntryContractTests.test_effect_versions_have_independent_lazy_entries
# 입력 순회 중 char == '/' and next_char == '/' 조건의 항목은 건너뛴다.
def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 0
    state = "code"
    index = opening
    while index < len(source):
        char = source[index]
        next_char = source[index + 1] if index + 1 < len(source) else ""
        if state == "code":
            if char == "/" and next_char == "/":
                state = "line_comment"
                index += 2
                continue
            if char == "/" and next_char == "*":
                state = "block_comment"
                index += 2
                continue
            if char == '"':
                state = "string"
            elif char == "'":
                state = "character"
            elif char == "{":
                depth += 1
            elif char == "}":
                depth -= 1
                if depth == 0:
                    return source[start : index + 1]
        elif state == "line_comment":
            if char == "\n":
                state = "code"
        elif state == "block_comment":
            if char == "*" and next_char == "/":
                state = "code"
                index += 2
                continue
        elif state in {"string", "character"}:
            if char == "\\":
                index += 2
                continue
            terminator = '"' if state == "string" else "'"
            if char == terminator:
                state = "code"
        index += 1
    raise AssertionError(f"unterminated function: {signature}")


class MainAppSplitEffectToolEntryContractTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.header = read(AUTHORING_HEADER)
        cls.source = read(MAIN_SOURCE)
        cls.registry = read(ROOT / "Client/Private/Tools/Developer/DeveloperToolRegistry.cpp")

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 ensure.index 호출 경로를 검사한다.
    def test_effect_versions_have_independent_lazy_entries(self) -> None:
        self.assertIn("EFFECT_V2,", read(ROOT / "Client/Public/DeveloperToolId.h"))
        for tool, method in (("EFFECT", "Effect"), ("EFFECT_V2", "EffectV2")):
            rows = [line for line in self.registry.splitlines() if f".tool = Tool::{tool}," in line]
            self.assertEqual(1, len(rows))
            self.assertIn(f".activate = Action::{method},", rows[0])
            self.assertNotIn(".activationParent", rows[0])
            self.assertNotIn(".windowAlias", rows[0])

    # unittest가 발견해 실행하는 계약 검사다. effect_case에서 'Open_EffectV2'의 부재를 확인한다.
    def test_opening_each_version_constructs_only_its_own_effect_backend(self) -> None:
        ensure = function_body(
            self.source, "HRESULT CDevTool_Manager::Activate_DebugTool("
        )
        effect_case = function_body(self.registry, "static HRESULT Effect(")
        v2_case = function_body(self.registry, "static HRESULT EffectV2(")
        self.assertIn("Connect_EffectWorkspace()", effect_case)
        self.assertNotIn("Open_EffectV2", effect_case)
        self.assertIn("m_ToolWorkspace.Open_EffectV2(", v2_case)
        self.assertNotIn("Connect_EffectWorkspace()", v2_case)
        v1 = function_body(self.source, "void CDevTool_Manager::Connect_EffectWorkspace()")
        create_v1 = function_body(self.source, "void CToolWorkspace::Ensure_Effect(")
        create_v2 = function_body(self.source, "void CToolWorkspace::Open_EffectV2(")
        self.assertIn("m_ToolWorkspace.Ensure_Effect(", v1)
        self.assertIn("m_ToolWorkspace.Find_Effect()->Configure_AuthoringWorkspace(", v1)
        self.assertIn("make_unique<CEffect_Tool>(", create_v1)
        self.assertNotIn("make_unique<CEffect_Tool_V2>(", create_v1)
        self.assertIn("make_unique<CEffect_Tool_V2>(", create_v2)
        self.assertNotIn("make_unique<CEffect_Tool>(", create_v2)
        self.assertIn("Set_DebugToolVisible(eTool, true)", ensure)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 frame.index 호출 경로를 검사한다.
    def test_visibility_render_and_close_edges_are_independent(self) -> None:
        frame = function_body(self.source, "void CDevTool_Manager::Render_ToolWindows()")
        self.assertLess(frame.index("Render_EffectV1();"), frame.index("Render_EffectV2();"))
        effect_render = function_body(self.source, "void CDevTool_Manager::Render_EffectV1()")
        v2_render = function_body(self.source, "void CDevTool_Manager::Render_EffectV2()")
        self.assertIn("IsWindowVisible(DEBUG_TOOL::EFFECT)", effect_render)
        self.assertIn("IsWindowVisible(DEBUG_TOOL::EFFECT_V2)", v2_render)
        self.assertLess(frame.index("Render_Sequencer();"), frame.index("Render_EffectV1();"))
        self.assertIn("m_ToolWorkspace.Find_Effect()->Render(!Is_EffectSequencerVisible());", effect_render)
        self.assertNotIn("m_ToolWorkspace.Find_EffectV2()->Render();", effect_render)
        self.assertIn("m_ToolWorkspace.Find_EffectV2()->Render();", v2_render)
        self.assertNotIn("m_ToolWorkspace.Find_Effect()->Render(", v2_render)

        visibility = function_body(
            self.source, "void CDevTool_Manager::Set_DebugToolVisible("
        )
        for canonicalizer in (visibility, function_body(
            self.source, "DEBUG_TOOL CDevTool_Manager::Get_WindowSlot(")):
            self.assertNotIn("DEBUG_TOOL::EFFECT_V2 == eTool", canonicalizer)
        self.assertNotIn("m_DebugToolVisible[static_cast<size_t>(DEBUG_TOOL::EFFECT_V2)] = false", visibility)
        self.assertRegex(visibility, r"DEBUG_TOOL::EFFECT\s*==\s*eCanonicalTool[^;]*m_ToolWorkspace\.Find_Effect\(\)->Deactivate_AuthoringWorkspace\(\)")
        self.assertRegex(visibility, r"DEBUG_TOOL::EFFECT_V2\s*==\s*eCanonicalTool[^;]*m_ToolWorkspace\.Find_EffectV2\(\)->Deactivate\(\)")
        close_all = function_body(self.source, "void CDevTool_Manager::Hide_AllDebugTools()")
        self.assertIn("Set_DebugToolVisible(eTool, false)", close_all)
        self.assertNotIn("DEBUG_TOOL::EFFECT_V2 != eTool", close_all)

    # Effect 선택이 독립 저작본을 복사하거나 같은 프레임의 재생 시계를 두 번 갱신하는 회귀를 잡는다.
    def test_shared_effect_category_uses_the_default_document_and_one_preview_tick(self) -> None:
        configure = function_body(self.source, "HRESULT CDevTool_Manager::Configure_SequencerWorkspace(")
        self.assertIn("target == COMPOSITION_WORKBENCH_TARGET::EFFECT", configure)
        self.assertIn("Register_Session(COMPOSITION_CATEGORY::EFFECT, m_ToolWorkspace.Find_Effect())", configure)
        workspace = read(ROOT / "Client/Private/Effect_Tool_Workspace.cpp")
        document = function_body(workspace, "ISequencerDocument& CEffect_Tool::Get_EditCommands()")
        self.assertIn("return *m_Sequencer.pSequencer;", document)
        setup = function_body(workspace, "void CEffect_Tool::Configure_AuthoringWorkspace(")
        self.assertIn('Create_CompositionSequencer("effect.sequence.default")', setup)
        detail = function_body(workspace, "void CEffect_Tool::Render_SelectedBoxDetail(")
        self.assertIn("m_Sequencer.pSequencer->Render_WorkbenchDetail()", detail)
        panes = function_body(workspace, "void CEffect_Tool::Render_ContentPane(")
        for token in ("Render_AuthoringResourceTree(true)", "Render_ModelView()",
                      'Render_Sequencer("Effect Sequencer###EffectAuthoring", true, true)'):
            self.assertIn(token, panes)
        self.assertNotIn("Create_CompositionSequencer", panes)
        resources = function_body(workspace, "void CEffect_Tool::Render_AuthoringResourceTree(")
        self.assertIn("Set_IncludeV2InComposition(embedded)", resources)
        tree = read(ROOT / "Client/Private/EffectAuthoringResourceTree.cpp")
        self.assertIn('Queue_Selected(COMMAND_KIND::OPEN)', function_body(tree, "void CEffectAuthoringResourceTree::Render()"))
        drag = function_body(tree, "void CEffectAuthoringResourceTree::Render_Resources(")
        self.assertIn("Offer_CompositionResourceDrag", drag)
        self.assertIn("item.durationMs = Row.iDurationMs", drag)
        previews = function_body(self.source, "void CDevTool_Manager::Update_AuthoringPreviews(")
        self.assertIn("editorNeedsFrame(DEBUG_TOOL::EFFECT) || Is_EffectSequencerVisible()", previews)
        self.assertEqual(previews.count("Update_EffectAuthoringTools(dt, v1, v2)"), 1)
        effect = function_body(self.source, "void CDevTool_Manager::Update_EffectV1(")
        self.assertEqual(effect.count("Update_AuthoringWorkspace(fTimeDelta, Has_EffectWorkspaceInput())"), 1)

    def test_effect_preview_preserves_the_model_owned_by_another_editor(self) -> None:
        workspace = read(ROOT / "Client/Private/Effect_Tool_Workspace.cpp")
        commands = function_body(workspace, "void CEffect_Tool::Render_AuthoringResourceTree(")
        self.assertIn("Preview_EffectResource(key, status, command.iDurationMs)", commands)
        self.assertNotIn("pSequencer->Preview(", commands)
        transport = read(ROOT / "Client/Private/Tools/Effect/EffectPreviewPlayback.cpp")
        begin = function_body(transport, "bool CEffectAuthoringSequencer::Begin_Model()")
        no_model = begin.index("m_SelectedSequence.empty()) return true;")
        validated = begin.index("Model target changed.", no_model)
        self.assertNotIn("Claim_EffectPreviewModelClock", begin[no_model:validated])
        self.assertLess(validated, begin.index("Claim_EffectPreviewModelClock();", validated))
        self.assertLess(begin.index("!model.Begin("), begin.index("Claim_EffectPreviewModelClock();", begin.index("auto& model =")))
        stop = function_body(transport, "void CEffectAuthoringSequencer::Stop()")
        self.assertIn("Release_EffectPreviewModelClock();", stop)
        release = function_body(transport, "void CEffectAuthoringSequencer::Release_EffectPreviewModelClock()")
        self.assertLess(release.index("s_pModelClockOwner != this"), release.index("Restore_CharacterPreviewStance()"))
        self.assertIn("Release_Row(row)", stop)

    def test_sequencer_transport_respects_the_raid_and_effect_preview_owners(self) -> None:
        session = read(ROOT / "Client/Private/Tools/Sequencer/AuthoringPreviewSession.cpp")
        guard = function_body(session, "bool CAuthoringPreviewSession::Can_ControlSequencerPreviewClock(")
        self.assertIn("!player->Preview_IsServerClock() && !player->Preview_IsModelReference()", guard)
        stop = function_body(session, "void CAuthoringPreviewSession::Stop(")
        self.assertLess(stop.index("m_eCompositionPreviewOwner != owner"), stop.index("m_pRecoveryCameraPreview->Stop()"))
        self.assertLess(stop.index("!Can_ControlSequencerPreviewClock("), stop.index("backends.player->Stop_Preview()"))
        requests = read(ROOT / "Client/Private/Tools/Sequencer/SequencerPreviewRequests.cpp")
        for function in ("Update_WorkbenchTransport", "Update_SequencerTransport"):
            self.assertIn("Can_ControlSequencerPreviewClock(", function_body(requests, f"void CDevTool_Manager::{function}("))
        sampling = read(ROOT / "Client/Private/Tools/Sequencer/SequencerPreviewSampling.cpp")
        frame = function_body(sampling, "void CDevTool_Manager::Sample_SequencerPreview(")
        self.assertLess(frame.index("Can_ControlSequencerPreviewClock("), frame.index("Consume_FailedPreview("))
        raid = read(ROOT / "Client/Private/KoukuSaydonPresentationPlayer.cpp")
        model = function_body(raid, "bool Client::CKoukuSaydonPresentationPlayer::Begin_ModelReferencePreview(")
        self.assertLess(model.index("if (Preview_IsServerClock())"), model.index("Begin_BundlePreview("))

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 menu.groups 호출 경로를 검사한다.
    def test_f1_has_separate_versioned_buttons_and_focus_options(self) -> None:
        developer_tools = function_body(
            self.source, "void CDevTool_Manager::Render_DeveloperTools()"
        )
        # V1/V2 버튼은 Debug와 Release 양쪽에 있고, 명시적 입력 소유자 선택기는 Debug 창에 있다.
        self.assertIn("Render_ToolCell(entry.label, entry.tool)", developer_tools)
        self.assertIn("Get_DeveloperFocusOptions()", developer_tools)
        menu = self.registry.split("Registrations[] = {", 1)[1].split("};", 1)[0]
        release_menu = re.sub(r"#ifdef _DEBUG.*?#endif", "", menu, flags=re.DOTALL)
        for tool, label, rank in (("EFFECT", "Effect Tool V1", 11), ("EFFECT_V2", "Effect Tool V2", 12)):
            for source in (menu, release_menu):
                rows = [line for line in source.splitlines() if f".tool = Tool::{tool}," in line]
                self.assertEqual(1, len(rows))
                self.assertIn(f'.label = "{label}"', rows[0])
                self.assertIn(f".focusOrder = {rank}", rows[0])
                self.assertNotIn(".inHub = false", rows[0])
        self.assertCountEqual(range(1, 21), [int(rank) for rank in re.findall(r"\.focusOrder = (\d+)", menu)])

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 re.findall의 동작을 시험한다.
    def test_resource_inventory_preserves_each_effect_authoring_owner(self) -> None:
        refresh = function_body(self.source, "void DEVELOPER_RESOURCE_FILES::Refresh()")
        roots = re.findall(
            r'\{\s*"Effect Resource",\s*"(Resources|Data)",\s*(.*?),'
            r'\s*"([^"]+)",\s*DEBUG_TOOL::(\w+)\s*\}', refresh, re.DOTALL)
        self.assertEqual(4, len(roots))
        self.assertEqual({"EFFECT", "EFFECT_V2"}, {row[3] for row in roots})
        self.assertEqual({"Resources/Effect", "Data/Effects/Authored",
                          "Data/Effects/Assemblies", "Data/Effects/V2"}, {row[2] for row in roots})
        self.assertIn("CRuntimeAssetRoot::Get_ResourceRoot()", refresh)
        self.assertIn("CProjectDataRoot::Get()", refresh)
        self.assertIn("file.eTool = root.eTool", refresh)
        self.assertIn("file.strRelativePath = string(root.pStablePrefix)", refresh)
        open_file = function_body(self.source, "void CDevTool_Manager::Open_DebugResourceFile(")
        self.assertIn("const DEVELOPER_RESOURCE_FILES::DEBUG_RESOURCE_FILE& file = m_ResourceFiles.m_DebugResourceFiles[iFile]", open_file)
        self.assertIn("Open_DebugTool(file.eTool)", open_file)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 refresh.count 호출 경로를 검사한다.
    def test_v2_data_files_route_to_v2_while_v1_roots_keep_v1(self) -> None:
        refresh = function_body(
            self.source, "void DEVELOPER_RESOURCE_FILES::Refresh()"
        )
        self.assertEqual(refresh.count('{ "Effect Resource",'), 4)
        for prefix in (
            '"Resources/Effect", DEBUG_TOOL::EFFECT',
            '"Data/Effects/Authored", DEBUG_TOOL::EFFECT',
            '"Data/Effects/Assemblies", DEBUG_TOOL::EFFECT',
            '"Data/Effects/V2", DEBUG_TOOL::EFFECT_V2',
        ):
            self.assertIn(prefix, refresh)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_retired_composition_alias_does_not_collapse_the_v2_entry(self) -> None:
        ensure = function_body(self.source, "HRESULT CDevTool_Manager::Activate_DebugTool(")
        self.assertIn("Activate_DebugTool(entry->activationParent, bShowWindow)", ensure)
        alias = next(row for row in self.registry.splitlines() if ".tool = Tool::EFFECT_COMPOSITION," in row)
        self.assertIn(".activationParent = LegacyEffectParent", alias)
        self.assertIn(".windowAlias = Tool::EFFECT", alias)
        self.assertIn(".inHub = false", alias)
        self.assertRegex(self.registry, r"(?s)#ifdef _DEBUG[^#]*LegacyEffectParent = Tool::EFFECT;.*?#else[^#]*LegacyEffectParent = Tool::NONE;")
        self.assertNotIn("m_pEffectCompositionWorkbench", self.header + self.source)
        developer_tools = function_body(self.source, "void CDevTool_Manager::Render_DeveloperTools()")
        self.assertNotIn('Render_ToolCell("Effect Composition Workbench"', developer_tools)

    # unittest가 이 테스트 메서드를 실행한다. constructor 안에 forbidden가 없는지 확인한다.
    def test_cpu_v2_pane_reuses_existing_resource_and_detail_editors(self) -> None:
        tool = read(ROOT / "Client/Private/Effect_Tool_V2.cpp")
        constructor = function_body(tool, "CEffect_Tool_V2::CEffect_Tool_V2(")
        for forbidden in ("Scan_Resources", "Request_Preview", "Prewarm", "Add_GameObject"):
            self.assertNotIn(forbidden, constructor)
        picker = function_body(tool, "void CEffect_Tool_V2::Render_CompositionResources(")
        for token in ("if (!m_bScanned) Scan_Resources()", "Render_SlotCards()",
                      "Render_ResourceBrowser()", "document.Desc.strMeshAssetId = slots",
                      "document.Desc.TextureAssetIds[i] = slots", "= previousBindings",
                      "m_eType = previousType", "m_eSelectedSlot = previousSlot"):
            self.assertIn(token, picker)
        pane = read(ROOT / "Client/Private/EffectAuthoringV2Pane.cpp")
        self.assertIn("m_Editor.Render_CompositionResources(*document)", pane)
        self.assertIn("m_Editor.Render_DraftDetail(*document)", pane)
        pane_open = function_body(pane, "bool CEffectAuthoringV2Pane::Open(")
        self.assertIn("m_Edit.Load(", pane_open)
        for forbidden in ("Spawn_Preview", "Prewarm", "Add_GameObject", "Reload_BossValtan"):
            self.assertNotIn(forbidden, pane_open)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 transition.index 호출 경로를 검사한다.
    def test_both_effect_previews_release_before_level_transition_and_shutdown(self) -> None:
        transition = function_body(self.source, "void CClientLevel_Manager::Apply_LevelRequest(")
        self.assertLess(transition.index("Prepare_LevelTransition()"), transition.index("Enter_LoadingLevel("))
        deactivate = function_body(self.source, "void CDevTool_Manager::Deactivate_Authoring()")
        before_level = function_body(self.source, "void CDevTool_Manager::Prepare_LevelTransition()")
        for body in (before_level, deactivate):
            self.assertIn("m_ToolWorkspace.Find_Effect()->Deactivate_AuthoringWorkspace()", body)
            self.assertIn("m_ToolWorkspace.Find_EffectV2()->Deactivate()", body)
        shutdown = function_body(self.source, "void CMainApp::Free()")
        self.assertLess(shutdown.index("Deactivate_Authoring()"), shutdown.index("Release_RaidPlayer()"))


    # unittest가 발견해 실행하는 계약 검사다. 본문에서 deactivate.index 호출 경로를 검사한다.
    def test_v2_keeps_cpu_and_native_drafts_across_its_own_visibility_edge(self) -> None:
        source = read(ROOT / "Client/Private/Effect_Tool_V2.cpp")
        header = read(ROOT / "Client/Public/Effect_Tool_V2.h")
        deactivate = function_body(source, "void CEffect_Tool_V2::Deactivate()")
        self.assertIn("m_pAuthoringSequencer->Stop()", deactivate)
        self.assertLess(deactivate.index("Capture_PreviewDocument(nativeDraft)"),
                        deactivate.index("pPreview->Finish()"))
        self.assertLess(deactivate.index("m_PreservedNativeDraft = std::move(nativeDraft)"),
                        deactivate.index("m_pPreview.reset()"))
        for forbidden in ("m_pAuthoringPane.reset", "m_PreservedNativeDraft.reset", "m_Group ="):
            self.assertNotIn(forbidden, deactivate)
        capture = function_body(source, "bool CEffect_Tool_V2::Capture_PreviewDocument(")
        for token in ("preview->Params()", "preview->PivotWorld()", "preview->Part_Visible(part)",
                      "preview->Part_BaseAssetId(part)", "document.strAnimationClip"):
            self.assertIn(token, capture)
        restore = function_body(source, "bool CEffect_Tool_V2::Restore_NativeDraft()")
        self.assertIn("if (!Spawn_Preview(draft.Desc, draft.Parts, draft.strAnimationClip))", restore)
        self.assertLess(restore.index("m_eType = draft.eType"), restore.index("Spawn_Preview("))
        failed_restore = function_body(restore, "if (!Spawn_Preview(")
        self.assertIn("m_eType = previousType", failed_restore)
        self.assertIn("return false;", failed_restore)
        self.assertNotIn("m_PreservedNativeDraft.reset()", failed_restore)
        self.assertLess(restore.index("Spawn_Preview("), restore.index("m_PreservedNativeDraft.reset()"))
        self.assertIn("void Activate() { m_bNativeRestorePending = true; }", header)
        ensure = function_body(self.source, "HRESULT CDevTool_Manager::Activate_DebugTool(")
        v2_case = function_body(self.registry, "static HRESULT EffectV2(")
        self.assertIn("m_ToolWorkspace.Open_EffectV2(", v2_case)
        open_v2 = function_body(self.source, "void CToolWorkspace::Open_EffectV2(")
        self.assertIn("m_pEffectToolV2->Activate()", open_v2)
        render = function_body(source, "void CEffect_Tool_V2::Render()")
        self.assertIn("Restore_NativeDraft()", render)

    # unittest가 이 테스트 메서드를 실행한다. workspace 안에 token가 있는지 확인한다.
    def test_v2_renders_its_cpu_editor_sequencer_and_native_controls(self) -> None:
        source = read(ROOT / "Client/Private/Effect_Tool_V2.cpp")
        configure = function_body(source, "void CEffect_Tool_V2::Configure_AuthoringWorkspace(")
        self.assertIn("make_unique<CEffectAuthoringV2Pane>(*this)", configure)
        self.assertIn('"effect.sequence.v2.default"', configure)
        self.assertIn("Set_V2Pane(*m_pAuthoringPane)", configure)
        sequence = read(ROOT / "Client/Private/EffectAuthoringSequencer.cpp")
        snapshot = function_body(sequence, "bool CEffectAuthoringSequencer::Load_SequenceSnapshot(")
        self.assertIn("m_pV2Pane->Owns_Resource(row.key)", snapshot)
        self.assertLess(snapshot.index("m_pV2Pane->Snapshot("), snapshot.index("Load_ResourceSnapshot("))
        self.assertNotIn("bind_front", configure)
        workspace = function_body(source, "void CEffect_Tool_V2::Render_AuthoringWorkspace()")
        for token in ('"Effect Tool V2###EffectToolV2"', "m_pAuthoringPane->Render_ToolContents()",
                      "m_pAuthoringPane->Render_DetailContents()", "m_pAuthoringPane->Render_ResourceContents()",
                      "m_pAuthoringSequencer->Render_ModelView()",
                      'Render_Sequencer("Sequencer V2###EffectAuthoringV2")'):
            self.assertIn(token, workspace)
        render = function_body(source, "void CEffect_Tool_V2::Render()")
        for token in ("Render_AuthoringWorkspace()", '"Effect Resource Library"',
                      "Render_TuningPanel()", "Render_AttachWindow()", "Render_GroupWindow()"):
            self.assertIn(token, render)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 save.index 호출 경로를 검사한다.
    def test_effect_composition_save_validates_cpu_drafts_without_gpu_or_animation_admission(self) -> None:
        session = read(ROOT / "Client/Private/EffectEditingSession.cpp")
        save = function_body(session, "bool CEffectEditingSession::Save(")
        first_write = save.index("CEffectV2Document::Write_AtomicFile(")
        for token in ("CEffectV2Document::Parse_Document(", "CEffectV2Document::Parse_Group(",
                      "current != write.before"):
            self.assertLess(save.index(token), first_write)
        self.assertIn("current != write.after", save)
        self.assertIn("write.before, error", save)
        self.assertIn("m_GroupBaseline = groupText", save)
        self.assertIn("CEffectV2Runtime::Invalidate_Caches()", save)
        self.assertLess(first_write, save.index("m_Dirty = false"))
        for forbidden in ("Play_Group(", "Prewarm(", "Add_GameObject", "->Clone(",
                          "EnsureDebugTool(", "Reload_BossValtan", "Animation_Count(",
                          "m_pDevice", "m_pContext"):
            self.assertNotIn(forbidden, save)

        legacy = read(ROOT / "Client/Private/Effect_Tool_V2.cpp")
        legacy_save = function_body(legacy, "bool_t CEffect_Tool_V2::Save_Document()")
        legacy_write = legacy_save.index("CEffectV2Document::Write_AtomicFile(")
        capture = function_body(legacy, "bool CEffect_Tool_V2::Capture_PreviewDocument(")
        self.assertIn("document.strDisplayName = m_strLoadedDocumentDisplayName", capture)
        for token in ("Capture_PreviewDocument(Document)",
                      "CEffectV2Document::Parse_Document(strBytes, Validated, strError)",
                      "Read_DocumentSource(Path, strCurrentBytes, bExists, strError)"):
            self.assertLess(legacy_save.index(token), legacy_write)
        loaded = function_body(legacy_save, "if (strEffectId == m_strLoadedDocumentId)")
        stale = function_body(loaded, "if (!bExists || strCurrentBytes != m_strLoadedDocumentBytes)")
        self.assertIn("return false;", stale)
        self.assertIn("return false;", function_body(legacy_save, "else if (bExists)"))
        self.assertLess(legacy_save.index("else if (bExists)"), legacy_write)
        for token in ("m_strLoadedDocumentId = strEffectId", "m_strLoadedDocumentBytes = strBytes",
                      "m_strLoadedDocumentDisplayName = Document.strDisplayName"):
            self.assertLess(legacy_write, legacy_save.index(token))
        legacy_load = function_body(legacy, "bool_t CEffect_Tool_V2::Load_Document(")
        stages = [legacy_load.index(token) for token in (
            "CEffectV2Document::Is_ValidEffectId(strEffectId)", "Read_DocumentSource(",
            "CEffectV2Document::Parse_Document(strBytes, Document, strError)",
            "Document.strEffectId != strEffectId", "Spawn_Preview(",
            "m_strLoadedDocumentId = strEffectId")]
        self.assertEqual(stages, sorted(stages))
        failed_spawn = function_body(legacy_load, "if (!Spawn_Preview(")
        self.assertIn("return false;", failed_spawn)
        for token in ("m_strLoadedDocumentId", "m_strLoadedDocumentDisplayName", "m_strLoadedDocumentBytes"):
            self.assertNotIn(token, failed_spawn)
        self.assertIn("m_strLoadedDocumentDisplayName = Document.strDisplayName", legacy_load)
        self.assertIn("m_strLoadedDocumentBytes = std::move(strBytes)", legacy_load)
        reader = function_body(legacy, "bool_t CEffect_Tool_V2::Read_DocumentSource(")
        self.assertIn("ifstream Input(Path, std::ios::binary)", reader)
        self.assertIn("strOutBytes.assign(std::istreambuf_iterator<char>(Input)", reader)
        self.assertIn("return false;", function_body(reader, "if (Input.bad())"))

    # unittest가 발견해 실행하는 계약 검사다. configure에서 'CEffect_Tool_V2'의 부재를 확인한다.
    def test_v1_workspace_does_not_own_or_switch_to_a_v2_editor(self) -> None:
        v1_header = read(ROOT / "Client/Public/Effect_Tool.h")
        v1_source = read(ROOT / "Client/Private/Effect_Tool.cpp")
        workspace = read(ROOT / "Client/Private/Effect_Tool_Workspace.cpp")
        for forbidden in ("m_pAuthoringV2", "m_pLegacyV2", "m_bLegacyV2Window",
                          "m_bAuthoringV2Selected", "Render_AuthoringOwnerSelector"):
            self.assertNotIn(forbidden, v1_header + v1_source + workspace)
        configure = function_body(workspace, "void CEffect_Tool::Configure_AuthoringWorkspace(")
        self.assertNotIn("CEffect_Tool_V2", configure)
        self.assertIn("Create_CompositionSequencer(", configure)
        create = function_body(read(ROOT / "Client/Private/Effect_Tool_Workspace.cpp"),
                               "CEffect_Tool::Create_CompositionSequencer(")
        self.assertIn("make_shared<CEffectAuthoringSequencer>", create)
        self.assertRegex(create, r"sequenceId,\s*this\s*\)")
        sequence = read(ROOT / "Client/Private/EffectAuthoringSequencer.cpp")
        for method in ("Create_AuthoringOccurrence", "Release_AuthoringOccurrence",
                       "Resolve_AuthoringOccurrenceDocument", "Resolve_AuthoringSourceAnchors"):
            self.assertIn("m_pEffectTool->" + method + "(", sequence)
        self.assertNotIn("bind_front", create)
        self.assertNotIn("CEffect_Tool_V2", create)


if __name__ == "__main__":
    unittest.main()
