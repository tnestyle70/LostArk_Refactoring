from __future__ import annotations

import copy
import json
import tempfile
import unittest
from pathlib import Path
from typing import Any, Callable

import build_artist_31470_custom_handler_oracle as builder
import verify_artist_31470_custom_handler_oracle as oracle
from effect_source_contract_io import load_strict_json_object


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / (
    "Data/Effects/Imported/Artist/Candidates/"
    "skill.31470.source-execution-semantics.receipt.json"
)
RECEIPT = ROOT / (
    "Data/Effects/Imported/Artist/Candidates/"
    "skill.31470.custom-handler-oracle.receipt.json"
)


class Artist31470CustomHandlerOracleTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 load_strict_json_object도 호출한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.source = load_strict_json_object(SOURCE)
        cls.receipt = load_strict_json_object(RECEIPT)

    # 호출 위치 · Artist31470CustomHandlerOracleTests.assert_mutation_rejected
    # receipt['receiptSha256']에 oracle.canonical_sha256(unsigned) 값을 기록한다.
    @staticmethod
    def reseal(receipt: dict[str, Any]) -> None:
        unsigned = copy.deepcopy(receipt)
        unsigned.pop("receiptSha256", None)
        receipt["receiptSha256"] = oracle.canonical_sha256(unsigned)

    # 대표 호출 위치 · Artist31470CustomHandlerOracleTests.test_module_owner_id_cannot_be_empty
    # 전달받은 pattern 값을 self.assertRaisesRegex 호출에 넘겨 하위 처리를 수행한다.
    def assert_mutation_rejected(
        self, mutation: Callable[[dict[str, Any]], None], pattern: str
    ) -> None:
        changed = copy.deepcopy(self.receipt)
        mutation(changed)
        self.reseal(changed)
        with self.assertRaisesRegex(ValueError, pattern):
            builder.validate_receipt(changed, self.source)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 builder.validate_receipt 호출 경로를 검사한다.
    def test_baseline_builder_and_independent_oracle(self) -> None:
        builder.validate_receipt(self.receipt, self.source)
        result = oracle.verify_shallow(ROOT, self.source, self.receipt)
        self.assertEqual(result, {
            "ready": 370,
            "blocked": 29,
            "distributionReady": 626,
            "distributionBlocked": 3,
        })

    # unittest가 이 테스트 메서드를 실행한다. self.receipt['summary']['ownerlessBlockerCount']의 기댓값은 0이다.
    def test_all_29_source_blockers_have_one_explicit_owner_row(self) -> None:
        owners = self.receipt["moduleBlockerOwnership"]
        self.assertEqual(len(owners), 29)
        self.assertEqual(len({row["moduleOccurrenceId"] for row in owners}), 29)
        self.assertTrue(all(row["ownerIds"] for row in owners))
        self.assertEqual(
            sum(row["postJoinDecision"] == "READY_FOR_HANDLER" for row in owners), 0
        )
        self.assertEqual(
            sum(row["postJoinDecision"] == "BLOCKED" for row in owners), 29
        )
        self.assertEqual(self.receipt["summary"]["ownerlessBlockerCount"], 0)
        self.assertEqual(
            self.receipt["summary"]["projectedDistributionDecisionCountsAfterJoin"],
            {"READY_FOR_HANDLER": 626, "BLOCKED": 3},
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_json_version_requires_exact_integer(self) -> None:
        self.assert_mutation_rejected(
            lambda row: row.__setitem__("formatVersion", True), "version changed"
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_standard_class_cannot_be_normalized(self) -> None:
        self.assert_mutation_rejected(
            lambda row: row["standardSeededHandlers"][0].__setitem__(
                "exactSourceClass", "particlemodulecolor"
            ),
            "class order changed",
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_current_evidence_cannot_create_capability_grant(self) -> None:
        # test_current_evidence_cannot_create_capability_grant에서 self.assert_mutation_rejected에 함수로 전달한다.
        def mutate(receipt: dict[str, Any]) -> None:
            handler = receipt["standardSeededHandlers"][0]
            receipt["capabilityGrants"].append({
                "handlerCapabilityId": handler["candidateHandlerCapabilityId"],
                "exactSourceClass": handler["exactSourceClass"],
                "baseHandlerCapabilityId": handler["baseHandlerCapabilityId"],
                "grant": "EXACT_CLASS_HANDLER_ALIAS",
                "requiredEvidenceDecision": "CURRENT_REVISION_CROSS_REVISION_ALIAS_EVIDENCE",
            })

        self.assert_mutation_rejected(
            mutate, "grant denominator|created a capability grant"
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_standard_occurrence_cannot_be_reassigned(self) -> None:
        # test_standard_occurrence_cannot_be_reassigned에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 left['moduleOccurrenceId'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            left = receipt["standardSeededHandlers"][0]["occurrences"][0]
            right = receipt["standardSeededHandlers"][1]["occurrences"][0]
            left["moduleOccurrenceId"] = right["moduleOccurrenceId"]

        self.assert_mutation_rejected(mutate, "occurrence identity|source occurrence join")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_fixed_source_seed_cannot_be_resealed(self) -> None:
        # test_fixed_source_seed_cannot_be_resealed에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 sample['fixedSeed'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            sample = receipt["standardSeededHandlers"][0]["occurrences"][0][
                "diagnosticFixedSeedInputs"
            ][0]
            sample["fixedSeed"] += 1

        self.assert_mutation_rejected(mutate, "diagnostic input|source occurrence join")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_fixed_stream_value_cannot_be_resealed(self) -> None:
        # test_fixed_stream_value_cannot_be_resealed에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 sample['randomUnits'][0] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            sample = receipt["standardSeededHandlers"][0]["occurrences"][0][
                "diagnosticFixedSeedInputs"
            ][0]
            sample["randomUnits"][0] += 0.125
            handler_input = {
                name: copy.deepcopy(sample[name]) for name in (
                    "payloadSha256", "emitterTime", "fixedSeed", "fixedSeedSource",
                    "randomStreamAlgorithm", "randomStreamDrawOffset", "randomUnits",
                    "evaluatedDistributions",
                )
            }
            digest = oracle.canonical_sha256(handler_input)
            sample["typedInputSha256"] = digest

        self.assert_mutation_rejected(mutate, "diagnostic input|source occurrence join")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_native_dispatch_decision_cannot_be_resealed(self) -> None:
        self.assert_mutation_rejected(
            lambda row: row["standardSeededHandlers"][0][
                "currentNativeDispatchEvidence"
            ].__setitem__("decision", "INFERRED_FROM_NAME"),
            "native dispatch proof changed",
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_custom_handler_blocker_cannot_be_removed(self) -> None:
        # test_custom_handler_blocker_cannot_be_removed에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 row['decision'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            row = receipt["blockedCustomModuleHandlers"][0]
            row["decision"] = "READY_FOR_EXACT_NATIVE_ALIAS"
            row["blockers"] = []

        self.assert_mutation_rejected(mutate, "custom handler blocker")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_custom_handler_occurrence_cannot_move_family(self) -> None:
        # test_custom_handler_occurrence_cannot_move_family에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 receipt['blockedCustomModuleHandlers'][0]['occurrenceIds'][0] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            receipt["blockedCustomModuleHandlers"][0]["occurrenceIds"][0] = (
                receipt["blockedCustomModuleHandlers"][1]["occurrenceIds"][0]
            )

        self.assert_mutation_rejected(mutate, "occurrence identity|source occurrence join")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_custom_distribution_blocker_cannot_be_removed(self) -> None:
        # test_custom_distribution_blocker_cannot_be_removed에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 row['decision'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            row = receipt["blockedCustomDistributionEvaluator"]
            row["decision"] = "READY_FOR_HANDLER"
            row["blockers"] = []

        self.assert_mutation_rejected(mutate, "custom distribution blocker")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_module_owner_row_cannot_be_dropped(self) -> None:
        self.assert_mutation_rejected(
            lambda row: row["moduleBlockerOwnership"].pop(),
            "module blocker ownership coverage|summary changed",
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_module_owner_id_cannot_be_empty(self) -> None:
        self.assert_mutation_rejected(
            lambda row: row["moduleBlockerOwnership"][0].__setitem__("ownerIds", []),
            "owner is empty|source join changed",
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_module_owner_cannot_be_reassigned(self) -> None:
        # test_module_owner_cannot_be_reassigned에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 blocked['ownerIds'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            blocked = next(
                row for row in receipt["moduleBlockerOwnership"]
                if row["ownerKind"] == "BLOCKED_CURRENT_REVISION_ALIAS_EVIDENCE_ONLY"
            )
            blocked["ownerIds"] = [
                receipt["standardSeededHandlers"][1]["handlerEvidenceId"]
            ]

        self.assert_mutation_rejected(mutate, "source join changed")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_distribution_owner_row_cannot_be_dropped(self) -> None:
        self.assert_mutation_rejected(
            lambda row: row["distributionBlockerOwnership"].pop(),
            "distribution blocker ownership coverage|summary changed",
        )

    # unittest가 이 테스트 메서드를 실행한다. matrix['summary']['executionReadinessDecision']의 기댓값은 'BLOCKED'이다.
    def test_all_29_feasibility_rows_are_explicit_and_blocked(self) -> None:
        matrix = self.receipt["feasibilityMatrix"]
        rows = matrix["moduleRows"]
        self.assertEqual(len(rows), 29)
        self.assertEqual(len({row["moduleOccurrenceId"] for row in rows}), 29)
        self.assertTrue(all(
            set(row) == set(builder.FEASIBILITY_MODULE_ROW_FIELDS)
            and row["pilotDecision"] == "BLOCKED"
            and row["executionDecision"] == "BLOCKED"
            and row["oracleProvider"]["providerId"] is None
            and row["pilotFixtureIds"] == []
            and row["numericOracleExpectedOutput"]["numericValues"] == []
            and row["pilotExpectedMutatedOutputs"]["numericValues"] == []
            and row["numericTolerance"]["absolute"] is None
            and row["numericTolerance"]["relative"] is None
            and row["owner"]["role"] == "SOURCE_SPECIALIST"
            and row["owner"]["finalCapabilityId"]
            and row["remainingBlockers"]
            for row in rows
        ))
        self.assertEqual(
            sum(
                row["fidelityDecision"]
                == "CURRENT_REVISION_CROSS_REVISION_ALIAS_EVIDENCE"
                for row in rows
            ),
            11,
        )
        self.assertEqual(matrix["summary"]["executionReadinessDecision"], "BLOCKED")
        self.assertEqual(matrix["summary"]["unresolvedExecutionRowCount"], 29)

    # unittest가 이 테스트 메서드를 실행한다.
    def test_current_only_seeded_row_cannot_be_resealed_source_exact(self) -> None:
        # test_current_only_seeded_row_cannot_be_resealed_source_exact에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 row['fidelityDecision'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            row = next(
                row for row in receipt["feasibilityMatrix"]["moduleRows"]
                if row["family"] == "STANDARD_SEEDED_HANDLER"
            )
            row["fidelityDecision"] = "SOURCE_EXACT"

        self.assert_mutation_rejected(
            mutate, "feasibility matrix|current seeded feasibility fidelity"
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_actual_output_cannot_be_fabricated_by_coordinated_reseal(self) -> None:
        # test_actual_output_cannot_be_fabricated_by_coordinated_reseal에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 row['oracleProvider'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            row = receipt["feasibilityMatrix"]["moduleRows"][0]
            row["oracleProvider"] = {
                "providerId": "invented.native.capture.v1",
                "requiredProvider": row["oracleProvider"]["requiredProvider"],
                "decision": "AVAILABLE",
            }
            row["independentOracleImplementation"] = {
                "implementationId": "invented.independent.oracle.v1",
                "decision": "IMPLEMENTED",
            }
            row["pilotFixtureIds"] = ["invented-fixture"]
            row["numericOracleExpectedOutput"]["numericValues"] = [1.0]
            row["pilotExpectedMutatedOutputs"]["numericValues"] = [1.0]
            row["numericTolerance"] = {
                "absolute": 1e-6,
                "relative": 1e-6,
                "decision": "DEFINED",
            }
            row["pilotDecision"] = "FEASIBLE"
            row["executionDecision"] = "READY_FOR_HANDLER"
            row["remainingBlockers"] = []

        self.assert_mutation_rejected(
            mutate, "feasibility matrix|unavailable output oracle"
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_feasibility_final_owner_cannot_be_cleared(self) -> None:
        # test_feasibility_final_owner_cannot_be_cleared에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 receipt['feasibilityMatrix']['moduleRows'][0]['owner'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            receipt["feasibilityMatrix"]["moduleRows"][0]["owner"] = {
                "role": "SOURCE_SPECIALIST",
                "finalCapabilityId": "",
                "responsibility": "",
            }

        self.assert_mutation_rejected(mutate, "feasibility matrix")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_diagnostic_input_digest_is_not_an_output_oracle(self) -> None:
        self.assertEqual(self.receipt["capabilityGrants"], [])
        for handler in self.receipt["standardSeededHandlers"]:
            self.assertEqual(handler["actualNativeParticleOutputOracle"]["sampleCount"], 0)
            self.assertFalse(
                handler["actualNativeParticleOutputOracle"]["inputDigestParityAccepted"]
            )
            for occurrence in handler["occurrences"]:
                self.assertTrue(all(
                    sample["role"]
                    == "DIAGNOSTIC_TYPED_INPUT_NOT_NATIVE_PARTICLE_OUTPUT_ORACLE"
                    for sample in occurrence["diagnosticFixedSeedInputs"]
                ))

    # unittest가 이 테스트 메서드를 실행한다.
    def test_wrapper_dataflow_cannot_be_resealed(self) -> None:
        # test_wrapper_dataflow_cannot_be_resealed에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 dataflow['fifthArgumentStoreOffset'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            dataflow = receipt["standardSeededHandlers"][0][
                "currentNativeDispatchEvidence"
            ]["randomStreamFifthArgumentDataflow"]
            dataflow["fifthArgumentStoreOffset"] += 1

        self.assert_mutation_rejected(
            mutate, "native dispatch proof|source occurrence join|feasibility matrix"
        )

    # unittest가 이 테스트 메서드를 실행한다.
    def test_random_seed_info_child_chain_cannot_be_resealed(self) -> None:
        # test_random_seed_info_child_chain_cannot_be_resealed에서 self.assert_mutation_rejected에 함수로 전달한다.
        def mutate(receipt: dict[str, Any]) -> None:
            receipt["standardSeededHandlers"][0]["currentScriptClassEvidence"][
                "directChildren"
            ][0]["name"] = "renamedseedinfo"

        self.assert_mutation_rejected(mutate, "script evidence|source occurrence join")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_distribution_feasibility_rows_remain_blocked(self) -> None:
        rows = self.receipt["feasibilityMatrix"]["distributionRows"]
        self.assertEqual(len(rows), 3)
        self.assertTrue(all(
            row["oracleProvider"] is None
            and row["pilotFixtureIds"] == []
            and row["numericTolerance"] is None
            and row["executionDecision"] == "BLOCKED"
            and row["owner"]["finalCapabilityId"]
            for row in rows
        ))

    # unittest가 이 테스트 메서드를 실행한다.
    def test_product_admission_cannot_be_opened(self) -> None:
        # test_product_admission_cannot_be_opened에서 self.assert_mutation_rejected에 함수로 전달한다. 시험 사본의 receipt['productAdmission']['allowed'] 값을 바꿔 이 조건에서의 검증 결과를 확인한다.
        def mutate(receipt: dict[str, Any]) -> None:
            receipt["productAdmission"]["allowed"] = True
            receipt["productAdmission"]["blockers"] = []

        self.assert_mutation_rejected(mutate, "Product blocker boundary|Product admission")

    # unittest가 이 테스트 메서드를 실행한다.
    def test_source_execution_identity_cannot_be_resealed(self) -> None:
        self.assert_mutation_rejected(
            lambda row: row["sourceExecutionReceipt"].__setitem__(
                "canonicalJsonSha256", "0" * 64
            ),
            "source execution receipt join changed",
        )

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_duplicate_top_level_key_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "duplicate.json"
            path.write_text('{"schema":"a","schema":"b"}', encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "duplicate JSON key"):
                load_strict_json_object(path)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_duplicate_nested_key_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "duplicate.json"
            path.write_text('{"outer":{"x":1,"x":2}}', encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "duplicate JSON key"):
                load_strict_json_object(path)

    # unittest가 이 테스트 메서드를 실행한다. ValueError 예외를 기대하는 경로를 확인한다.
    def test_native_binary_byte_mutation_is_rejected(self) -> None:
        source_path = Path(
            r"C:\ProgramData\Smilegate\Games\LOSTARK\Binaries\Win64\EFEngine.dll"
        )
        if not source_path.is_file():
            self.skipTest("installed EFEngine.dll unavailable")
        with tempfile.TemporaryDirectory() as temporary:
            changed = Path(temporary) / "EFEngine.dll"
            data = bytearray(source_path.read_bytes())
            data[-1] ^= 1
            changed.write_bytes(data)
            with self.assertRaisesRegex(ValueError, "native binary SHA changed"):
                builder.verify_file_identity(changed, builder.EXPECTED_NATIVE["EFEngine.dll"])


if __name__ == "__main__":
    unittest.main()
