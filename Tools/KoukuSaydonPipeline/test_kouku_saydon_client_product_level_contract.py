#!/usr/bin/env python3
"""Focused source contract for the KoukuSaydon Client product level."""

from __future__ import annotations
import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import _cpp_code_mask, cpp_function_definition, read_source_text


from pathlib import Path
import re
import unittest
import xml.etree.ElementTree as ET

from Tools.KoukuSaydonPipeline import project_kouku_saydon_composition as projector


ROOT = Path(__file__).resolve().parents[2]
AREA_ID = "LV_LUT_MIDNIGHTC_ED"
LEVEL = "KOUKUSAYDON_ARENA"


# 대표 호출 위치 · KoukuSaydonSharedEditorContractTests.setUpClass
# 프로젝트 소스를 우선 BOM을 허용하는 UTF-8로 읽는다. 디코딩에 실패한 C++ 구현·헤더·인라인 파일만 CP949로 다시 읽는다.
def read(relative: str) -> str:
    path = ROOT / relative
    try:
        return read_source_text(path, encoding="utf-8-sig")
    except UnicodeDecodeError:
        if path.suffix not in {".cpp", ".h", ".inl"}:
            raise
        return read_source_text(path, encoding="cp949")


class KoukuSaydonClientProductLevelContractTests(unittest.TestCase):
    maxDiff = 1500
    # unittest가 이 클래스의 첫 테스트 전에 실행한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.level_h = read("Client/Public/Level_KoukuSaydonArena.h")
        cls.level_cpp = read("Client/Private/Level_KoukuSaydonArena.cpp")
        cls.authoring_h = read("Client/Public/DevTool_Manager.h")
        cls.main_cpp = read("Client/Private/MainApp.cpp")
        cls.loader_h = read("Client/Public/Loader.h")
        cls.loader_cpp = read("Client/Private/Loader.cpp")
        cls.registry = read("Client/Private/LevelRegistry.cpp")
        cls.transition = read("Client/Private/LevelTransitionService.cpp")
        cls.character_select = read("Client/Private/Level_CharacterSelect.cpp")
        cls.character_select_h = read("Client/Public/Level_CharacterSelect.h")
        cls.workbench_h = read("Client/Public/KoukuSaydonActionWorkbench.h")
        cls.workbench_cpp = read("Client/Private/KoukuSaydonActionWorkbench.cpp")
        cls.composition_cpp = read(
            "Client/Private/KoukuSaydonCompositionDocument.cpp"
        )
        cls.boss_tool_cpp = read("Client/Private/KoukuSaydonBossTool.cpp")
        cls.character_preview_cpp = read(
            "Client/Private/CharacterPreviewPanel.cpp"
        )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 projector.load_json 호출 경로를 검사한다.
    def test_projected_animation_bindings_match_strict_client_reader(self) -> None:
        document = projector.load_json(ROOT / projector.SOURCE_PATH)
        admitted, _ = projector.prepare_publication(document, ROOT)
        product = projector.project_presentation(admitted, ROOT)
        service = read("Client/Private/Loading_BossKoukuSaydon.cpp")
        loader = service[service.index("bool Load_PresentationBindings(") :]
        header = service[service.index("bool Has_BindingDocumentProperties("):service.index("bool Is_StableToken(")]

        # 호출 위치 · KoukuSaydonClientProductLevelContractTests.test_projected_animation_bindings_match_strict_client_reader
        # 이 단계에서 frozenset에 전달하고 그 결과를 반환한다.
        def declared_fields(guard, name):
            match = re.search(r"\b" + name + r"\s*=\s*\{([^}]+)\}", guard)
            self.assertIsNotNone(match)
            return frozenset(re.findall(r'"([^"\n]+)"', match.group(1)))

        required = declared_fields(header, "required")
        optional = declared_fields(header, "optional")
        # Compare today's real producer output with the reader's allowed fields.
        # New companion tables must not silently discard every animation row.
        self.assertTrue(product["bindings"])
        self.assertTrue(required <= product.keys() <= required | optional)
        for removed in ((), ("patterns",), ("lightResourceRevision",),
                        ("patterns", "lightResourceRevision")):
            with self.subTest(legacy_without=removed):
                keys = frozenset(key for key in product
                                 if key not in (*removed, "folders", "bundles"))
                self.assertTrue(required <= keys <= required | optional)
                self.assertFalse(keys | {"unexpectedField"} <= required | optional)
        row_guard = loader[loader.index("const auto hasAnimationFields"):loader.index("if (!hasAnimationFields())")]
        row_required = declared_fields(row_guard, "required")
        row_optional = declared_fields(row_guard, "optional")
        for row in product["bindings"]:
            with self.subTest(action=row["actionId"]):
                self.assertTrue(row_required <= row.keys() <= row_required | row_optional)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 projector.load_json 호출 경로를 검사한다.
    def test_authored_summons_have_admitted_client_body_types(self) -> None:
        document = projector.load_json(ROOT / projector.SOURCE_PATH)
        replication = read("Client/Private/ClientReplication.cpp")
        predicate = cpp_function_definition(
            replication, "Is_KoukuSaydonDependentArchetype"
        )
        admitted = set(re.findall(r'archetypeId\s*==\s*"([^"\n]+)"', predicate))
        actual_summons = []
        for pattern in document["patterns"]:
            for occurrence in pattern.get("summonOccurrences", []):
                if occurrence.get("patternSpawns"):
                    metadata = projector._pattern_target_metadata(pattern)
                    archetype = projector.GATE_TARGETS[
                        (metadata["gateId"], metadata["actorProfileId"])
                    ][1]
                    actual_summons.append((occurrence["occurrenceId"], archetype))
        self.assertTrue(actual_summons)
        for occurrence_id, archetype in actual_summons:
            with self.subTest(occurrence=occurrence_id, archetype=archetype):
                self.assertIn(archetype, admitted)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 re.search의 동작을 시험한다.
    def test_registry_owns_exact_product_identity(self) -> None:
        descriptor = re.search(
            rf"LEVEL::{LEVEL},\s*CLIENT_LEVEL_KIND::PRODUCT,\s*"
            rf'"raid\.kouku-saydon\.arena",\s*"{AREA_ID}",\s*'
            r'"scene\.koukusaydon\.g1\.base\.v1",\s*MakeFullMapScope\(\),\s*'
            r"CreateKoukuSaydonArena\s*,?\s*\}",
            self.registry,
        )
        self.assertIsNotNone(descriptor)
        self.assertIn('#include "Level_KoukuSaydonArena.h"', self.registry)
        self.assertIn("CLevel_KoukuSaydonArena::Create", self.registry)

    # 목적지 선택은 Loader가 한 번만 한다. 맵을 쓰는 레벨은 자기 descriptor를 준비 함수에 넘긴다.
    def test_loader_dispatches_all_destinations_directly(self) -> None:
        destinations = {
            "LOBBY": "Lobby",
            "CHARACTER_SELECT": "CharacterSelect",
            "BERN": "Bern",
            "VALTAN_ARENA": "ValtanArena",
            "KOUKUSAYDON_ARENA": "KoukuSaydonArena",
            "DEVELOPMENT": "Development",
            "MAHARAKA": "Maharaka",
            "COLOSSEUM": "Colosseum",
        }
        dispatch = _cpp_code_mask(cpp_function_definition(self.loader_cpp, "HRESULT CLoader::Start_LevelLoading"))
        self.assertRegex(dispatch, r"switch\s*\(\s*m_eNextLevelID\s*\)")
        self.assertNotIn("CLevelRegistry", dispatch)
        self.assertCountEqual(re.findall(r"case\s+LEVEL::(\w+)\s*:", dispatch), destinations)
        branches = re.findall(
            r"case\s+LEVEL::(\w+)\s*:\s*(?:\{\s*)?return\s+Ready_For_(\w+)\s*\(\s*\)\s*;",
            dispatch,
        )
        self.assertCountEqual(branches, destinations.items())
        self.assertRegex(dispatch, r"default\s*:\s*(?:\{\s*)?return\s+E_INVALIDARG\s*;")

        registry = _cpp_code_mask(cpp_function_definition(self.registry, "CLevelRegistry::Find("))
        factories = re.findall(r"LEVEL::(\w+),\s*CLIENT_LEVEL_KIND::\w+,(?:(?!LEVEL::).)*?\bCreate(\w+)\b",
                               registry, re.DOTALL)
        self.assertCountEqual(factories, destinations.items())
        declarations = _cpp_code_mask(self.loader_h)
        for level, suffix in destinations.items():
            with self.subTest(level=level):
                method = f"Ready_For_{suffix}"
                self.assertRegex(declarations, rf"HRESULT\s+{method}\s*\(\s*\)\s*;")
                body = _cpp_code_mask(cpp_function_definition(self.loader_cpp, f"HRESULT CLoader::{method}("))
                if level == "LOBBY":
                    self.assertNotIn("Ready_RequiredMap(", body)
                    continue
                lookup = re.search(rf"\b(\w+)\s*=\s*CLevelRegistry::Find\(\s*LEVEL::{level}\s*\)", body)
                self.assertIsNotNone(lookup)
                self.assertRegex(body[lookup.end():], rf"Ready_RequiredMap\([^,]+,\s*\*{lookup.group(1)}\s*\)")

    # Registry는 맵 범위와 실제 레벨 생성을 제공한다. Loader 준비 함수로 되돌아갈 통로는 두지 않는다.
    def test_registry_keeps_map_and_factory_without_loader_callbacks(self) -> None:
        registry_h = _cpp_code_mask(read("Client/Public/LevelRegistry.h"))
        registry_cpp = _cpp_code_mask(self.registry)
        for source in (registry_h, registry_cpp, _cpp_code_mask(self.loader_h), _cpp_code_mask(self.loader_cpp)):
            self.assertNotRegex(source, r"\b(?:pLoad|Execute_Load)\b|\bfriend\s+class\s+CLevelRegistry\b")
        self.assertNotRegex(registry_h + registry_cpp, r"\bCLoader\b|\bReady_For_\w+")
        self.assertRegex(registry_h, r"\bCREATE_FUNCTION\s+pCreate\b")
        create = cpp_function_definition(registry_cpp, "CLevelRegistry::Create_Level(")
        self.assertRegex(create, r"\bFind\(\s*eLevel\s*\)")
        self.assertRegex(create, r"return\s+\w+->pCreate\s*\(")
        required_map = _cpp_code_mask(cpp_function_definition(self.loader_cpp, "HRESULT CLoader::Ready_RequiredMap("))
        self.assertRegex(
            required_map,
            r"return\s+Ready_MapArea\(\s*iLevelIndex,\s*entry\.pMapAreaId,\s*entry\.MapLoadScope\s*\)\s*;",
        )

    # 맵과 승인된 캐릭터를 준비한 뒤 쿠크 모델을 등록해야 준비된 자원을 레벨에 넘길 수 있다.
    def test_loader_stages_map_player_and_exact_server_boss_presentation(self) -> None:
        body = cpp_function_definition(self.loader_cpp, "HRESULT CLoader::Ready_For_KoukuSaydonArena")
        self.assertLess(body.index("Ready_RequiredMap("), body.index("Ready_PlayableCharacter("))
        self.assertLess(
            body.index("Ready_PlayableCharacter("),
            body.index("Ready_KoukuSaydonPresentation("),
        )
        self.assertIn(f"LEVEL::{LEVEL}", body)
        self.assertIn("CLoading_Npc::Begin_LevelLoad", body)
        self.assertIn("CLoading_NpcPlacement::Begin_LevelLoad", body)
        self.assertIn("CLoading_Monster::Begin_LevelLoad", body)
        self.assertEqual(1, body.count("Ready_KoukuSaydonPresentation("))
        prepare_boss = cpp_function_definition(
            read("Client/Private/Loading_Boss.cpp"),
            "HRESULT CLoader::Ready_KoukuSaydonPresentation",
        )
        self.assertEqual(1, prepare_boss.count("CLoading_BossKoukuSaydon::Ensure_Prototypes"))
        self.assertIn("BossPrototype::KOUKU_ARCHETYPE", prepare_boss)
        self.assertIn('KOUKU_ARCHETYPE = "BOSS_KOUKUSAYDON_G1_KOUKU"',
                      read("Client/Private/Loading_BossPrototype.h"))
        self.assertEqual(1, body.count("Ready_DeployPropArea"))
        self.assertLess(body.index("Ready_DeployPropArea"), body.index("rollback.Commit()"))
        self.assertNotIn("CDeployPropRuntime::Ensure_AreaPrototypes", self.level_cpp)
        self.assertIn("m_DeployRuntime.Load_Area", self.level_cpp)
        for forbidden in (
            "Ready_ValtanPresentation",
            "SpawnWorldEntity",
            "Play_Pattern",
        ):
            self.assertNotIn(forbidden, body)

    # unittest가 발견해 실행하는 계약 검사다. self.level_cpp에서 's_pActiveInstance'의 존재를 확인한다.
    def test_level_consumes_server_replication_and_never_local_spawns(self) -> None:
        self.assertIn("CMapAssetManager m_MapAssetManager", self.level_h)
        self.assertIn("CClientReplication m_Replication", self.level_h)
        self.assertIn("CPlayerController m_PlayerController", self.level_h)
        self.assertIn("Get_Active()", self.level_h)
        self.assertIn("s_pActiveInstance", self.level_cpp)
        self.assertIn(AREA_ID, self.level_cpp)
        self.assertIn("m_MapAssetManager.Load_Area", self.level_cpp)
        self.assertIn("m_Replication.Initialize", self.level_cpp)
        self.assertIn("m_Replication.Update", self.level_cpp)
        self.assertIn("CNetworkPlayerCommandSink", self.level_cpp)
        self.assertIn("Pump_ServerApprovedWorldTransfer", self.level_cpp)
        self.assertIn("Bind_CameraToLocalCharacter", self.level_cpp)
        preview_start = self.level_cpp.index("::Create_CompositionPreviewActor(")
        preview_end = self.level_cpp.index("::Release_CompositionPreviewActor(", preview_start)
        preview = self.level_cpp[preview_start:preview_end]
        self.assertIn('L"Layer_KoukuCompositionPreview"', preview)
        self.assertIn("Resolve_ActorProfileForPlacement", preview)
        self.assertEqual(1, preview.count("Add_GameObject_to_Layer"))
        product = self.level_cpp[:preview_start] + self.level_cpp[preview_end:]
        self.assertEqual(2, product.count("Add_GameObject_to_Layer"))
        self.assertIn('TEXT("Prototype_GameObject_TriggerBox")', product)
        self.assertIn('TEXT("Prototype_GameObject_Camera_Free")', self.level_cpp)
        for forbidden in (
            "Prototype_GameObject_Character",
            "Prototype_GameObject_Valtan",
            "ValtanBossTool",
            "Play_Pattern",
        ):
            self.assertNotIn(forbidden, self.level_cpp)
        self.assertNotRegex(self.level_cpp, r"\bCValtan\b")

    # unittest가 발견해 실행하는 계약 검사다. self.level_h에서 'Request_StageTeleport'의 존재를 확인한다.
    def test_stage_teleport_is_typed_and_fail_closed_without_markers(self) -> None:
        self.assertIn("shared_ptr<IWorldEntityCommandSink>", self.level_h)
        self.assertIn("Request_StageTeleport", self.level_h)
        start = self.level_cpp.index(
            "bool_t Client::CLevel_KoukuSaydonArena::Request_StageTeleport"
        )
        end = self.level_cpp.index(
            "HRESULT Client::CLevel_KoukuSaydonArena::Ready_Layer_Camera", start
        )
        body = self.level_cpp[start:end]
        empty_guard = body.index("m_StageMarkerPlacementIds.empty()")
        sink_call = body.index("m_pWorldEntityCommandSink->Request_StageTeleport")
        self.assertLess(empty_guard, sink_call)
        self.assertIn("m_StageMarkerPlacementIds.contains", body)
        self.assertNotIn("Set_State", body)
        self.assertNotIn("Set_Position", body)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 body.index 호출 경로를 검사한다.
    def test_f1_arena_tabs_submit_runtime_stage_marker_identity(self) -> None:
        self.assertIn('#include "Level_KoukuSaydonArena.h"', self.main_cpp)
        body = cpp_function_definition(
            self.main_cpp,
            "void DEVELOPER_ARENA_CONTROLS::Render_ServerState(",
        )

        for token in (
            'ImGui::BeginTabBar("##ServerArenaActiveTabs")',
            'ImGui::BeginTabItem("Valtan")',
            'ImGui::BeginTabItem("KoukuSaydon")',
            "LEVEL::KOUKUSAYDON_ARENA",
            "CLevel_KoukuSaydonArena::Get_Active()",
            "pKoukuArena->Get_StageMarkers()",
            "marker.strPlacementId",
            "pKoukuArena->Request_StageTeleport",
            "m_strKoukuStageTeleportStatus",
        ):
            self.assertIn(token, body)

        # Valtan 탭의 상태 제어는 공용 helper가 소유하므로 위임과 실제 preset을 함께 확인한다.
        valtan_tab = body[
            body.index('ImGui::BeginTabItem("Valtan")'):
            body.index('ImGui::BeginTabItem("KoukuSaydon")')
        ]
        self.assertIn("LEVEL::VALTAN_ARENA", valtan_tab)
        self.assertIn("Render_ValtanState(workbenches);", valtan_tab)
        valtan_controls = cpp_function_definition(
            self.main_cpp,
            "void DEVELOPER_ARENA_CONTROLS::Render_ValtanState(",
        )
        self.assertIn("Render_ValtanPreset(workbenches", valtan_controls)
        valtan_controls += cpp_function_definition(
            self.main_cpp, "void DEVELOPER_ARENA_CONTROLS::Render_ValtanPreset("
        )
        for token in (
            "VALTAN_ARENA_PRESET::FRESH",
            "VALTAN_ARENA_PRESET::CIRCLE_WALLS_GONE",
            "VALTAN_ARENA_PRESET::THREE_OCLOCK_BROKEN",
            "VALTAN_ARENA_PRESET::NINE_OCLOCK_BROKEN",
            "VALTAN_ARENA_PRESET::BOTH_SIDES_BROKEN",
            "workbenches.ValtanBoss()->Set_ServerArenaPreset(",
        ):
            self.assertIn(token, valtan_controls)

        self.assertIn(
            "uint32_t m_iNextKoukuStageTeleportRequestSequence = 1u;",
            read("Client/Public/DeveloperPanelState.h"),
        )
        capture = body.index(
            "const std::uint32_t requestSequence ="
        )
        advance = body.index(
            "++m_iNextKoukuStageTeleportRequestSequence", capture
        )
        submit = body.index("pKoukuArena->Request_StageTeleport", capture)
        self.assertLess(capture, advance)
        self.assertLess(advance, submit)
        self.assertIn(
            "0u == m_iNextKoukuStageTeleportRequestSequence", body
        )
        self.assertIn(
            "(std::numeric_limits<std::uint32_t>::max)()", body
        )

        for forbidden in (
            "stage.kouku.sl01",
            "stage.kouku.sl02",
            "stage.kouku.sl03",
            "stage.kouku.sl04",
            "stage.kouku.sl05",
            "Set_State",
            "Set_Position",
        ):
            self.assertNotIn(forbidden, body)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 project_path.read_text 호출 경로를 검사한다.
    def test_server_world_mapping_and_project_registration_are_exact(self) -> None:
        self.assertRegex(
            self.transition,
            rf"case WORLD_ID::KOUKUSAYDON_ARENA:\s*targetLevel = LEVEL::{LEVEL};",
        )
        project_path = ROOT / "Client/Default/Client.vcxproj"
        filters_path = ROOT / "Client/Default/Client.vcxproj.filters"
        ET.parse(project_path)
        ET.parse(filters_path)
        project = project_path.read_text(encoding="utf-8-sig")
        filters = filters_path.read_text(encoding="utf-8-sig")
        for name in ("Level_KoukuSaydonArena.h", "Level_KoukuSaydonArena.cpp"):
            self.assertEqual(1, project.count(name))
            self.assertEqual(1, filters.count(name))

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 body.index 호출 경로를 검사한다.
    def test_character_select_consumes_transfer_before_replication(self) -> None:
        start = self.character_select.index(
            "void CLevel_CharacterSelect::Update_ServerArena()"
        )
        end = self.character_select.index(
            "void CLevel_CharacterSelect::Fail_ServerArena", start
        )
        body = self.character_select[start:end]
        transfer = body.index("Pump_ServerApprovedWorldTransfer")
        replication = body.index("m_Replication.Update")
        self.assertLess(transfer, replication)
        self.assertIn("LEVEL::CHARACTER_SELECT", body[:replication])

    # unittest가 이 테스트 메서드를 실행한다.
    def test_character_select_hands_live_socket_to_approved_target(self) -> None:
        self.assertIn(
            "bool_t m_preserveServerConnectionForTransfer = false;",
            self.character_select_h,
        )
        update_start = self.character_select.index(
            "void CLevel_CharacterSelect::Update_ServerArena()"
        )
        update_end = self.character_select.index(
            "void CLevel_CharacterSelect::Fail_ServerArena", update_start
        )
        update = self.character_select[update_start:update_end]
        self.assertRegex(
            update,
            r"REQUESTED\s*==\s*transferResult[\s\S]*"
            r"m_preserveServerConnectionForTransfer\s*=\s*true",
        )

        destructor_start = self.character_select.index(
            "CLevel_CharacterSelect::~CLevel_CharacterSelect()"
        )
        destructor_end = self.character_select.index(
            "HRESULT CLevel_CharacterSelect::Initialize()", destructor_start
        )
        destructor = self.character_select[destructor_start:destructor_end]
        self.assertRegex(
            destructor,
            r"if\s*\(!m_preserveServerConnectionForTransfer\)\s*"
            r"CNetworkManager::Get\(\)\.Close_ServerConnection\(\)",
        )

        return_start = self.character_select.index(
            "void CLevel_CharacterSelect::Return_ServerArenaToLobby"
        )
        return_end = self.character_select.index(
            "bool_t CLevel_CharacterSelect::Request_SelectedArenaSpawn", return_start
        )
        self.assertIn(
            "CNetworkManager::Get().Close_ServerConnection()",
            self.character_select[return_start:return_end],
        )

    # unittest가 발견해 실행하는 계약 검사다. self.composition_cpp에서 'KoukuSaydon/KoukuSaydonComposition.json'의 존재를 확인한다.
    def test_kouku_workbench_and_boss_tool_keep_exact_data_ownership(self) -> None:
        self.assertIn(
            "KoukuSaydon/KoukuSaydonComposition.json",
            self.composition_cpp,
        )
        self.assertIn(
            'L"Encounters/KoukuSaydon/KoukuSaydonEncounter.json"',
            self.boss_tool_cpp,
        )
        for source in (self.workbench_h, self.workbench_cpp, self.boss_tool_cpp):
            self.assertNotIn('#include "Valtan', source)
            self.assertNotIn("CValtan", source)
        self.assertNotIn("CNetworkManager", self.workbench_cpp)

    # unittest가 이 테스트 메서드를 실행한다. self.workbench_cpp 안에 token가 있는지 확인한다.
    def test_workbench_server_play_is_routed_through_the_kouku_boss_tool(self) -> None:
        for token in (
            'ImGui::Button("Publish All Patterns##PatternList")',
            'ImGui::Button("Complete Play (Server)")',
            "Consume_ServerPlayRequest",
        ):
            self.assertIn(token, self.workbench_cpp)

        frame = cpp_function_definition(self.main_cpp, "void CMainApp::Update(")
        self.assertIn("m_FrameHost->Update_PublishJobs();", frame)
        entry = cpp_function_definition(
            read("Client/Private/Tools/Sequencer/AuthoringPreviewUpdate.cpp"),
            "void CDevTool_Manager::Update_PublishJobs(",
        )
        self.assertIn(
            "if (auto* pattern = m_ActionWorkbenches.KoukuPattern(); "
            "pattern && pattern->Has_ServerPlayRequest() && !m_pKoukuRaidPlayback->Has_ActiveGate()) "
            "Update_ServerPlayRequests(*pattern);",
            " ".join(entry.split()),
        )
        router = cpp_function_definition(
            read("Client/Private/Tools/Sequencer/SequencerPreviewRequests.cpp"),
            "void CDevTool_Manager::Update_ServerPlayRequests(",
        )
        ensure = router.index("m_ActionWorkbenches.Ensure_KoukuBoss();")
        boss = router.index("auto& boss = *m_ActionWorkbenches.KoukuBoss();", ensure)
        self.assertIn(
            "if (workbench.Consume_ServerPlayRequest(targetId, sourceRevision)) "
            "accepted = boss.Play_PatternById(targetId, sourceRevision, m_strToolStatus);",
            " ".join(router[boss:].split()),
        )

    # unittest가 발견해 실행하는 계약 검사다. lock에서 'FILE_FLAG_DELETE_ON_CLOSE'의 존재를 확인한다.
    def test_composition_save_lock_is_crash_recoverable(self) -> None:
        lock_start = self.composition_cpp.index(
            "class COMPOSITION_WRITER_LOCK final"
        )
        lock_end = self.composition_cpp.index(
            "Client::CKoukuSaydonCompositionDocument::",
            lock_start,
        )
        lock = self.composition_cpp[lock_start:lock_end]
        destructor_start = lock.index("~COMPOSITION_WRITER_LOCK()")
        acquire_start = lock.index("bool_t Acquire", destructor_start)
        self.assertNotIn("DeleteFileW", lock[destructor_start:acquire_start])
        self.assertIn("FILE_FLAG_DELETE_ON_CLOSE", lock)
        self.assertIn("0u, nullptr, CREATE_NEW", lock)
        self.assertIn("DeleteFileW(m_Path.c_str())", lock)
        # G04: an empty or partly invalid composition still opens; the
        # projector, not the editor, rejects a PRODUCT set with no pattern.
        self.assertNotIn("document.Patterns.empty()", self.composition_cpp)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 details.index 호출 경로를 검사한다.
    def test_detail_combo_mutations_are_deferred_and_add_stage_stays_reachable(
        self,
    ) -> None:
        details = cpp_function_definition(
            self.workbench_cpp,
            "void Client::CKoukuSaydonActionWorkbench::Render_Details()",
        )
        pattern_details = stage_details = animation_details = details
        # 원래 inline 상세와 추출 후 상세를 같은 책임 범위로 검사한다.
        # helper를 사용하는 경우 호출 연결부터 확인해 무관한 함수의 문자열로 통과하지 않는다.
        if "Render_PatternProperties(" in details:
            for call in (
                "Render_PatternProperties(pattern, patternId)",
                "Render_StageProperties(pattern, patternId)",
                "Render_AnimationProperties(pattern, stage, patternId)",
            ):
                self.assertIn(call, details)
            self.assertLess(
                details.index("Render_StageProperties(pattern, patternId)"),
                details.index("if (nullptr == stage)"),
            )
            pattern_details = cpp_function_definition(
                self.workbench_cpp,
                "Client::CKoukuSaydonActionWorkbench::Render_PatternProperties(",
            )
            stage_details = cpp_function_definition(
                self.workbench_cpp,
                "Client::CKoukuSaydonActionWorkbench::Render_StageProperties(",
            )
            animation_details = cpp_function_definition(
                self.workbench_cpp,
                "Client::CKoukuSaydonActionWorkbench::Render_AnimationProperties(",
            )
        for deferred_selection, section in (
            ("requestedCategory", pattern_details),
            ("requestedAuthoringStatus", pattern_details),
            ("requestedStageKind", stage_details),
            ("requestedTargetStageId", animation_details),
        ):
            self.assertIn(deferred_selection, section)
        add_stage = stage_details.index('ImGui::Button("Add Stage")')
        selected_stage_guard = stage_details.index("if (nullptr == stage)")
        self.assertLess(add_stage, selected_stage_guard)

    # unittest가 발견해 실행하는 계약 검사다. placement에서 'Resolve_SceneCharacter'의 부재를 확인한다.
    def test_raid_arenas_use_registered_local_bodies_and_replication_placement(self) -> None:
        select = cpp_function_definition(
            self.character_preview_cpp,
            "bool_t Client::CCharacterPreviewPanel::Select_Asset(",
        )
        for token in (
            "bRaidCompositionPreview",
            "LEVEL::KOUKUSAYDON_ARENA",
            "LEVEL::VALTAN_ARENA",
            "Is_CompositionAnimationTargetAsset(asset.pAssetName)",
            "Try_ResolveRaidPreviewPlacement(",
            'TEXT("Layer_AnimationPreview")',
            "Server boss=UNCHANGED",
        ):
            self.assertIn(token, select)
        target_contract = read("Client/Public/CompositionAnimationResource.h")
        for asset in ("Valtan", "Valtan_Ghost_MN_RPBF_02", "MN_RPCT_00",
                      "MN_RPCT_05", "MN_RPCT_06", "MN_RPCZ_00"):
            self.assertIn(f'"{asset}"', target_contract)
        placement = cpp_function_definition(
            self.level_cpp,
            "bool_t Client::CLevel_KoukuSaydonArena::Try_Get_AuthoringPreviewPlacement(",
        )
        self.assertIn("m_Replication.Get_LocalCharacter()", placement)
        self.assertIn("Try_SampleTargetGround(", placement)
        self.assertNotIn("Resolve_SceneCharacter", placement)
        self.assertNotIn("Set_State(", placement)
        self.assertIn("CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(", self.workbench_cpp)
        self.assertNotIn("BOSS_BODY_PROFILE_ID", self.workbench_cpp)
        self.assertIn("Is_AppendAdmitted(source, outStatus)", self.workbench_cpp)


class KoukuSaydonSharedEditorContractTests(unittest.TestCase):
    """G05: one shared resource browser, typed transport, honest playback."""

    # unittest가 이 클래스의 첫 테스트 전에 실행한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.workbench_h = read("Client/Public/KoukuSaydonActionWorkbench.h")
        cls.workbench_cpp = read("Client/Private/KoukuSaydonActionWorkbench.cpp")
        cls.main_cpp = read("Client/Private/MainApp.cpp")
        cls.animation_h = read("Client/Public/Animation_Tool.h")
        cls.animation_cpp = read("Client/Private/Animation_Tool.cpp")
        cls.tree_h = read("Client/Public/CompositionResourceTree.h")
        cls.tree_cpp = read("Client/Private/CompositionResourceTree.cpp")
        cls.valtan_h = read("Client/Public/ValtanActionWorkbench.h")
        cls.valtan_cpp = read("Client/Private/ValtanActionWorkbench.cpp")
        cls.action_document_h = read(
            "Client/Public/KoukuSaydonAnimationActionDocument.h"
        )
        cls.action_document_cpp = read(
            "Client/Private/KoukuSaydonAnimationActionDocument.cpp"
        )
        cls.vcxproj = read("Client/Default/Client.vcxproj")
        cls.filters = read("Client/Default/Client.vcxproj.filters")

    # unittest가 발견해 실행하는 계약 검사다. backend에서 'Set_DebugToolVisible'의 부재를 확인한다.
    def test_resource_tree_is_one_shared_component_over_per_boss_catalogs(self) -> None:
        self.assertIn("struct COMPOSITION_RESOURCE_TREE_NODE final", self.tree_h)
        self.assertNotIn("struct COMPOSITION_RESOURCE_TREE_NODE final", self.valtan_h)
        self.assertIn('#include "CompositionResourceTree.h"', self.valtan_h)
        self.assertIn('#include "CompositionResourceTree.h"', self.workbench_h)
        for token in (
            "void Client::InsertResourceTree(",
            "std::size_t Client::FinalizeResourceTree(",
            "void Client::RenderResourceTree(",
        ):
            self.assertIn(token, self.tree_cpp)
        self.assertNotIn("\tvoid InsertResourceTree(", self.valtan_cpp)
        self.assertNotIn("\tvoid RenderResourceTree(", self.valtan_cpp)
        self.assertIn("RenderResourceTree(", self.valtan_cpp)
        self.assertIn("RenderResourceTree(m_ResourceTree", self.workbench_cpp)
        for registration in (
            '<ClInclude Include="..\\Public\\CompositionResourceTree.h" />',
            '<ClCompile Include="..\\Private\\CompositionResourceTree.cpp" />',
        ):
            self.assertIn(registration, self.vcxproj)
        self.assertIn('Include="..\\Private\\CompositionResourceTree.cpp"', self.filters)
        self.assertIn('Include="..\\Public\\CompositionResourceTree.h"', self.filters)
        # Resources reads physical metadata without creating a model or entering
        # either boss's document admission. Failed files retain their prior rows.
        inventory = cpp_function_definition(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Read_CompositionAnimationResources(",
        )
        self.assertIn("Client::Read_CompositionAnimationResources(", inventory)
        inventory += cpp_function_definition(
            self.animation_cpp,
            "bool Client::Read_CompositionAnimationResources(",
        )
        self.assertIn("Read_AnimationCatalog(", inventory)
        self.assertIn("previous rows retained", inventory)
        for forbidden in ("Select_TargetAsset", "CModel::Create", "Find_Boss(",
                          "Open_ValtanWorkspace", "Open_KoukuSaydonProfile"):
            self.assertNotIn(forbidden, inventory)
        backend = cpp_function_definition(
            read("Client/Private/Tools/Developer/DeveloperToolLifecycle.cpp"),
            "HRESULT CDevTool_Manager::Ensure_AnimationPreview()",
        )
        self.assertNotIn("Set_DebugToolVisible", backend)
        self.assertNotIn("m_eDebugWindowFocusPending", backend)
        for source in (self.workbench_cpp, self.valtan_cpp):
            self.assertIn("CompositionTimeline::DrawRuler(", source)
            self.assertIn("CompositionTimeline::Render_Box(", source)
            self.assertIn("CompositionTimeline::HitBoxGesture(", source)
        self.assertIn("CompositionTimeline::Register_Box(", self.workbench_cpp)
        self.assertIn("CompositionTimeline::Keep_BoxSelection(", self.valtan_cpp)

    # unittest가 발견해 실행하는 계약 검사다. self.workbench_cpp에서 'BOSS_BODY_PROFILE_ID'의 부재를 확인한다.
    def test_kouku_resources_append_to_matching_actor_patterns(self) -> None:
        rebuild = cpp_function_definition(
            self.workbench_cpp,
            "void Client::CKoukuSaydonActionWorkbench::Rebuild_ResourceTree()",
        )
        self.assertIn(
            "CKoukuSaydonAnimationActionDocument::Resolve_ActionCategory(", rebuild
        )
        self.assertNotIn('"MN_RPCZ_00"', rebuild)
        self.assertIn("CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(", self.workbench_cpp)
        self.assertNotIn("BOSS_BODY_PROFILE_ID", self.workbench_cpp)
        admitted = cpp_function_definition(
            self.workbench_cpp,
            "bool_t Client::CKoukuSaydonActionWorkbench::Is_AppendAdmitted(",
        )
        self.assertIn("CKoukuSaydonCompositionDocument::Is_KnownProfile(source.strProfileId)", admitted)
        self.assertIn('0u == source.iSourceActionId && "RAW" == source.strSourceStageId', admitted)
        self.assertIn("pattern->strActorProfileId != actor", self.workbench_cpp)
        # Create explicitly chooses Gate/actor; resource Append never creates a hidden Pattern.
        self.assertIn("pattern.strActorProfileId = m_strCreateActorProfileId", self.workbench_cpp)
        # 포인터 반환형의 공백 배치만 허용하고 타입·함수 이름·괄호는 그대로 검사한다.
        append_signature = re.search(
            r"\bKOUKU_SAYDON_COMPOSITION_PATTERN\s*\*\s*Find_AppendPattern\s*\(",
            self.workbench_cpp,
        )
        self.assertIsNotNone(append_signature)
        append_owner = cpp_function_definition(
            self.workbench_cpp,
            append_signature.group(0),
        )
        self.assertNotIn("candidate.Patterns.push_back", append_owner)
        self.assertIn("if (patternId.empty())", append_owner)
        self.assertIn("Delete_TimelineSelection(", self.workbench_cpp)
        self.assertIn('ImGui::Button("Save##KoukuSequencer")', self.workbench_cpp)
        for token in (
            '"Composition Resources###KoukuCompositionResources"',
            'ImGui::Button("Preview Action")',
            'ImGui::Button("Append Action as Stages")',
            'ImGui::Button("Append Action to Selected Stage")',
            'ImGui::Button("Append as Stage")',
            'ImGui::Button("Add Animation Row")',
            "Is_AppendAdmitted(source, outStatus)",
        ):
            self.assertIn(token, self.workbench_cpp)
        self.assertIn("static const char_t* Resolve_ActionCategory(", self.action_document_h)
        self.assertIn(
            "Client::CKoukuSaydonAnimationActionDocument::Resolve_ActionCategory(",
            self.action_document_cpp,
        )
        resolver = cpp_function_definition(
            self.animation_cpp,
            "const char_t* Resolve_ActionCompositionCategory(",
        )
        self.assertIn(
            "CKoukuSaydonAnimationActionDocument::Resolve_ActionCategory(", resolver
        )
        self.assertNotIn('"Large Kouku"', resolver)

    # unittest가 발견해 실행하는 계약 검사다. self.workbench_cpp에서 'm_bSeekToCursorAfterStart'의 부재를 확인한다.
    def test_transport_and_playback_are_typed_value_requests(self) -> None:
        preview_state = read("Client/Public/KoukuSaydonActionWorkbench_PreviewState.h")
        for declaration in ("enum class KOUKU_PREVIEW_TRANSPORT", "struct KOUKU_PREVIEW_STATE final"):
            self.assertIn(declaration, preview_state)
        for token in (
            "Consume_PreviewTransportRequest(",
            "Set_PreviewState(",
            "Set_AnimationPlayback(",
        ):
            self.assertIn(token, self.workbench_h)
        for token in (
            'ImGui::InvisibleButton("##KoukuRuler"',
            'ImGui::Button("Apply Playback")',
            'ImGui::Button("Stop")',
            "Normalize_EndPolicyForWindow(",
            "m_PreviewPanel.pendingPreviewStartMs",
            "m_PreviewPanel.playback.strPatternId == pattern->strPatternId",
        ):
            self.assertIn(token, self.workbench_cpp)
        start = self.main_cpp.index("workbench->Consume_PatternPreviewRequest(")
        consume = self.main_cpp.index("workbench->Consume_PreviewTransportRequest(", start)
        snapshot = self.main_cpp.index("workbench->Set_PreviewState(", consume)
        self.assertLess(start, consume)
        self.assertLess(consume, snapshot)
        self.assertIn("pattern, startClockMs, startPaused", self.main_cpp[start:consume])
        self.assertIn("pattern, m_strToolStatus, startClockMs, startPaused", self.main_cpp[start:consume])
        self.assertNotIn("m_bSeekToCursorAfterStart", self.workbench_cpp)
        for token in (
            "Set_KoukuCompositionPreviewPaused(",
            "Stop_CompositionPreview(route.owner)",
            "Seek_KoukuCompositionPreview(",
            "Get_KoukuCompositionPreviewState()",
            "workbench->Set_PreviewState(",
        ):
            self.assertIn(token, self.main_cpp[consume:])
        stop = cpp_function_definition(self.main_cpp, "void CDevTool_Manager::Stop_CompositionPreview(")
        self.assertIn("m_eCompositionPreviewOwner != owner", stop)
        self.assertIn("Stop_KoukuCompositionPreview(", stop)
        for token in (
            "KOUKU_COMPOSITION_PREVIEW_STATE",
            "Set_KoukuCompositionPreviewPaused(",
            "Seek_KoukuCompositionPreview(",
            "Stop_KoukuCompositionPreview(",
        ):
            self.assertIn(token, self.animation_h)
        self.assertNotIn("CAnimation_Tool", self.workbench_cpp)
        self.assertNotIn("CAnimation_Tool", self.workbench_h)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_exact_window_past_native_clip_holds_instead_of_vanishing(self) -> None:
        body = cpp_function_definition(
            self.animation_cpp,
            "bool_t Client::CAnimation_Tool::Start_PendingKoukuSaydonCompositionPreview(",
        )
        self.assertNotIn("trim exceeds native clip", body)
        self.assertIn("holds its last pose past the native clip end", body)
        self.assertIn('(row.strEndPolicy == "HOLD_LAST_POSE" || row.iSourceStartMs', body)
        playback = cpp_function_definition(
            self.workbench_cpp,
            "bool_t Client::CKoukuSaydonActionWorkbench::Set_AnimationPlayback(",
        )
        self.assertIn("EXACT cannot outrun the native clip", playback)
        for signature in (
            "bool_t Client::CKoukuSaydonActionWorkbench::Trim_Animation(",
            "bool_t Client::CKoukuSaydonActionWorkbench::Bind_Animation(",
            "bool_t Client::CKoukuSaydonActionWorkbench::Append_AnimationAsStage(",
        ):
            self.assertIn(
                "Normalize_EndPolicyForWindow(",
                cpp_function_definition(self.workbench_cpp, signature),
            )


if __name__ == "__main__":
    unittest.main()
