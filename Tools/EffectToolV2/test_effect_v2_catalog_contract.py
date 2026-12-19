from __future__ import annotations

import json
import re
import sys
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Tools/Build"))
from cpp_source_domains import cpp_function_body, decode_cpp_source

HEADER = ROOT / "Client/Public/EffectV2_Catalog.h"
SOURCE = ROOT / "Client/Private/EffectV2_Catalog.cpp"
PROJECT = ROOT / "Client/Default/Client.vcxproj"
FILTERS = ROOT / "Client/Default/Client.vcxproj.filters"
AUTHORED = ROOT / "Data/Effects/V2/Authored"
GROUPS = ROOT / "Data/Effects/V2/Groups"
BOSS_BINDINGS = ROOT / "Data/Effects/V2/Bindings/BOSS_VALTAN.effectv2bindings.json"
VALTAN_PRESENTATION = ROOT / "Data/Valtan/Valtan.presentation.json"
EFFECT_TOOL_V2_HEADER = ROOT / "Client/Public/Effect_Tool_V2.h"
EFFECT_TOOL_V2_SOURCE = ROOT / "Client/Private/Effect_Tool_V2.cpp"


# 대표 호출 위치 · EffectV2CatalogContractTests.test_snapshot_is_read_only_and_queries_do_no_io
# path 경로에서 텍스트를 읽어 입력으로 사용한다.
def read(path: Path) -> str:
    if path.suffix in (".cpp", ".h"):
        text = decode_cpp_source(path.read_bytes(), path)
        # 강의용 주석의 호출 예시를 실제 함수 정의나 금지된 동작으로 오인하지 않는다.
        return re.sub(r"(?m)^[ \t]*//[^\n]*", "", text)
    return path.read_text(encoding="utf-8-sig")


class EffectV2CatalogContractTests(unittest.TestCase):
    # unittest가 발견해 실행하는 계약 검사다. selected에서 'Stage_BossValtanBindings'의 부재를 확인한다.
    def test_workbench_inventory_does_not_admit_unrelated_bindings_or_assets(self) -> None:
        source = read(SOURCE)
        inventory = cpp_function_body(source, "bool_t CEffectV2Catalog::Read_Inventory(")
        self.assertIn("CDataJson::Parse(Text, Root, Row.strStatus)", inventory)
        self.assertIn("Rows.push_back(std::move(Row))", inventory)
        self.assertIn("OutRows = std::move(Rows)", inventory)
        for forbidden in ("Stage_BossValtanBindings", "Parse_Document", "Parse_Group",
                          "Asset_Exists", "m_pSnapshot ="):
            self.assertNotIn(forbidden, inventory)
        selected = cpp_function_body(source, "bool_t CEffectV2Catalog::Create_ResourceSnapshot(")
        self.assertIn("Cross_Validate(Staged->m_Documents, Staged->m_Groups, {}, strOutError)", selected)
        self.assertIn("pOutSnapshot = std::move(Staged)", selected)
        self.assertNotIn("m_pSnapshot =", selected)
        self.assertNotIn("Stage_BossValtanBindings", selected)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 reload_body.index 호출 경로를 검사한다.
    def test_valtan_pattern_view_preserves_last_good_and_separates_display_from_mutation(self) -> None:
        header = read(EFFECT_TOOL_V2_HEADER)
        source = read(EFFECT_TOOL_V2_SOURCE)
        reload_body = cpp_function_body(source, "bool_t CEffect_Tool_V2::Reload_ValtanTree(")
        render_body = cpp_function_body(source, "void CEffect_Tool_V2::Render_ValtanPatternSection()")

        for token in (
            '#include "Loading_BossValtanView.h"',
            "VALTAN_VIEW_ADMISSION m_eValtanTreeAdmission",
            "m_bValtanTreeReloadRetryPending",
            "m_iValtanTreeAutomaticRetryCount",
        ):
            self.assertIn(token, header)
        self.assertNotIn("m_bValtanTreeLoaded", header + source)

        for token in (
            "VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;",
            "CValtanPatternTree::Load(Staged, Diagnostic)",
            "Diagnostic.Is_AutomaticRetryable()",
            "Diagnostic.Requires_ProductProjection()",
            "VALTAN_CANONICAL_READ_DIAGNOSTIC::PRODUCT_PROJECTION_COMMAND",
            "VALTAN_VIEW_ADMISSION::STALE_PRESERVED",
            "STALE_PRESERVED / READ ONLY",
            "m_ValtanTree = std::move(Staged);",
            "m_eValtanTreeAdmission = VALTAN_VIEW_ADMISSION::ADMITTED;",
        ):
            self.assertIn(token, reload_body)
        failure_region = reload_body[
            reload_body.index("if (!CValtanPatternTree::Load(Staged, Diagnostic))") :
            reload_body.index("m_ValtanTree = std::move(Staged);")
        ]
        self.assertNotIn("m_ValtanTree = {}", failure_region)
        self.assertNotIn("m_ValtanPatterns.clear()", failure_region)

        for token in (
            "Can_DisplayValtanView(m_eValtanTreeAdmission)",
            "Can_MutateValtanView(m_eValtanTreeAdmission)",
            '"STALE_PRESERVED / READ ONLY"',
            "!bHasPattern || !bMutationAdmitted",
            '"Refresh Pattern View"',
        ):
            self.assertIn(token, render_body)

        for signature in (
            "bool_t CEffect_Tool_V2::Build_ValtanTimeline(",
            "bool_t CEffect_Tool_V2::Apply_ValtanTimeline(",
            "bool_t CEffect_Tool_V2::Try_PlayValtanServerPattern(",
        ):
            body = cpp_function_body(source, signature)
            self.assertIn("Can_MutateValtanView(m_eValtanTreeAdmission)", body)

    # unittest가 발견해 실행하는 계약 검사다. render에서 'm_bValtanTreeReloadRetryPending'의 존재를 확인한다.
    def test_valtan_pattern_view_automatic_retry_is_bounded_and_render_driven(self) -> None:
        source = read(EFFECT_TOOL_V2_SOURCE)
        schedule = cpp_function_body(source, "bool_t CEffect_Tool_V2::Schedule_ValtanTreeReloadRetry()")
        render = cpp_function_body(source, "void CEffect_Tool_V2::Render()")
        for token in (
            "VALTAN_TREE_MAX_AUTOMATIC_RETRY_COUNT",
            "m_iValtanTreeAutomaticRetryCount",
            "m_bValtanTreeReloadRetryPending = false",
            "m_dNextValtanTreeReloadRetrySeconds",
        ):
            self.assertIn(token, schedule)
        self.assertIn("ImGui::GetTime()", schedule)
        self.assertIn("m_bValtanTreeReloadRetryPending", render)
        self.assertIn("Reload_ValtanTree(false)", render)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 save.index 호출 경로를 검사한다.
    def test_effect_attach_never_writes_the_boss_valtan_binding_owner_directly(self) -> None:
        catalog_header = read(HEADER)
        catalog_source = read(SOURCE)
        tool_source = read(EFFECT_TOOL_V2_SOURCE)
        save = cpp_function_body(tool_source, "bool_t CEffect_Tool_V2::Save_Bindings()")
        render = cpp_function_body(tool_source, "void CEffect_Tool_V2::Render_AttachWindow()")

        valtan_guard = save.index(
            "if (VALTAN_TARGET_ARCHETYPE_ID == m_strTargetArchetypeId)"
        )
        generic_write = save.index("CEffectV2Document::Write_AtomicFile(")
        self.assertLess(valtan_guard, generic_write)
        self.assertIn("return false;", save[valtan_guard:generic_write])
        for token in (
            "BOSS_VALTAN bindings are read-only in Effect Attach v2",
            "stage them in Action Composition",
            "one canonical transaction",
            "No binding owner was written",
        ):
            self.assertIn(token, save)
        self.assertIn(
            "CEffectV2Document::Binding_Path(m_strTargetArchetypeId)", save
        )
        self.assertNotIn(
            "CEffectV2Document::Binding_Path(VALTAN_TARGET_ARCHETYPE_ID)",
            tool_source,
        )

        for token in (
            "const bool_t bDirectBindingMutationAllowed =",
            "VALTAN_TARGET_ARCHETYPE_ID != m_strTargetArchetypeId",
            "BOSS_VALTAN bindings are READ ONLY here",
            "!bDirectBindingMutationAllowed",
        ):
            self.assertIn(token, render)

        self.assertNotIn("CEffectV2Document::Write_AtomicFile(", catalog_source)
        self.assertNotIn("bWriteOwner", catalog_header + catalog_source)
        for forbidden in (
            "bool_t Append_BossValtanStageBinding(",
            "bool_t Remove_BossValtanStageBinding(",
            "bool_t Duplicate_BossValtanStageBinding(",
            "bool_t Update_BossValtanStageBindingStart(",
        ):
            self.assertNotIn(forbidden, catalog_header + catalog_source)

        for required in (
            "Stage_AppendBossValtanStageBinding(",
            "Stage_RemoveBossValtanStageBinding(",
            "Stage_DuplicateBossValtanStageBinding(",
            "Stage_UpdateBossValtanStageBindingStart(",
            "Prepare_BossValtanBindingDraftSave(",
            "Accept_BossValtanBindingDraftSave(",
        ):
            self.assertIn(required, catalog_header)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 scan.index 호출 경로를 검사한다.
    def test_effect_tool_v2_data_files_lists_groups_and_openable_children(self) -> None:
        header = read(EFFECT_TOOL_V2_HEADER)
        source = read(EFFECT_TOOL_V2_SOURCE)
        panel = cpp_function_body(source, "void CEffect_Tool_V2::Render_DocumentPanel()")
        scan = cpp_function_body(source, "void CEffect_Tool_V2::Scan_Groups()")
        self.assertIn("vector<EFFECT_V2_GROUP> m_GroupLibrary;", header)
        for token in (
            'SeparatorText("Valtan Effect Resources")',
            "for (const EFFECT_V2_GROUP& Group : m_GroupLibrary)",
            "for (const EFFECT_V2_GROUP_CHILD& Child : Group.Children)",
            "Load_Group(Group.strGroupId)",
            "Load_Document(Child.strEffectId)",
        ):
            self.assertIn(token, panel)
        self.assertIn("vector<EFFECT_V2_GROUP> StagedGroups;", scan)
        self.assertIn("Load_GroupFile(strGroupId, Group, strError)", scan)
        self.assertLess(scan.index("StagedGroups"), scan.index("m_GroupLibrary ="))

    # unittest가 발견해 실행하는 계약 검사다. document['schema']의 기댓값은 'lostark.effect-v2-bindings'이다.
    def test_boss_bindings_are_one_canonical_strict_v2_document(self) -> None:
        document = json.loads(BOSS_BINDINGS.read_text(encoding="utf-8"))
        self.assertEqual(
            set(document), {"schema", "formatVersion", "archetypeId", "bindings"}
        )
        self.assertEqual(document["schema"], "lostark.effect-v2-bindings")
        self.assertEqual(document["formatVersion"], 2)
        self.assertEqual(document["archetypeId"], "BOSS_VALTAN")
        binding_ids = [binding["bindingId"] for binding in document["bindings"]]
        self.assertEqual(binding_ids, sorted(binding_ids))
        self.assertEqual(len(binding_ids), len(set(binding_ids)))
        self.assertGreater(len(binding_ids), 0)
        for binding in document["bindings"]:
            self.assertEqual(
                set(binding),
                {"bindingId", "resource", "scope", "clock", "anchor", "stopPolicy"},
            )
            self.assertEqual(set(binding["resource"]), {"kind", "id"})
            self.assertEqual(
                set(binding["scope"]), {"patternId", "stageId", "actionId"}
            )
            self.assertEqual(
                set(binding["clock"]),
                {"basis", "clipOccurrenceId", "startMs", "repeatPolicy"},
            )
            self.assertEqual(
                set(binding["anchor"]),
                {"slotId", "followPolicy", "rotationBasis", "localTransform"},
            )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 text.count 호출 경로를 검사한다.
    def test_catalog_is_registered_as_one_effect_v2_source_pair(self) -> None:
        project = read(PROJECT)
        filters = read(FILTERS)
        for text in (project, filters):
            self.assertEqual(text.count(r"..\Public\EffectV2_Catalog.h"), 1)
            self.assertEqual(text.count(r"..\Private\EffectV2_Catalog.cpp"), 1)
        self.assertIn("03. Tools\\06. Effect V2", filters)

    # unittest가 발견해 실행하는 계약 검사다. header에서 'Render'의 부재를 확인한다.
    def test_snapshot_is_read_only_and_queries_do_no_io(self) -> None:
        header = read(HEADER)
        source = read(SOURCE)
        for token in (
            "shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>",
            "const vector<EFFECT_V2_DOCUMENT>&",
            "const vector<EFFECT_V2_GROUP>&",
            "const vector<EFFECT_V2_BINDING>&",
            "const vector<string>&",
            "Find_Document(",
            "Find_Group(",
            "Get_Diagnostics()",
            "Has_IsolatedItems()",
            "Can_MutateBossValtanBindings()",
        ):
            self.assertIn(token, header)

        query_region = source[source.index(
            "uint64_t EFFECT_V2_CATALOG_SNAPSHOT::Get_Revision()"
        ) : source.index("Client::CEffectV2Catalog& Client::CEffectV2Catalog::Get()")]
        for forbidden in (
            "filesystem",
            "Load_DocumentFile",
            "Load_GroupFile",
            "Load_BindingsFile",
            "directory_iterator",
        ):
            self.assertNotIn(forbidden, query_region)
        self.assertNotIn("Render", header)
        self.assertNotIn("Tick", header)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 reload_body.index 호출 경로를 검사한다.
    def test_explicit_reload_commits_one_strict_snapshot(self) -> None:
        source = read(SOURCE)
        reload_body = cpp_function_body(source, "bool_t CEffectV2Catalog::Reload_BossValtan(")
        ordered = (
            "!Stage_Documents(",
            "!Stage_Groups(",
            "Stage_BossValtanBindings(",
            "Isolate_InvalidCrossReferences(",
            "std::make_shared<EFFECT_V2_CATALOG_SNAPSHOT>()",
            "pStaged->m_Diagnostics = std::move(Diagnostics);",
            "pStaged->m_iRevision = iPreviousRevision + 1u;",
            "m_pSnapshot = std::move(pStaged);",
        )
        positions = [reload_body.index(token) for token in ordered]
        self.assertEqual(positions, sorted(positions))
        self.assertEqual(reload_body.count("m_pSnapshot ="), 1)
        self.assertIn("return false;", reload_body[: positions[5]])
        self.assertIn("const lock_guard Lock(m_SnapshotMutex);", reload_body)
        self.assertIn("failed before commit", reload_body)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 discard.index 호출 경로를 검사한다.
    def test_explicit_discard_reloads_before_replacing_the_v2_draft(self) -> None:
        source = read(SOURCE)
        discard = cpp_function_body(source, "Discard_BossValtanBindingDraftAndReload(")
        ordered = (
            "!Stage_Documents(",
            "!Stage_Groups(",
            "!Stage_BossValtanBindings(",
            "!Isolate_InvalidCrossReferences(",
            "std::make_shared<EFFECT_V2_CATALOG_SNAPSHOT>()",
            "m_pSnapshot = std::move(pStaged);",
            "m_bBossValtanBindingDraftDirty = false;",
        )
        positions = [discard.index(token) for token in ordered]
        self.assertEqual(positions, sorted(positions))
        self.assertEqual(discard.count("m_pSnapshot ="), 1)
        self.assertIn("failed before commit", discard)
        self.assertIn("CEffectV2Runtime::Invalidate_Caches();", discard)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 commit_body.index 호출 경로를 검사한다.
    def test_binding_mutation_self_validates_then_stages_for_canonical_commit(self) -> None:
        header = read(HEADER)
        source = read(SOURCE)
        commit_body = cpp_function_body(source, "bool_t CEffectV2Catalog::Commit_BossValtanBindingsLocked(")
        ordered = (
            "Cross_Validate(",
            "CEffectV2Document::Serialize_Bindings(",
            "CEffectV2Document::Parse_Bindings(",
            "!Stage_Documents(",
            "!Stage_Groups(",
            "Stage_BossValtanBindings(",
            "Isolate_InvalidCrossReferences(",
            "const bool_t bBindingBaselineMatches =",
            "m_pSnapshot = std::move(pCandidate);",
            "m_bBossValtanBindingDraftDirty = true;",
        )
        positions = [commit_body.index(token) for token in ordered]
        self.assertEqual(positions, sorted(positions))
        self.assertIn("Staged Effect V2 binding", commit_body)
        self.assertIn("Use Save to commit every owner together", commit_body)
        self.assertIn("CEffectV2Runtime::Invalidate_Caches();", commit_body)
        self.assertIn("source changed; reload", commit_body)
        self.assertIn("Matches_DocumentBaseline(", commit_body)
        self.assertIn("Matches_GroupBaseline(", commit_body)
        self.assertIn("DiskDocuments, DiskGroups,", commit_body)
        self.assertIn("Validate_NoLeafGroupClockOverlap(", commit_body)
        self.assertEqual(commit_body.count("m_pSnapshot ="), 1)
        self.assertNotIn("CEffectV2Document::Write_AtomicFile(", commit_body)
        self.assertNotIn("bWriteOwner", header + source)

    # unittest가 발견해 실행하는 계약 검사다. isolation에서 'ValidBindings'의 부재를 확인한다.
    def test_binding_owner_is_parsed_whole_and_never_row_isolated(self) -> None:
        source = read(SOURCE)
        documents = cpp_function_body(source, "static bool_t Stage_Documents(")
        self.assertIn("Read_TextFile(Path, strSourceBytes", documents)
        self.assertIn("CEffectV2Document::Parse_Document(", documents)
        self.assertIn("Calculate_Sha256LowerHex(strSourceBytes", documents)
        self.assertIn("Skipped Effect V2 document", documents)
        self.assertIn("continue;", documents)

        bindings = cpp_function_body(source, "static bool_t Stage_BossValtanBindings(")
        for token in (
            "CEffectV2Document::Parse_Bindings(",
            "strText, BOSS_VALTAN_ARCHETYPE_ID, Staged, strOutError",
            "strict formatVersion 2 binding parse failed before",
            "OutBindings = std::move(Staged);",
            "bOutComplete = true;",
            "return false;",
        ):
            self.assertIn(token, bindings)
        for forbidden in (
            "CDataJson::Parse(",
            "for (size_t iRow",
            "Skipped BOSS_VALTAN Effect V2 binding row",
            "formatVersion\":1",
        ):
            self.assertNotIn(forbidden, bindings)

        isolation = cpp_function_body(source, "static bool_t Isolate_InvalidCrossReferences(")
        for token in (
            "ValidGroups",
            "missing authored leaf",
            "formatVersion 2 bindings cannot be admitted as a partial document",
            "Validate_NoLeafGroupClockOverlap(",
            "Groups = std::move(ValidGroups);",
        ):
            self.assertIn(token, isolation)
        self.assertNotIn("ValidBindings", isolation)
        self.assertNotIn("Bindings = std::move(ValidBindings);", isolation)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 ensure.index 호출 경로를 검사한다.
    def test_valtan_runtime_uses_catalog_revision_and_valid_subset(self) -> None:
        runtime = read(ROOT / "Client/Private/EffectV2_Runtime.cpp")
        ensure = cpp_function_body(runtime, "const BINDING_SET& Ensure_Bindings(")
        for token in (
            "strArchetypeId == VALTAN_ARCHETYPE_ID",
            "if (Set.bLoaded)",
            "Catalog.Reload_BossValtanRuntime(",
            "Catalog.Get_RuntimeSnapshot()",
            "pSnapshot->Get_Revision()",
            "pSnapshot->Get_BossValtanBindings()",
        ):
            self.assertIn(token, ensure)
        self.assertNotIn("Catalog.Reload_BossValtan(", ensure)
        self.assertLess(
            ensure.index("if (Set.bLoaded)"),
            ensure.index("Catalog.Reload_BossValtanRuntime("),
        )

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 source.index 호출 경로를 검사한다.
    def test_stage_binding_mutations_use_binding_id_identity_and_typed_append(self) -> None:
        header = read(HEADER)
        source = read(SOURCE)
        for token in (
            "struct EFFECT_V2_STAGE_BINDING_KEY final",
            "From_StageBinding(",
            "string strBindingId;",
            "string strResourceId;",
            "bool_t bGroup = false;",
            "string strPatternId;",
            "string strStageId;",
            "string strActionId;",
            "uint32_t iStartMs = 0u;",
            "Stage_RemoveBossValtanStageBinding(",
            "Stage_DuplicateBossValtanStageBinding(",
            "Stage_UpdateBossValtanStageBindingStart(",
            "Prepare_BossValtanBindingDraftSave(",
            "Accept_BossValtanBindingDraftSave(",
        ):
            self.assertIn(token, header)

        for forbidden in (
            "bool_t Append_BossValtanStageBinding(",
            "bool_t Remove_BossValtanStageBinding(",
            "bool_t Duplicate_BossValtanStageBinding(",
            "bool_t Update_BossValtanStageBindingStart(",
        ):
            self.assertNotIn(forbidden, header + source)

        mutation_body = cpp_function_body(source, "bool_t CEffectV2Catalog::Mutate_BossValtanStageBinding(")
        for token in (
            "Resolve_UniqueStageBindingIndex(",
            "CandidateBindings.erase(",
            "EFFECT_V2_BINDING Duplicate =",
            "Duplicate.iStartMs = iTargetStartMs;",
            "Duplicate.strBindingId = Generate_StableBindingId(",
            "CandidateBindings[iSourceIndex].iStartMs = iTargetStartMs;",
            "Commit_BossValtanBindingsLocked(",
        ):
            self.assertIn(token, mutation_body)

        match_body = cpp_function_body(source, "static bool_t Matches_StageBindingKey(")
        self.assertIn("Binding.strBindingId == Key.strBindingId", match_body)
        for forbidden in ("Binding.strStage", "Binding.strClip", "Binding.strBone"):
            self.assertNotIn(forbidden, match_body)

        key_factory = cpp_function_body(source, "Client::EFFECT_V2_STAGE_BINDING_KEY::From_Binding(")
        for field in (
            "Binding.strBindingId",
            "Binding.eResourceKind",
            "Binding.strResourceId",
            "Binding.strPatternId",
            "Binding.strStageId",
            "Binding.strActionId",
            "Binding.iStartMs",
        ):
            self.assertIn(field, key_factory)

        for method in (
            "Stage_AppendBossValtanStageBinding",
            "Stage_RemoveBossValtanStageBinding",
            "Stage_DuplicateBossValtanStageBinding",
            "Stage_UpdateBossValtanStageBindingStart",
        ):
            wrapper = cpp_function_body(source, "bool_t CEffectV2Catalog::" + method + "(")
            self.assertEqual(wrapper.count("Mutate_BossValtanStageBinding("), 1, method)

        append_body = cpp_function_body(source, "bool_t CEffectV2Catalog::Stage_AppendBossValtanStageBinding(")
        for token in (
            "EFFECT_V2_STAGE_BINDING_KEY Key{};",
            "Key.strResourceId = strResourceId;",
            "Key.bGroup = bGroup;",
            "Key.strPatternId = strPatternId;",
            "Key.strStageId = strStageId;",
            "Key.strActionId = strActionId;",
            "Key.iStartMs = iStartMs;",
        ):
            self.assertIn(token, append_body)

        signature = "Stage_AppendBossValtanStageBinding("
        declaration = header[
            header.index(signature) : header.index(");", header.index(signature))
        ]
        for parameter in ("strPatternId", "strStageId", "strActionId"):
            self.assertIn(parameter, declaration)

    # unittest가 발견해 실행하는 계약 검사다. source에서 'BOSS_VALTAN_RESOURCE_PREFIX'의 부재를 확인한다.
    def test_new_boss_mutations_validate_shared_resources_and_overlaps(self) -> None:
        source = read(SOURCE)
        self.assertNotIn("BOSS_VALTAN_RESOURCE_PREFIX", source)
        self.assertNotIn("Validate_BossValtanMutationSubject", source)

        overlap = cpp_function_body(source, "static bool_t Validate_NoLeafGroupClockOverlap(")
        for token in (
            "GroupBinding.iStartMs",
            "Child.iStartMs",
            "Child.strResourceId == LeafBinding.strResourceId",
            "iEffectiveStartMs == LeafBinding.iStartMs",
            "leaf overlaps the same leaf inside group",
            "LeafBinding.strPatternId != GroupBinding.strPatternId",
            "LeafBinding.eClockBasis != GroupBinding.eClockBasis",
        ):
            self.assertIn(token, overlap)

        mutation_body = cpp_function_body(source, "bool_t CEffectV2Catalog::Mutate_BossValtanStageBinding(")
        self.assertIn(
            "BOSS_VALTAN_BINDING_MUTATION::APPEND_BINDING == eMutation",
            mutation_body,
        )
        self.assertIn("Validate_StageBindingAppendRequest(", mutation_body)
        self.assertIn("Validate_NoLeafGroupClockOverlap(", mutation_body)

        batch_body = cpp_function_body(source, "bool_t CEffectV2Catalog::Stage_AppendBossValtanBindings(")
        self.assertIn("auto candidate = m_pSnapshot->m_BossValtanBindings;", batch_body)
        self.assertIn("Validate_StageBindingAppendRequest(", batch_body)
        self.assertIn("Generate_StableBindingId(candidate, binding)", batch_body)
        self.assertEqual(batch_body.count("Commit_BossValtanBindingsLocked("), 1)
        self.assertLess(batch_body.index("Commit_BossValtanBindingsLocked("),
                        batch_body.index("OutBindingIds = std::move(created);"))

    # unittest가 발견해 실행하는 계약 검사다. child['resource']['kind']의 기댓값은 'LEAF'이다.
    def test_cross_validation_joins_documents_groups_and_boss_bindings(self) -> None:
        source = read(SOURCE)
        validation = cpp_function_body(source, "static bool_t Cross_Validate(")
        for token in (
            "DocumentsById.emplace",
            "groupId collides with an authored effect",
            "Group.Children",
            "Nested Effect V2 groups are not supported",
            "group child has no authored leaf document",
            "Binding.strBindingId",
            "Binding.eResourceKind",
            "Binding.strPatternId",
            "Binding.strStageId",
            "Binding.strActionId",
            "GroupsById.contains(Binding.strResourceId)",
        ):
            self.assertIn(token, validation)

        documents = {
            path.name.removesuffix(".effectv2.json")
            for path in AUTHORED.glob("*.effectv2.json")
        }
        groups = {}
        for path in GROUPS.glob("*.effectv2group.json"):
            value = json.loads(path.read_text(encoding="utf-8"))
            groups[value["groupId"]] = value
            self.assertNotIn(value["groupId"], documents)
            for child in value["children"]:
                self.assertEqual(child["resource"]["kind"], "LEAF")
                self.assertIn(child["resource"]["id"], documents)

        bindings = json.loads(BOSS_BINDINGS.read_text(encoding="utf-8"))
        self.assertEqual(bindings["archetypeId"], "BOSS_VALTAN")
        self.assertGreater(len(bindings["bindings"]), 0)
        for binding in bindings["bindings"]:
            resource = binding["resource"]
            if resource["kind"] == "LEAF":
                self.assertIn(resource["id"], documents)
            else:
                self.assertIn(resource["id"], groups)


if __name__ == "__main__":
    unittest.main()
