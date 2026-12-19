
try:
    from Tools.EffectPipeline.effect_authoring_paths import resolve_effect_path
except ModuleNotFoundError:
    from effect_authoring_paths import resolve_effect_path

import sys as _cpp_domain_sys
from pathlib import Path as _CppDomainPath
_cpp_domain_sys.path.insert(0, str(_CppDomainPath(__file__).resolve().parents[1] / "Build"))
from cpp_source_domains import cpp_function_definition, read_source_text
import json
import unittest
from pathlib import Path


class EffectToolBufferedComboTests(unittest.TestCase):
    # unittest가 이 클래스의 첫 테스트 전에 실행한다. 여기서 Path(__file__).resolve도 호출한다.
    @classmethod
    def setUpClass(cls) -> None:
        cls.repository_root = Path(__file__).resolve().parents[2]
        cls.header = read_source_text(cls.repository_root / "Client/Public/Effect_Tool.h", encoding="utf-8")
        cls.source = read_source_text(cls.repository_root / "Client/Private/Effect_Tool.cpp", encoding="utf-8")
        cls.player_skills = json.loads(
            read_source_text(cls.repository_root / "Data/Balance/PlayerSkills.json",
                encoding="utf-8"
            )
        )["skills"]
        cls.artist_bindings = json.loads(
            read_source_text(cls.repository_root
                / "Data/Animation/Authored/Artist/Artist.skillbindings.json", encoding="utf-8")
        )["bindings"]
        cls.dimensionmaster_bindings = json.loads(
            read_source_text(cls.repository_root
                / "Data/Animation/Authored/DimensionMaster/DimensionMaster.skillbindings.json", encoding="utf-8")
        )["bindings"]
        cls.artist_r_ba4_effect = json.loads(
            read_source_text(resolve_effect_path(cls.repository_root
                / "Data/Effects/Authored/effect.artist.skill.31210.ba4.unified.effect.json"), encoding="utf-8")
        )

    # unittest가 이 테스트 메서드를 실행한다. self.header에서 'm_bBufferedComboTestActive'의 존재를 확인한다.
    def test_combo_skill_root_exposes_explicit_authoring_test(self) -> None:
        self.assertIn('ImGui::Button("Play Buffered Combo Test")', self.source)
        self.assertIn("Try_PlayBufferedComboTest(*pProductEntry)", self.source)
        self.assertIn("PLAYER_SKILL_KIND::COMBO", self.source)
        self.assertIn("m_bBufferedComboTestActive", self.header)

    # unittest가 이 테스트 메서드를 실행한다. builder에서 'ServerTiming.iActionDurationMs'의 존재를 확인한다.
    def test_server_buffer_boundaries_are_not_inferred_from_effect_lifetime(self) -> None:
        builder = cpp_function_definition(
            self.source, "bool_t Client::CEffect_Tool::Try_BuildBufferedComboAnimationClips("
        )
        self.assertIn("ServerTiming.iActionDurationMs", builder)
        self.assertIn("ServerTiming.iComboAdvanceMs", builder)
        self.assertIn("bFinalStage ?", builder)
        self.assertIn("Clip.iSourceStartMs", builder)
        self.assertIn("Clip.fPlayRate", builder)
        self.assertIn("Trimmed.iPlayMs", builder)

    # unittest가 이 테스트 메서드를 실행한다. builder에서 'unordered_set'의 부재를 확인한다.
    def test_repeated_clip_names_remain_ordered_occurrences(self) -> None:
        builder = cpp_function_definition(
            self.source, "bool_t Client::CEffect_Tool::Try_BuildBufferedComboAnimationClips("
        )
        self.assertIn("StagedClips.emplace_back(Clip);", builder)
        self.assertIn("StagedClips.push_back(std::move(Trimmed));", builder)
        self.assertNotIn("std::unique", builder)
        self.assertNotIn("unordered_set", builder)

    # unittest가 이 테스트 메서드를 실행한다. self.header에서 'fHoldAfterSeconds'의 존재를 확인한다.
    def test_server_stage_can_hold_the_authored_final_pose(self) -> None:
        self.assertIn("fHoldAfterSeconds", self.header)
        self.assertIn(
            "StagedClips.back().fHoldAfterSeconds += fRemainingWallSeconds",
            self.source,
        )
        self.assertIn("WallDuration + Clip.fHoldAfterSeconds", self.source)
        self.assertGreaterEqual(self.source.count("Resolve_PreviewSequenceSample("), 2)
        self.assertIn("Sample.iClipIndex, bHoldingEndPose || !m_Preview.bPlaying", self.source)
        timeline = (self.repository_root / "Client/Private/ActionPresentationTimeline.cpp").read_text(encoding="utf-8")
        self.assertIn("Clips.subspan(i, 1u), LocalWall, Staged", timeline)
        self.assertIn("Clips[i].bLoop && LocalWall >= WallBudgets[i]", timeline)
        self.assertIn(
            "Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds)",
            self.source,
        )

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 row.index 호출 경로를 검사한다.
    def test_exact_product_play_remains_a_separate_mode(self) -> None:
        row = cpp_function_definition(self.source, "void Client::CEffect_Tool::Render_AllEffects_ProductCue(")
        product_play = row[
            row.index('ImGui::Button("Play Full Effect")') :
            row.index(
                "Render_VisualProgramAuthoring(Entry, iCue)",
                row.index('ImGui::Button("Play Full Effect")'),
            )
        ]
        self.assertIn("Try_SelectProductCue(Entry, iCue)", product_play)
        select_product = cpp_function_definition(
            self.source, "bool_t Client::CEffect_Tool::Try_SelectProductCue("
        )
        self.assertIn("Reset_BufferedComboTest();", select_product)
        self.assertIn("exact Product cue playback was restored", self.source)

    # unittest가 이 테스트 메서드를 실행한다. test_body에서 'RestoreBufferedComboRollback'의 존재를 확인한다.
    def test_failed_buffered_test_restores_the_previous_preview_transaction(self) -> None:
        test_body = cpp_function_definition(
            self.source, "bool_t Client::CEffect_Tool::Try_PlayBufferedComboTest("
        )
        snapshot = test_body.index("strPreviousTargetAsset")
        build = test_body.index("Try_BuildBufferedComboAnimationClips(")
        self.assertLess(snapshot, build)
        self.assertIn("RestoreBufferedComboRollback", test_body)
        self.assertGreaterEqual(
            test_body.count("RestoreBufferedComboRollback("), 3
        )
        self.assertIn(
            "RestoreBufferedComboRollback(false, RollbackError)", test_body
        )
        self.assertGreaterEqual(
            test_body.count("RestoreBufferedComboRollback(true, RollbackError)"), 2
        )
        for preserved_state in (
            "PreviousProductPreview",
            "fPreviousPreviewTimeSeconds",
            "bPreviousPreviewPlaying",
            "Select_TargetAsset(\n\t\t\t\t\tstrPreviousTargetAsset)",
            "Stage_WorldPreview(",
            "Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds)",
            "bPreviousReconstructedSourceRuntimeActive",
            "Try_StartArtist31470FullPreview()",
            "Seek_ReconstructedSourceRuntimeTimeline(",
            "PreviousPreviewSubmissionIsolation",
            "fPreviousProductCueActionFacingYawDegrees",
            "ePreviousAllEffectsClass",
            "strPreviousAuthoringDomainId",
        ):
            self.assertIn(preserved_state, test_body)

    # unittest가 이 테스트 메서드를 실행한다. self.header에서 'm_fBufferedComboTestOccurrenceOffsetSeconds'의 존재를 확인한다.
    def test_selected_product_occurrence_uses_its_server_chain_offset(self) -> None:
        dimensionmaster = next(
            skill for skill in self.player_skills if skill["skillId"] == 2050010
        )
        artist = next(
            skill for skill in self.player_skills if skill["skillId"] == 31210
        )
        dimensionmaster_binding = next(
            binding
            for binding in self.dimensionmaster_bindings
            if binding["skillId"] == 2050010
        )
        clips = dimensionmaster_binding["clips"]
        stages = dimensionmaster["comboStages"]
        self.assertEqual(len(clips), len(stages))
        self.assertEqual(
            [stage[0]["clip"] for stage in clips],
            ["pc_sp_m_00_sk_att_battle_1_01", "pc_sp_m_00_sk_att_battle_1_03",
             "pc_sp_m_00_sk_att_battle_1_04"],
        )
        self.assertEqual(
            [sum(stage["comboAdvanceMs"] for stage in stages[:index])
             for index in range(len(clips))],
            [0, 1400, 2467],
        )
        self.assertEqual(
            sum(stage["comboAdvanceMs"] for stage in artist["comboStages"][:2]),
            1200,
        )
        self.assertIn(
            "m_fBufferedComboTestOccurrenceOffsetSeconds", self.header
        )
        for function_name in (
            "f32_t Client::CEffect_Tool::Resolve_EffectSampleTime(",
            "f32_t Client::CEffect_Tool::Resolve_EffectTimelineTime(",
            "bool_t Client::CEffect_Tool::Is_ProductCueVisible(",
            "void Client::CEffect_Tool::Recalculate_PreviewDuration(\n    const EFFECT_DOCUMENT_DESC& Document)",
        ):
            function_body = cpp_function_definition(self.source, function_name)
            self.assertIn(
                "m_fBufferedComboTestOccurrenceOffsetSeconds", function_body
            )

    # unittest가 이 테스트 메서드를 실행한다. self.source에서 'bBufferedFinalClip'의 존재를 확인한다.
    def test_buffered_final_pose_releases_the_clock_for_the_effect_tail(self) -> None:
        artist = next(
            skill for skill in self.player_skills if skill["skillId"] == 31210
        )
        combo_seconds = sum(
            stage["comboAdvanceMs"] for stage in artist["comboStages"][:-1]
        ) / 1000.0 + artist["comboStages"][-1]["actionDurationMs"] / 1000.0
        visible_ends = [
            element["detail"]["timing"]["startDelaySeconds"]
            + element["detail"]["timing"]["lifeTimeSeconds"]
            for element in self.artist_r_ba4_effect["elements"]
            if element["visible"]
        ]
        self.assertAlmostEqual(combo_seconds, 1.733, places=3)
        self.assertGreater(max(visible_ends), combo_seconds)
        self.assertIn(
            "m_bBufferedComboTestActive && bLastClip", self.source
        )
        self.assertIn("bBufferedFinalClip", self.source)

    # unittest가 이 테스트 메서드를 실행한다. 본문에서 root_body.index 호출 경로를 검사한다.
    def test_action_facing_is_captured_only_when_the_occurrence_is_visible(self) -> None:
        root_start = self.source.index(
            "bool_t Client::CEffect_Tool::Resolve_PreviewRoot("
        )
        root_body = self.source[
            root_start : self.source.index(
                "bool_t Client::CEffect_Tool::Has_ProductCuePreview() const",
                root_start,
            )
        ]
        self.assertIn("const bool_t bCueVisible", root_body)
        self.assertIn("if (bCueVisible)", root_body)
        self.assertLess(
            root_body.index("if (bCueVisible)"),
            root_body.index("m_bProductCueActionFacingCaptured = true"),
        )

    # unittest가 이 테스트 메서드를 실행한다. skill['characterClass']의 기댓값은 'ARTIST'이다.
    def test_artist_r_is_three_server_owned_input_stages(self) -> None:
        skill = next(skill for skill in self.player_skills if skill["skillId"] == 31210)
        self.assertEqual(skill["characterClass"], "ARTIST")
        self.assertEqual(skill["inputSlot"], "R")
        self.assertEqual(skill["skillKind"], "COMBO")
        self.assertEqual(
            [stage["comboAdvanceMs"] for stage in skill["comboStages"]],
            [600, 600, 533],
        )

    # unittest가 이 테스트 메서드를 실행한다. self.source에서 'ServerTiming.iComboAdvanceMs'의 존재를 확인한다.
    def test_artist_r_buffered_chain_keeps_recovery_only_on_stage_one(self) -> None:
        binding = next(
            binding for binding in self.artist_bindings if binding["skillId"] == 31210
        )
        self.assertEqual(
            binding["clips"],
            [
                ["sdm_sk_skykongkong_01", "sdm_sk_skykongkong_03"],
                ["sdm_sk_skykongkong_01"],
                ["sdm_sk_skykongkong_02"],
            ],
        )
        # The explicit buffered test cuts the first stage at 600 ms, before
        # its no-next-input recovery clip, so R/R/R yields three attack rows.
        self.assertIn("ServerTiming.iComboAdvanceMs", self.source)


if __name__ == "__main__":
    unittest.main()
