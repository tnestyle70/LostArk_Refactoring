from __future__ import annotations

import re
import sys
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "Tools/Build"))
from cpp_source_domains import cpp_function_body, decode_cpp_source

V2_DOCUMENT = ROOT / "Client/Private/EffectV2_Document.cpp"
V1_CATALOG = ROOT / "Client/Private/Loading_EffectCatalog.cpp"
RUNTIME_ASSET_ROOT = ROOT / "Client/Private/RuntimeAssetRoot.cpp"


# 대표 호출 위치 · EffectV2ProductContractTests.test_v2_file_loads_stage_before_output_commit
# path 경로에서 텍스트를 읽어 입력으로 사용한다.
def read(path: Path) -> str:
    text = decode_cpp_source(path.read_bytes(), path)
    return re.sub(r"(?m)^[ \t]*//[^\n]*", "", text)


class EffectV2ProductContractTests(unittest.TestCase):
    def assert_steps_in_order(self, source: str, *steps: str) -> None:
        source = " ".join(source.split())
        cursor = 0
        for step in steps:
            position = source.find(step, cursor)
            self.assertNotEqual(-1, position, f"Missing or out-of-order step: {step}")
            cursor = position + len(step)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 document_load.index 호출 경로를 검사한다.
    def test_v2_file_loads_stage_before_output_commit(self) -> None:
        source = read(V2_DOCUMENT)
        document_load = cpp_function_body(source, "bool_t CEffectV2Document::Load_DocumentFile(")
        self.assertIn("EFFECT_V2_DOCUMENT Staged;", document_load)
        self.assertIn("Parse_Document(Text, Staged, strOutError)", document_load)
        self.assertIn("Staged.strEffectId != strEffectId", document_load)
        self.assertIn("OutDocument = std::move(Staged);", document_load)
        self.assertNotIn("Parse_Document(Text, OutDocument", document_load)
        self.assertLess(
            document_load.index("Staged.strEffectId != strEffectId"),
            document_load.index("OutDocument = std::move(Staged);"),
        )

        bindings_load = cpp_function_body(source, "bool_t CEffectV2Document::Load_BindingsFile(")
        self.assertIn("vector<EFFECT_V2_BINDING> Staged;", bindings_load)
        self.assertIn(
            "Parse_Bindings(Text, strArchetypeId, Staged, strOutError)",
            bindings_load,
        )
        self.assert_steps_in_order(
            bindings_load,
            "Parse_Bindings(Text, strArchetypeId, Staged, strOutError)",
            "return false;",
            "OutBindings = std::move(Staged);",
        )
        self.assertNotIn("Parse_Bindings(Text, strArchetypeId, OutBindings", bindings_load)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 source.index 호출 경로를 검사한다.
    def test_v2_atomic_write_cleans_uncommitted_stage(self) -> None:
        source = read(V2_DOCUMENT)
        atomic_write = cpp_function_body(source, "bool_t CEffectV2Document::Write_AtomicFile(")
        self.assert_steps_in_order(
            atomic_write,
            "if (!Stream.good())", "Stream.close();",
            "std::filesystem::remove(Temporary, Error);", "return false;",
            "std::filesystem::rename(Temporary, Target, Error);", "if (Error)",
            "std::filesystem::remove(Temporary, Error);", "return false;",
        )
        for token in (
            'const std::filesystem::path Temporary = Target.string() + ".tmp";',
            "std::filesystem::remove(Temporary, Error);",
            "std::filesystem::rename(Temporary, Target, Error);",
            'strOutError = "Write failed: "',
            'strOutError = "Rename failed: "',
        ):
            self.assertIn(token, atomic_write)
        self.assertLess(
            atomic_write.index("ofstream Stream(Temporary"),
            atomic_write.index("std::filesystem::rename(Temporary, Target, Error)"),
        )

    # unittest가 발견해 실행하는 계약 검사다. stage에서 'g_Effects.emplace'의 부재를 확인한다.
    def test_v1_product_load_stage_has_no_publication_before_exact_commit(self) -> None:
        source = read(V1_CATALOG)
        stage = cpp_function_body(
            source,
            "bool_t CEffectCatalog::Stage_ProductLoadTarget(",
        )
        for token in (
            "OutResult.reset();",
            "auto Staged = std::make_shared<EFFECT_PRODUCT_LOAD_STAGE_RESULT>();",
            "Parse_DirectAuthoredRuntimeDocument(",
            "OutResult = std::move(Staged);",
        ):
            self.assertIn(token, stage)
        self.assertNotIn("g_Effects.emplace", stage)
        self.assertNotIn("g_VisualProjections.emplace", stage)

        # 제품의 읽기 핸들과 변경 검사는 같은 바이너리를 대상으로 한다.
        opened = cpp_function_body(source, "static bool_t Open_ProductDocument(")
        verified = cpp_function_body(source, "static bool_t Verify_ProductDocumentSource(")
        prepared = cpp_function_body(source, "static bool_t Prepare_ProductVisualProjection(")
        reused = cpp_function_body(source, "static bool_t Reuse_LoadedProductDocument(")
        for helper in (opened, verified, prepared, reused):
            self.assertNotIn("g_Effects.emplace", helper)
            self.assertNotIn("g_VisualProjections.emplace", helper)
        self.assert_steps_in_order(
            stage,
            "Open_ProductDocument(*Staged, strOutStatus)",
            "return false;",
            "Parse_DirectAuthoredRuntimeDocument(",
            "DOCUMENT_READ_MODE::PRODUCT",
            "Verify_ProductDocumentSource(Staged->Request, strOutStatus)",
            "return false;",
            "Staged->pDocument =",
            "Prepare_ProductVisualProjection(*Staged, strOutStatus)",
            "OutResult = std::move(Staged);",
        )
        self.assert_steps_in_order(
            opened,
            "auto& Request = Staged.Request;",
            "const auto binary = CLoading_EffectIndex::Get_BinaryPath(Request.DocumentPath);",
            "CreateFileW(binary.c_str(), GENERIC_READ, "
            "FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)",
            "if (Lease->Handle == INVALID_HANDLE_VALUE)",
            "return false;",
            "std::filesystem::file_size(binary, Error)",
            "std::filesystem::last_write_time(binary, Error)",
            "Request.iSourceByteCount != SourceByteCount || Request.SourceWriteTime != SourceWriteTime",
            "Product Effect source changed before worker staging:",
            "return false;",
            "Request.iSourceByteCount = SourceByteCount;",
            "Request.SourceWriteTime = SourceWriteTime;",
            "Staged.pSourceReadLease = std::move(Lease);",
        )
        self.assert_steps_in_order(
            verified,
            "const auto binary = CLoading_EffectIndex::Get_BinaryPath(Request.DocumentPath);",
            "std::filesystem::file_size(binary, Error) !=",
            "Request.iSourceByteCount || Error",
            "std::filesystem::last_write_time(binary, Error) !=",
            "Request.SourceWriteTime || Error",
            "Product Effect source changed during worker staging:",
            "return false;",
        )

        commit = cpp_function_body(
            source,
            "bool_t CEffectCatalog::Commit_ProductLoadStage(\n\tconst shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT>& pResult,\n\tEFFECT_PRODUCT_LOAD_COMMIT_RECEIPT& OutCommitReceipt,",
        )
        for token in (
            "g_iCatalogOwnerThreadId != static_cast<uint32_t>(GetCurrentThreadId())",
            "g_iRuntimeRevision != pResult->Request.iCatalogRevision",
            "pResult->Request.pSourceRegistrationIdentity.get()",
            "Source->second->DocumentPath != pResult->Request.DocumentPath",
            "Product Effect source registration changed during worker staging.",
            "g_Effects.emplace(EffectAssetId, pResult->pDocument)",
            "g_Effects.erase(InsertedDocument);",
            "OutCommitReceipt = std::move(CommitReceipt);",
        ):
            self.assertIn(token, commit)
        # owner는 새 문서를 게시하기 전에 worker가 돌려준 핸들과 바이트 수를 확인한다.
        self.assert_steps_in_order(
            commit,
            "if (!bHasCurrentDocument)",
            "nullptr == pResult->pSourceReadLease",
            "pResult->pSourceReadLease->Handle == INVALID_HANDLE_VALUE",
            "0u == pResult->Request.iSourceByteCount",
            "Product Effect staged source has no retained read lease.",
            "return false;",
            "g_Effects.emplace(EffectAssetId, pResult->pDocument)",
            "OutCommitReceipt = std::move(CommitReceipt);",
        )

        rollback = cpp_function_body(
            source,
            "bool_t CEffectCatalog::Rollback_ProductLoadStage(",
        )
        for token in (
            "Product Effect load-stage rollback exact identity is stale.",
            "Document->second.get() != Result->pDocument.get()",
            "g_VisualProjections.erase(Projection);",
            "g_Effects.erase(Document);",
            "CommitReceipt.Invalidate();",
        ):
            self.assertIn(token, rollback)

    # unittest가 발견해 실행하는 계약 검사다. 본문에서 source.index 호출 경로를 검사한다.
    def test_product_resource_root_precedence_and_containment_remain_typed(self) -> None:
        source = read(RUNTIME_ASSET_ROOT)
        roots = cpp_function_body(source, "filesystem::path CRuntimeAssetRoot::Get_ResourceRoot()")
        self.assert_steps_in_order(
            roots,
            'ReadEnvironmentPath(L"LOSTARK_RESOURCE_ROOT")',
            "if (!configuredRoot.empty()) return configuredRoot;",
            'ReadEnvironmentPath(L"LOSTARK_SHARED_ASSET_ROOT")',
            "if (!configuredAssetRoot.empty()) return configuredAssetRoot;",
            "GetModuleDirectory()",
        )
        resolve = cpp_function_body(source, "filesystem::path CRuntimeAssetRoot::Resolve(")
        self.assertIn("ResolveInsideRoot(Get(), relativePath)", resolve)
        containment = cpp_function_body(source, "filesystem::path ResolveInsideRoot(")
        for token in (
            "relativePath.is_absolute()",
            "relativePath.has_root_path()",
            "Canonicalize(root / relativePath)",
            "!IsInsideRoot(canonicalRoot, canonicalCandidate)",
        ):
            self.assertIn(token, containment)


if __name__ == "__main__":
    unittest.main()
