#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "imgui.h"
#include "Effect_MaterialTemplate.h"
#include "Effect_ManualParticleAuthoring.h"
#include "Effect_MaterialDomainAuthoring.h"
#include "EffectAuthoringResourceTree.h"
#include "Loading_CharacterSkillBinding.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "EffectAuthoringTransfer.h"
#include "Loading_EffectCatalog.h"
#include "Effect_DocumentRenderer.h"
#include "EffectResourceCatalog.h"
#include "Effect_Object.h"
#include "Effect_RuntimeAuthority.h"
#include "Effect_ThumbnailCache.h"
#include "Effect_VisualProgramCorpus.h"
#include "GameInstance.h"
#include "Logic_DimensionMaster.h"
#include "MapEffectPlayer.h"
#include "Model.h"
#include "Profiler.h"
#include "Transform.h"
#include "CharacterPreviewPanel.h"
#include "EffectAuthoringSequencer.h"
#include <cctype>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

void CEffect_Tool::Render_PreviewFilterChoice(const char* pLabel, const EFFECT_PREVIEW_FILTER eFilter)
{
	if (ImGui::RadioButton(pLabel, m_Preview.eFilter == eFilter))
	{
		Try_SetPreviewFilter(eFilter);
	}
}

// 모델 미리보기 창을 구성한 뒤 해당 화면에서 선택한 대상을 Update_Picking으로 갱신한다.
void CEffect_Tool::Render_ModelViewWindow()
{
	ImGui::SetNextWindowPos(ImVec2(450.f, 35.f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(650.f, 660.f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowBgAlpha(0.f);

	if (!ImGui::Begin("Model View"))
	{
		ImGui::End();
		return;
	}

	if (Has_ClassMovieContext())
	{
		Render_ClassMovieControls();
		ImGui::End();
		return;
	}

	if (m_Sequencer.pSequencer)
	{
		m_pCharacterPreviewPanel->Render_Selector(false, {}, true);
		m_Sequencer.pSequencer->Render_ModelView();

		// 판단 1. ‘Native Clip Preview’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::CollapsingHeader("Native Clip Preview"))
		{
			ImGui::BeginDisabled(m_Sequencer.pSequencer->Owns_ModelClock());
			Render_AnimationControls(CAnimationTargetService::Resolve_Model());
			ImGui::EndDisabled();
		}

		if (!m_Preview.strStatus.empty())
		{
			ImGui::TextWrapped("%s", m_Preview.strStatus.c_str());
		}

		ImGui::End();
		return;
	}

	/* Boss and monster bodies use the same CModel preview contract as playable
       classes. Keeping them visible here lets an authored boss Effect be
       inspected without introducing a second preview renderer. */
	m_pCharacterPreviewPanel->Render_Selector(false, {}, true);

	const shared_ptr<Engine::CModel> pModel = CAnimationTargetService::Resolve_Model();

	Render_AnimationControls(pModel);

	const bool_t bValtanTarget = CAnimationTargetService::Resolve_AssetName() == VALTAN_ANIMATION_ASSET_NAME;

	if (bValtanTarget)
	{
		ImGui::SeparatorText("Valtan V0 Quick Start");
		ImGui::TextDisabled("Body + armor: MN_RPBF_01.wmodel | Axe: ValtanWeapon.wmodel | Socket: b_wp_r_01");

		if (ImGui::SmallButton("Actor Root##ValtanPivot"))
		{
			m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT;
			m_Preview.strPreviewAnchorSlotId = "root";
			Copy_Buffer(
				m_Preview.PreviewAnchorBuffer.data(),
				m_Preview.PreviewAnchorBuffer.size(),
				m_Preview.strPreviewAnchorSlotId);
			m_Preview.strStatus = "Valtan V0 pivot: actor root.";
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("Effect Root##ValtanPivot"))
		{
			constexpr const char_t* EFFECT_ROOT = "b_effectroot";
			float4x4_t Test{};

			if (CAnimationTargetService::Resolve_AnchorTransform(EFFECT_ROOT, &Test))
			{
				m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::MODEL_BONE;
				m_Preview.strPreviewAnchorSlotId = EFFECT_ROOT;
				Copy_Buffer(
					m_Preview.PreviewAnchorBuffer.data(),
					m_Preview.PreviewAnchorBuffer.size(),
					m_Preview.strPreviewAnchorSlotId);
				m_Preview.strStatus = "Valtan V0 pivot: b_effectroot.";
			}
			else
			{
				m_Preview.strStatus = "Valtan b_effectroot was not found.";
			}
		}

		ImGui::SameLine();

		if (ImGui::SmallButton("Axe b_wp_r_01##ValtanPivot"))
		{
			constexpr const char_t* AXE_SOCKET = "b_wp_r_01";
			float4x4_t Test{};

			if (CAnimationTargetService::Resolve_AnchorTransform(AXE_SOCKET, &Test))
			{
				m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::WEAPON_SOCKET;
				m_Preview.strPreviewAnchorSlotId = AXE_SOCKET;
				Copy_Buffer(
					m_Preview.PreviewAnchorBuffer.data(),
					m_Preview.PreviewAnchorBuffer.size(),
					m_Preview.strPreviewAnchorSlotId);
				m_Preview.strStatus = "Valtan V0 pivot: axe socket b_wp_r_01.";
			}
			else
			{
				m_Preview.strStatus = "Valtan axe socket b_wp_r_01 was not found.";
			}
		}

		ImGui::TextDisabled("Create a new Effect in All Effects > Create Effect, then add Elements in Effect Tool V1.");
	}

	ImGui::SeparatorText("Effect Pivot");

	if (m_ProductPreview.has_value())
	{
		const ANIMATION_EFFECT_CUE& Cue = m_ProductPreview->ProductCue.Cue;
		ImGui::TextWrapped(
			"Product cue placement: %s | %s | %s | %u ms",
			Cue.strAnchorSlotId.c_str(),
			EFFECT_FOLLOW_POLICY::FOLLOW == Cue.eFollowPolicy ? "follow" : "snapshot",
			EFFECT_ORIENTATION_POLICY::ANCHOR == Cue.eOrientationPolicy ? "anchor orientation" : "action facing",
			Cue.iStartMs);
		ImGui::TextDisabled("Product Play locks pivot and local transform to the admitted animation cue.");

		// 판단 2. m_iPlayerPreviewCueCandidateIndex를 m_PlayerPreviewCueCandidates의 첨자로 쓰기 전에 유효 범위인지 확인한다.
		// size()는 마지막 원소 다음 위치다.
		if (!m_PlayerPreviewCueCandidates.empty() &&
			m_iPlayerPreviewCueCandidateIndex < m_PlayerPreviewCueCandidates.size())
		{
			const ANIMATION_EFFECT_PREVIEW_CANDIDATE& Selected =
				m_PlayerPreviewCueCandidates[m_iPlayerPreviewCueCandidateIndex];
			const string SelectedLabel =
				"Stage " + std::to_string(Selected.iStageIndex + 1u) + " | " + Selected.Clip.strClipName;
			optional<size_t> PendingSelection;

			// 판단 2-1. ‘Product Cue Stage’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
			if (ImGui::BeginCombo("Product Cue Stage", SelectedLabel.c_str()))
			{
				for (size_t iCandidate = 0u; iCandidate < m_PlayerPreviewCueCandidates.size(); ++iCandidate)
				{
					const ANIMATION_EFFECT_PREVIEW_CANDIDATE& Candidate = m_PlayerPreviewCueCandidates[iCandidate];
					const string Label =
						"Stage " + std::to_string(Candidate.iStageIndex + 1u) + " | " + Candidate.Clip.strClipName;

					if (ImGui::Selectable(Label.c_str(), iCandidate == m_iPlayerPreviewCueCandidateIndex))
					{
						PendingSelection = iCandidate;
					}
				}

				ImGui::EndCombo();
			}

			ImGui::TextDisabled("Cue startMs: %u (read-only; authored by Animation events)", Selected.Cue.iStartMs);

			if (PendingSelection.has_value())
			{
				Select_PlayerPreviewCueCandidate(*PendingSelection);
			}
		}
	}
	else if (m_ValtanProductPreview.has_value())
	{
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue = m_ValtanProductPreview->Cue;
		ImGui::TextWrapped(
			"Valtan Product cue placement: %s | %s | source %u ms",
			Cue.strAnchorSlotId.c_str(),
			Cue.strFollowPolicy.c_str(),
			Cue.iSourceStartMs);
		ImGui::TextDisabled("Valtan Product Play locks pivot, transform, and source-local timing to this occurrence.");
	}

	Render_AnchorBoneSelector(pModel);
	ImGui::BeginDisabled(Has_ProductCuePreview());

	if (ImGui::Button("Set Effect Pivot Player"))
	{
		m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT;
		m_Preview.strStatus = "Effect follows the selected Character root.";
	}

	ImGui::SameLine();

	if (ImGui::Button("Set Effect Pivot Weapon"))
	{
		float4x4_t Test{};

		if (CAnimationTargetService::Resolve_AnchorTransform(m_Preview.strPreviewAnchorSlotId.c_str(), &Test))
		{
			m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::WEAPON_SOCKET;
			m_Preview.strStatus = "Effect follows weapon socket: " + m_Preview.strPreviewAnchorSlotId;
		}
		else
		{
			m_Preview.strStatus = "Selected weapon socket does not exist.";
		}
	}

	if (ImGui::Button("Set Effect Pivot Bone"))
	{
		float4x4_t Test{};

		if (CAnimationTargetService::Resolve_AnchorTransform(m_Preview.strPreviewAnchorSlotId.c_str(), &Test))
		{
			m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::MODEL_BONE;
			m_Preview.strStatus = "Effect follows model bone: " + m_Preview.strPreviewAnchorSlotId;
		}
		else
		{
			m_Preview.strStatus = "Selected model bone does not exist.";
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Clear Effect Pivot"))
	{
		m_Preview.ePreviewPivotKind = EFFECT_PREVIEW_PIVOT_KIND::WORLD;
		m_Preview.strStatus = "Effect uses the fixed world pivot.";
	}

	if (ImGui::Button("Pick World Pivot"))
	{
		m_Preview.bPendingWorldPivotPick = true;
		m_Preview.strStatus = "Click empty space in Model View to pick the world surface.";
	}

	ImGui::EndDisabled();

	ImGui::SeparatorText("Animation Cue Transfer");
	InputFloat3("Cue Local Position", m_CueTransferLocalTransform.vPosition);
	InputFloat3("Cue Local Rotation", m_CueTransferLocalTransform.vRotationDegrees);
	InputFloat3("Cue Local Scale", m_CueTransferLocalTransform.vScale);

	if (ImGui::RadioButton("Cue Follow", EFFECT_FOLLOW_POLICY::FOLLOW == m_eCueTransferFollowPolicy))
	{
		m_eCueTransferFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("Cue Snapshot", EFFECT_FOLLOW_POLICY::SNAPSHOT == m_eCueTransferFollowPolicy))
	{
		m_eCueTransferFollowPolicy = EFFECT_FOLLOW_POLICY::SNAPSHOT;
	}

	if (ImGui::RadioButton(
			"Cue Anchor Orientation",
			EFFECT_ORIENTATION_POLICY::ANCHOR == m_eCueTransferOrientationPolicy))
	{
		m_eCueTransferOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton(
			"Cue Action Facing",
			EFFECT_ORIENTATION_POLICY::ACTION_FACING == m_eCueTransferOrientationPolicy))
	{
		m_eCueTransferOrientationPolicy = EFFECT_ORIENTATION_POLICY::ACTION_FACING;
	}

	if (ImGui::RadioButton("Natural Stop", EFFECT_STOP_POLICY::NATURAL == m_eCueTransferStopPolicy))
	{
		m_eCueTransferStopPolicy = EFFECT_STOP_POLICY::NATURAL;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("Cue End Stop", EFFECT_STOP_POLICY::CUE_END == m_eCueTransferStopPolicy))
	{
		m_eCueTransferStopPolicy = EFFECT_STOP_POLICY::CUE_END;
	}

	if (EFFECT_STOP_POLICY::CUE_END == m_eCueTransferStopPolicy)
	{
		ImGui::InputScalar("Cue Duration (ms)", ImGuiDataType_U32, &m_iCueTransferDurationMs);
	}

	const bool_t bCueScaleValid = m_CueTransferLocalTransform.vScale.x > 0.f &&
								  m_CueTransferLocalTransform.vScale.y > 0.f &&
								  m_CueTransferLocalTransform.vScale.z > 0.f;
	const bool_t bHasAuthoringApproximate = m_ActiveDocument.has_value() && HasAuthoringApproximate(*m_ActiveDocument);
	const bool_t bCanTransfer =
		m_ActiveDocument.has_value() && !bHasAuthoringApproximate && !Has_ProductCuePreview() && !Has_UnsavedWork() &&
		m_bActiveDocumentMatchesRuntime && EFFECT_PREVIEW_PIVOT_KIND::WORLD != m_Preview.ePreviewPivotKind &&
		(EFFECT_ORIENTATION_POLICY::ACTION_FACING != m_eCueTransferOrientationPolicy ||
		 EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT == m_Preview.ePreviewPivotKind) &&
		nullptr != pModel && bCueScaleValid &&
		(EFFECT_STOP_POLICY::NATURAL == m_eCueTransferStopPolicy || m_iCueTransferDurationMs > 0u);

	ImGui::BeginDisabled(!bCanTransfer);

	if (ImGui::Button("Use Selected Effect in Animation Tool"))
	{
		const uint32_t iAnimation = pModel->Get_CurrentAnimIndex();
		const char_t* pClipName = pModel->Get_AnimationName(iAnimation);
		f32_t fPosition = 0.f;
		f32_t fDuration = 0.f;
		const f32_t fTicksPerSecond = pModel->Get_AnimationTickPerSecond(iAnimation);

		if (nullptr == pClipName || !pModel->Get_AnimationProgress(iAnimation, fPosition, fDuration) ||
			!std::isfinite(fTicksPerSecond) || fTicksPerSecond <= 0.f)
		{
			m_Preview.strStatus = "Current animation time cannot be transferred.";
		}
		else
		{
			EFFECT_AUTHORING_CUE_TRANSFER Transfer;
			Transfer.iTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();
			Transfer.strAnimationAssetId = CAnimationTargetService::Resolve_AssetName();
			Transfer.strClipName = pClipName;
			Transfer.iTimeMs = static_cast<uint32_t>((std::max)(0.f, fPosition / fTicksPerSecond * 1000.f));
			Transfer.iDurationMs =
				EFFECT_STOP_POLICY::CUE_END == m_eCueTransferStopPolicy ? m_iCueTransferDurationMs : 0u;
			Transfer.strEffectAssetId = m_ActiveDocument->strEffectAssetId;
			Transfer.strAnchorSlotId = EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT == m_Preview.ePreviewPivotKind
										   ? "root"
										   : m_Preview.strPreviewAnchorSlotId;
			Transfer.ePivotKind = EFFECT_PREVIEW_PIVOT_KIND::PLAYER_ROOT == m_Preview.ePreviewPivotKind
									  ? EFFECT_CUE_PIVOT_KIND::PLAYER_ROOT
									  : (EFFECT_PREVIEW_PIVOT_KIND::WEAPON_SOCKET == m_Preview.ePreviewPivotKind
											 ? EFFECT_CUE_PIVOT_KIND::WEAPON_SOCKET
											 : EFFECT_CUE_PIVOT_KIND::MODEL_BONE);
			Transfer.LocalTransform = m_CueTransferLocalTransform;
			Transfer.eFollowPolicy = m_eCueTransferFollowPolicy;
			Transfer.eOrientationPolicy = m_eCueTransferOrientationPolicy;
			Transfer.eStopPolicy = m_eCueTransferStopPolicy;
			CEffectAuthoringTransfer::Publish(std::move(Transfer));
			m_Preview.strStatus =
				"Queued admitted Effect cue for Animation Tool: " + m_ActiveDocument->strEffectAssetId;
		}
	}

	ImGui::EndDisabled();

	if (!bCanTransfer)
	{
		ImGui::TextDisabled(
			"%s",
			bHasAuthoringApproximate
				? "Animation Cue Transfer refuses a document containing APPROXIMATE authoring carriers; Open/Edit/Save/Test/Solo/Family preview remain available."
			: Has_ProductCuePreview()
				? "Product Play consumes the existing admitted cue; use manual Document preview to author a new transfer."
				: "Save the exact runtime-admitted Effect, then choose Player/Weapon/Bone pivot.");
	}

	ImGui::SeparatorText("Effect Preview");

	Render_PreviewFilterChoice("Complete Effect", EFFECT_PREVIEW_FILTER::COMPLETE);
	ImGui::SameLine();
	Render_PreviewFilterChoice("All Particles", EFFECT_PREVIEW_FILTER::SOLO_PARTICLE_SYSTEM);
	ImGui::SameLine();
	Render_PreviewFilterChoice("Standalone Mesh", EFFECT_PREVIEW_FILTER::SOLO_STANDALONE_MESHES);
	ImGui::SameLine();
	Render_PreviewFilterChoice("Mesh Particles", EFFECT_PREVIEW_FILTER::SOLO_MESH_EMITTERS);
	ImGui::SameLine();
	Render_PreviewFilterChoice("Standalone Sprite", EFFECT_PREVIEW_FILTER::SOLO_STANDALONE_SPRITES);
	ImGui::SameLine();
	Render_PreviewFilterChoice("Sprite Particles", EFFECT_PREVIEW_FILTER::SOLO_SPRITE_EMITTERS);
	ImGui::SameLine();
	Render_PreviewFilterChoice("Solo Element", EFFECT_PREVIEW_FILTER::SOLO_SELECTED);
	ImGui::SameLine();
	Render_PreviewFilterChoice("Mute Element", EFFECT_PREVIEW_FILTER::MUTE_SELECTED);
	Render_PreviewFilterChoice("Solo Group", EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP);
	ImGui::SameLine();
	Render_PreviewFilterChoice("Mute Group", EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP);

	if ((EFFECT_PREVIEW_FILTER::SOLO_SELECTED == m_Preview.eFilter ||
		 EFFECT_PREVIEW_FILTER::MUTE_SELECTED == m_Preview.eFilter) &&
		m_Preview.strPreviewIsolationElementId.empty())
	{
		ImGui::TextDisabled("Use an Element Solo button to set the preview target.");
	}

	if ((EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP == m_Preview.eFilter ||
		 EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP == m_Preview.eFilter) &&
		m_Preview.strPreviewIsolationGroupId.empty())
	{
		ImGui::TextDisabled("Use a Play Group button to set the group preview target.");
	}

	const bool_t bPreviousScreenPost = m_Preview.bPreviewScreenPostEnabled;

	if (ImGui::Checkbox("Screen Post", &m_Preview.bPreviewScreenPostEnabled) && m_ActiveDocument.has_value())
	{
		EFFECT_DOCUMENT_DESC Staged = *m_ActiveDocument;

		if (m_EffectDetail.bParticleSystemDraftDirty)
		{
			Apply_ParticleSystemDraft(Staged);
		}

		if (m_EffectDetail.bDetailDraftDirty)
		{
			Apply_DetailDraft(Staged);
		}

		if (m_EffectDetail.bModelCueDraftDirty)
		{
			Apply_ModelCueDraft(Staged);
		}

		const f32_t fPreviousDuration = m_Preview.fDurationSeconds;

		Recalculate_PreviewDuration(Build_PreviewDocument(Staged));

		if (!Stage_WorldPreview(Staged))
		{
			m_Preview.bPreviewScreenPostEnabled = bPreviousScreenPost;
			m_Preview.fDurationSeconds = fPreviousDuration;
		}
	}

	ImGui::SameLine();
	ImGui::TextDisabled("A/B isolate without editing the Authored document");

	ImGui::SeparatorText("Timeline");

	if (m_Sequencer.pSequencer && m_Sequencer.pSequencer->Is_Active() && m_Sequencer.pSequencer->Is_ElementPreview())
	{
		m_Preview.fTimeSeconds = static_cast<float>(m_Sequencer.pSequencer->ClockMs()) * .001f;
		ImGui::Text("Element preview: %.3f s", m_Preview.fTimeSeconds);
		ImGui::TextWrapped(
			"Use Play, Pause and Time in the Effect Sequencer to inspect this element. Stop returns to the saved sequence.");
	}
	else
	{
		if (ImGui::Button(m_Preview.bPlaying ? "Pause" : "Play"))
		{
			if (m_Preview.bPlaying)
			{
				m_Preview.bPlaying = false;
				Set_SynchronizedAnimationPaused(true);
			}
			else if (m_ValtanCombatObjectIndependentPreview.has_value())
			{
				if (m_Preview.fTimeSeconds >= m_Preview.fDurationSeconds)
				{
					Start_WorldPreviewFromBeginning();
				}
				else
				{
					m_Preview.bPreviewVisibleRequested = true;
					m_Preview.bPlaying = true;
				}
			}
			else if (nullptr != m_pWorldPreviewObject.lock())
			{
				if (m_bReconstructedSourceRuntimeActive && m_bReconstructedSourceRuntimeNaturalTailActive)
				{
					m_Preview.bPreviewVisibleRequested = true;
					m_Preview.bPlaying = true;
					Set_SynchronizedAnimationPaused(true);
				}
				else if (m_Preview.fTimeSeconds >= m_Preview.fDurationSeconds)
				{
					Start_WorldPreviewFromBeginning();
				}
				else
				{
					m_Preview.bPreviewVisibleRequested = true;
					m_Preview.bPlaying = true;
					Set_SynchronizedAnimationPaused(m_bReconstructedSourceRuntimeStartPending);
				}
			}
			else if (m_ActiveDocument.has_value() && m_bActiveDocumentDrawable)
			{
				Start_WorldPreviewFromBeginning();
			}
		}

		ImGui::SameLine();

		if (ImGui::Checkbox("Loop", &m_Preview.bLoop))
		{
			if (m_bReconstructedSourceRuntimeActive && m_bReconstructedSourceRuntimeNaturalTailActive &&
				m_Preview.bLoop)
			{
				Start_WorldPreviewFromBeginning();
			}
			else
			{
				Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);

				if (m_bReconstructedSourceRuntimeActive)
				{
					m_fReconstructedSourceRuntimeClockSeconds = m_Preview.fTimeSeconds;
				}

				Set_SynchronizedAnimationPaused(
					!m_Preview.bPlaying || m_bReconstructedSourceRuntimeStartPending ||
					m_bReconstructedSourceRuntimeNaturalTailActive);
			}
		}

		ImGui::SameLine();

		if (ImGui::Button("Restart + Play"))
		{
			Start_WorldPreviewFromBeginning();
		}

		ImGui::Text(
			"World Preview: %s | Timeline %.3f / %.3f s",
			m_Preview.bPlaying ? "PLAYING" : "PAUSED",
			m_Preview.fTimeSeconds,
			m_Preview.fDurationSeconds);

		const f32_t fEffectTimelineStart = Resolve_EffectTimelineTime(0.f);
		ImGui::Text(
			"Effect local: %.3f s | Effect 0 = Timeline %.3f s",
			Resolve_EffectSampleTime(m_Preview.fTimeSeconds),
			fEffectTimelineStart);

		if (m_Preview.fTimeSeconds + 0.0001f < fEffectTimelineStart)
		{
			ImGui::TextDisabled("Waiting for the Effect cue start.");
		}

		if (m_bReconstructedSourceRuntimeNaturalTailActive)
		{
			ImGui::TextDisabled(
				"Natural Stop tail: +%.3f s after animation end.",
				m_fReconstructedSourceRuntimeTailSeconds);
		}

		if (!m_SynchronizedAnimationClips.empty())
		{
			ImGui::TextDisabled(
				"Sample Time is the animation timeline; Start Delay uses Effect local time. Play rate is applied automatically.");
		}

		if (ImGui::SliderFloat("Sample Time", &m_Preview.fTimeSeconds, 0.f, m_Preview.fDurationSeconds, "%.3f s"))
		{
			m_Preview.bPlaying = false;
			m_Preview.bPreviewVisibleRequested = true;
			Reset_ProductCueSnapshot();

			if (m_ValtanCombatObjectIndependentPreview.has_value())
			{
				if (!Sync_ValtanCombatObjectIndependentPreview(true))
				{
					const string Failure = m_Preview.strStatus;

					Release_WorldPreview(true);
					m_Preview.bPreviewVisibleRequested = false;
					m_Preview.strStatus = Failure;
				}
			}
			else if (m_bReconstructedSourceRuntimeActive)
			{
				Seek_ReconstructedSourceRuntimeTimeline(m_Preview.fTimeSeconds);
			}
			else
			{
				Seek_SynchronizedAnimationSequence(m_Preview.fTimeSeconds);

				// 판단 3. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
				if (const shared_ptr<CEffectObject> pObject = m_pWorldPreviewObject.lock())
				{
					if (m_bValtanBossPatternTransformHistoryRequired)
					{
						string TransformError;
						const bool_t bSampled = Seek_ValtanBossPatternTransformHistory(
							pObject,
							Resolve_EffectSampleTime(m_Preview.fTimeSeconds),
							TransformError);

						pObject->Set_Visible(bSampled);

						if (!bSampled)
						{
							m_bValtanBossPatternTransformHistoryActive = false;
							m_Preview.strStatus = "Valtan 420633 sample-time anchor history failed: " + TransformError;
						}
					}
					else
					{
						const EFFECT_DOCUMENT_DESC& SourceAnchorDocument =
							m_WorldPreviewDocument.has_value()
								? *m_WorldPreviewDocument
								: (m_ProductPreview.has_value() && m_SourcePreviewDocument.has_value()
									   ? *m_SourcePreviewDocument
									   : *m_ActiveDocument);
						const f32_t fEffectSampleSeconds = Resolve_EffectSampleTime(m_Preview.fTimeSeconds);
						string HistoryError;
						const bool_t bHistorySampled = Seek_WorldPreviewWithSourceAnchorHistory(
							pObject,
							SourceAnchorDocument,
							fEffectSampleSeconds,
							HistoryError);

						if (bHistorySampled)
						{
							pObject->Set_Visible(Is_ProductCueVisible(m_Preview.fTimeSeconds));
							m_Preview.strStatus = "Sample Time rebuilt moving source-anchor history.";
						}
						else if (
							Has_RequiredSourceFollowAttachments(SourceAnchorDocument) &&
							!m_SynchronizedAnimationClips.empty())
						{
							m_Preview.strStatus =
								"Hand history sample failed; previous preview preserved: " + HistoryError;
						}
						else
						{
							float4x4_t Root{};
							const bool_t bRootResolved = Resolve_PreviewRoot(Root);

							if (bRootResolved)
							{
								pObject->Set_RootWorld(Root);
							}

							pObject->Set_SampleTime(fEffectSampleSeconds);
							pObject->Set_Visible(bRootResolved && Is_ProductCueVisible(m_Preview.fTimeSeconds));
							m_Preview.strStatus = "Sample Time used current-pose fallback: " + HistoryError;
						}
					}
				}

				Set_SynchronizedAnimationPaused(true);
			}
		}
	}

	if (m_ActiveDocument.has_value())
	{
		const string& SelectedEmitter = m_EffectDetail.strSelectedEmitterId.empty()
											? m_EffectDetail.strSelectedElementId
											: m_EffectDetail.strSelectedEmitterId;

		ImGui::SeparatorText("Reference A/B Capture");
		ImGui::TextWrapped(
			"Active Effect: %s | Sample Time: %.3f s | Selected Emitter: %s | Screen Post: %s",
			m_ActiveDocument->strEffectAssetId.c_str(),
			m_Preview.fTimeSeconds,
			SelectedEmitter.empty() ? "(complete effect)" : SelectedEmitter.c_str(),
			m_Preview.bPreviewScreenPostEnabled ? "ON" : "OFF");

		if (ImGui::Button("Copy A/B Metadata"))
		{
			ostringstream Metadata;
			Metadata << "effect=" << m_ActiveDocument->strEffectAssetId << " sample=" << m_Preview.fTimeSeconds
					 << " selected_emitter=" << (SelectedEmitter.empty() ? "complete" : SelectedEmitter)
					 << " screen_post=" << (m_Preview.bPreviewScreenPostEnabled ? "on" : "off")
					 << " class=" << Class_Label(m_AllEffectsView.playerClass)
					 << " pivot=" << PreviewPivot_Label(m_Preview.ePreviewPivotKind);
			ImGui::SetClipboardText(Metadata.str().c_str());
		}

		ImGui::TextDisabled("Keep the same camera transform, FOV, resolution, class, and pivot for both captures.");
	}

	const ImVec2 Mouse = ImGui::GetMousePos();
	const ImVec2 WindowPosition = ImGui::GetWindowPos();

	m_Preview.vMouseViewportPosition = {Mouse.x - WindowPosition.x, Mouse.y - WindowPosition.y};
	ImGui::Text(
		"Mouse Viewport Position: %.0f, %.0f",
		m_Preview.vMouseViewportPosition.x,
		m_Preview.vMouseViewportPosition.y);
	ImGui::Text(
		"Picked World Position: %.3f, %.3f, %.3f",
		m_Preview.vPickedWorldPosition.x,
		m_Preview.vPickedWorldPosition.y,
		m_Preview.vPickedWorldPosition.z);

	if (!m_Preview.strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_Preview.strStatus.c_str());
	}

	if (!m_Preview.strPreviewAnimationStatus.empty())
	{
		ImGui::TextWrapped("%s", m_Preview.strPreviewAnimationStatus.c_str());
	}

	if (!m_pCharacterPreviewPanel->Get_Status().empty())
	{
		ImGui::TextWrapped("%s", m_pCharacterPreviewPanel->Get_Status().c_str());
	}

	Update_Picking();
	ImGui::End();
}

// Model View가 공유 preview의 실제 골격만 나열한다. 선택은 anchor 입력만 바꾸며 재생 시계는 유지한다.
void CEffect_Tool::Render_AnchorBoneSelector(const shared_ptr<Engine::CModel>& model)
{
	const string OwnerModel = CAnimationTargetService::Resolve_AssetName();
	ImGui::Text("Owner model: %s", OwnerModel.empty() ? "(select an Animation model)" : OwnerModel.c_str());
	ImGui::InputTextWithHint(
		"##ElementAnchorBoneFilter",
		"Search bone / socket (hand, weapon...)",
		m_Preview.AnchorBoneFilter.data(),
		m_Preview.AnchorBoneFilter.size());
	ImGui::SameLine();

	if (ImGui::SmallButton("Clear##ElementAnchorBoneFilter"))
	{
		m_Preview.AnchorBoneFilter[0u] = '\0';
	}

	// 닫힌 선택창은 현재 이름만 표시한다. 실제 골격 문자열은 열린 프레임 안에서만 소유한다.
	ImGui::BeginDisabled(!model);

	// 판단 1. ‘Anchor (model bone / socket)’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo(
			"Anchor (model bone / socket)",
			m_Preview.strPreviewAnchorSlotId.empty() ? "Select bone" : m_Preview.strPreviewAnchorSlotId.c_str()))
	{
		const auto bones = model ? model->Get_BoneNames() : vector<string>{};
		size_t visibleCount = 0u;

		for (const string& bone : bones)
		{
			if (!Contains_NoCase(bone, m_Preview.AnchorBoneFilter.data()))
			{
				continue;
			}

			++visibleCount;

			if (ImGui::Selectable(bone.c_str(), bone == m_Preview.strPreviewAnchorSlotId))
			{
				m_Preview.strPreviewAnchorSlotId = bone;
				Copy_Buffer(m_Preview.PreviewAnchorBuffer.data(), m_Preview.PreviewAnchorBuffer.size(), bone);
			}
		}

		if (visibleCount == 0u)
		{
			ImGui::TextDisabled("No matching bones on this model.");
		}

		ImGui::EndCombo();
	}

	ImGui::EndDisabled();

	if (!model)
	{
		ImGui::TextWrapped("Load an Animation model to select its bones. The current attachment remains unchanged.");
	}

	if (const CHARACTER_SPEC* spec = Resolve_CurrentTargetSpec(); model && spec && spec->pWeapons)
	{
		// 장창/단창이 같은 소켓을 쓰면 한 번만 표시한다. 실제 모델에 없는 소켓은 제출하지 않는다.
		unordered_set<string> shownSockets;

		for (uint32_t index = 0u; index < spec->iNumWeapons; ++index)
		{
			const char* socket = spec->pWeapons[index].pSocketBone;

			// 판단 2. shownSockets의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (!socket || !model->Has_Bone(socket) || !shownSockets.insert(socket).second)
			{
				continue;
			}

			const string label = string("Weapon socket: ") + socket;

			if (ImGui::SmallButton(label.c_str()))
			{
				m_Preview.strPreviewAnchorSlotId = socket;
				Copy_Buffer(m_Preview.PreviewAnchorBuffer.data(), m_Preview.PreviewAnchorBuffer.size(), socket);
			}
		}
	}

	if (ImGui::TreeNode("Advanced anchor name"))
	{
		if (ImGui::InputText(
				"Bone / socket name",
				m_Preview.PreviewAnchorBuffer.data(),
				m_Preview.PreviewAnchorBuffer.size()))
		{
			m_Preview.strPreviewAnchorSlotId = m_Preview.PreviewAnchorBuffer.data();
		}

		ImGui::TreePop();
	}

	if (model && !m_Preview.strPreviewAnchorSlotId.empty() &&
		!model->Has_Bone(m_Preview.strPreviewAnchorSlotId.c_str()))
	{
		ImGui::TextWrapped(
			"The selected bone is not present on this model. Choose a bone from its skeleton before attaching.");
	}
}

// 이 보조 편집은 main V1의 접힌 Change Anchor에만 노출한다. 선택 중인 문서/Element가
// 바뀌면 이전 변경 draft를 비우고, 적용 실패는 기존 Element와 Detail draft를 보존한다.
void CEffect_Tool::Render_SelectedElementFollowControls()
{
	const EFFECT_ELEMENT_DESC* Element = Find_SelectedElement();

	if (!Element || !m_ActiveDocument)
	{
		ImGui::TextWrapped("Select one Element in Current Effect before changing its anchor.");
		return;
	}

	const string Key = m_ActiveDocument->strEffectAssetId + "\n" + Element->strElementId;

	if (m_strAnchorDraftElementKey != Key)
	{
		m_strAnchorDraftElementKey = Key;
		m_SelectedElementAnchorDraft = {};
		m_SelectedElementAnchorDraft.bBoneFollow =
			Element->ActionCueAttachment.bEnabled && Element->ActionCueAttachment.bFollow;
	}

	ImGui::TextWrapped("Element: %s [%s]", Element->strDisplayName.c_str(), Element->strElementId.c_str());

	const auto& Attachment = Element->ActionCueAttachment;
	ImGui::TextWrapped("Current: %s", Attachment.bEnabled ? Attachment.strRuntimeBoneName.c_str() : "Effect Root");

	const bool_t CanFollow = Can_EditElementFollowAttachment(*Element);
	ImGui::PushID("SelectedElementAnchor");
	Render_ElementAnchorDraft(m_SelectedElementAnchorDraft, CanFollow);
	ImGui::PopID();

	if (!CanFollow)
	{
		return;
	}

	const bool_t Editable = EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource ||
							EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource;
	string Error;
	const bool_t Valid = Validate_ElementAnchorDraft(m_SelectedElementAnchorDraft, Error);
	const bool_t HasChange = m_SelectedElementAnchorDraft.bBoneFollow || Attachment.bEnabled;

	// 판단 1. Apply는 문서 vector를 교체하므로 이후 UI에 필요한 값은 commit 전에 복사한다.
	const bool_t WorldSpaceParticles =
		Element->eKind == EFFECT_ELEMENT_KIND::PARTICLE && !Element->Detail.Particle.bLocalSpace;

	ImGui::BeginDisabled(!Editable || Has_UnappliedDetailDraft() || m_bOccurrenceTuningDirty || !Valid || !HasChange);

	if (ImGui::Button("Apply Anchor"))
	{
		if (m_SelectedElementAnchorDraft.bBoneFollow)
		{
			Try_SetSelectedElementFollowAnchor(m_SelectedElementAnchorDraft);
		}
		else
		{
			Try_ClearSelectedElementFollowAnchor();
		}
	}

	ImGui::EndDisabled();

	if (WorldSpaceParticles)
	{
		ImGui::TextWrapped(
			"Local Space is OFF: emitted particles keep their birth transform. Change it in Detail if existing particles should follow too.");
	}

	if (Has_UnappliedDetailDraft())
	{
		ImGui::TextWrapped("Apply or Revert pending Detail edits before changing the anchor.");
	}

	if (!m_Preview.strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_Preview.strStatus.c_str());
	}
}

// 생성과 기존 Element 변경은 서로 다른 Draft를 넘긴다. preview pivot이나 occurrence
// 선택값은 읽지 않으며, 실제 골격 목록에서 사용자가 고른 순간에만 모델 세대를 고정한다.
// 호출 위치 · CEffect_Tool::Render_SelectedElementFollowControls
void CEffect_Tool::Render_ElementAnchorDraft(ELEMENT_ANCHOR_DRAFT& Draft, const bool_t bCanFollow)
{
	if (!bCanFollow)
	{
		ImGui::TextWrapped(
			"Source attachment is preserved for this source/carrier Element. Generic Elements can use Effect Root or Bone Follow.");
		return;
	}

	// 판단 1. ‘Effect Root (default)’에 선택 입력이 들어온 프레임에만 Draft.bBoneFollow에 false 값을 저장한다.
	if (ImGui::RadioButton("Effect Root (default)", !Draft.bBoneFollow))
	{
		Draft.bBoneFollow = false;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("Bone Follow", Draft.bBoneFollow))
	{
		Draft.bBoneFollow = true;
	}

	if (!Draft.bBoneFollow)
	{
		ImGui::TextDisabled("Moves with the Effect's timeline placement.");
		return;
	}

	const auto Model = CAnimationTargetService::Resolve_Model();
	const string Owner = CAnimationTargetService::Resolve_AssetName();
	ImGui::TextWrapped("Owner model: %s", Owner.empty() ? "(select an Animation model)" : Owner.c_str());
	ImGui::InputTextWithHint(
		"##BoneFilter",
		"Search actual bone / socket",
		Draft.BoneFilter.data(),
		Draft.BoneFilter.size());
	// 모델 교체·bone 선택의 기존 검증은 유지하고, 메뉴가 열릴 때에만 목록을 준비한다.
	ImGui::BeginDisabled(!Model);

	if (ImGui::BeginCombo("Bone / socket", Draft.strBoneName.empty() ? "Select bone" : Draft.strBoneName.c_str()))
	{
		const auto Bones = Model ? Model->Get_BoneNames() : vector<string>{};
		size_t Visible = 0u;

		for (const auto& Bone : Bones)
		{
			if (!Contains_NoCase(Bone, Draft.BoneFilter.data()))
			{
				continue;
			}

			++Visible;

			if (ImGui::Selectable(Bone.c_str(), Bone == Draft.strBoneName))
			{
				Draft.strBoneName = Bone;
				Draft.strOwnerAssetName = Owner;
				Draft.pOwnerModel = Model;
				Draft.iTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();
			}
		}

		if (Visible == 0u)
		{
			ImGui::TextDisabled("No matching bones on this model.");
		}

		ImGui::EndCombo();
	}

	ImGui::EndDisabled();
	string Error;

	if (!Validate_ElementAnchorDraft(Draft, Error))
	{
		ImGui::TextWrapped("%s", Error.c_str());
	}
	else
	{
		ImGui::TextDisabled("Follow ON. Save Changes preserves this Element's bone attachment.");
	}
}

// 화면의 “Play All” 항목의 입력 분기에서 Try_PlayActiveUnifiedEffect를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ActiveAuthoredEffectTree()
{
	ImGui::SeparatorText("Current Effect");

	if (!m_ActiveDocument.has_value() || (EFFECT_DOCUMENT_SOURCE::AUTHORED != m_eActiveDocumentSource &&
										  EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT != m_eActiveDocumentSource))
	{
		if (m_ActiveDocument.has_value() &&
			(EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource ||
			 EFFECT_DOCUMENT_SOURCE::RUNTIME_ASSEMBLY == m_eActiveDocumentSource ||
			 EFFECT_DOCUMENT_SOURCE::RUNTIME_COMPONENT == m_eActiveDocumentSource ||
			 EFFECT_DOCUMENT_SOURCE::MIGRATION_REFERENCE == m_eActiveDocumentSource))
		{
			ImGui::TextWrapped(
				"Advanced read-only document: %s. It is not Current Effect and cannot overwrite a saved Effect.",
				m_ActiveDocument->strEffectAssetId.c_str());
		}
		else if (m_SourceElementPresetSelection.has_value())
		{
			ImGui::TextWrapped(
				"A Source Element seed is loaded. Create or open Current Effect, then use Create Element and Save Changes.");
		}
		else
		{
			ImGui::TextDisabled(
				"No saved Effect is open. Use Data Files > Load Saved Effect for Editing, or load a Source Element from All Effects.");
		}

		return;
	}

	const string CurrentDisplayName = FriendlyDocumentLabel(
		*m_ActiveDocument,
		"Current Effect",
		&m_ValtanPatternTree,
		&m_ValtanFullRestoreSourceClips);

	ImGui::TextWrapped("Editing and saving: %s", CurrentDisplayName.c_str());

	if (Has_ClassMovieContext())
	{
		Render_ClassMovieControls(false);
	}

	Render_ProjectileDestinationControls();

	if (m_Sequencer.pSequencer && !Has_ClassMovieContext() &&
		Is_SceneAnchoredEffectAssetId(m_ActiveDocument->strEffectAssetId))
	{
		m_Sequencer.pSequencer->Render_PreviewPlacementControls();
	}

	ImGui::TextDisabled(
		(m_bDocumentDirty || Has_UnappliedDetailDraft())
			? "Status: unsaved or unapplied changes. Element row edits; Solo only changes preview."
			: "Status: saved document. Element row edits; Solo only changes preview.");

	/* Marks are keyed by stable Element ID, so drop any that a document
	   reload, rollback or delete removed instead of carrying a stale count. */
	if (m_bMarkedElementIdsNeedPrune)
	{
		Prune_MissingElementMarks(*m_ActiveDocument, m_MarkedElementIds);
		m_bMarkedElementIdsNeedPrune = false;
	}

	if (!Has_ClassMovieContext())
	{
		ImGui::BeginDisabled(!m_bActiveDocumentDrawable);

		// 판단 1. ‘Play All’에 선택 입력이 들어온 프레임에만 Try_PlayActiveUnifiedEffect을 호출한다.
		if (ImGui::SmallButton("Play All##active-authored"))
		{
			(void)Try_PlayActiveUnifiedEffect();
		}

		ImGui::EndDisabled();

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (!m_bActiveDocumentDrawable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("%s", m_strActiveDocumentDrawableError.c_str());
		}

		ImGui::SameLine();
		Render_DocumentHistoryControls();
		ImGui::SameLine();
	}

	ImGui::BeginDisabled(!m_bActiveDocumentDrawable || !m_Sequencer.pSequencer || m_MarkedElementIds.empty());

	if (ImGui::SmallButton("Play Group"))
	{
		(void)Try_PlayMarkedElementGroup();
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("Shift-click Element rows, then play the marked selection together in a loop.");
	}

	ImGui::SameLine();
	ImGui::TextDisabled("%zu Elements", m_ActiveDocument->Elements.size());

	if (!m_bActiveDocumentDrawable)
	{
		ImGui::TextWrapped("Play All unavailable: %s", m_strActiveDocumentDrawableError.c_str());
	}
	else if (!m_Preview.strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_Preview.strStatus.c_str());
	}

	float leadingDelay = 0.f;
	string delayError;
	const bool canTrimMapDelay = Resolve_CinematicLeadingDelay(*m_ActiveDocument, leadingDelay, delayError);

	if (canTrimMapDelay)
	{
		ImGui::TextDisabled("Effect leading delay: %.3f s (before the first Element).", leadingDelay);
	}

	ImGui::BeginDisabled(!canTrimMapDelay || leadingDelay <= 0.f || Has_UnappliedDetailDraft());

	if (ImGui::SmallButton("Remove Leading Delay"))
	{
		(void)Try_RemoveCinematicLeadingDelay();
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"%s",
			!canTrimMapDelay ? delayError.c_str()
			: Has_UnappliedDetailDraft()
				? "Apply the open Detail edits first; they are preserved."
				: "Move the complete map Effect to time zero, preserving relative emission and source motion/material curves. Save Changes persists this edit.");
	}

	const bool_t bCanDeleteSelected =
		!Has_UnappliedDetailDraft() &&
		(!m_MarkedElementIds.empty() || (EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection &&
										 !m_EffectDetail.strSelectedElementId.empty()));
	const string DeleteLabel = m_MarkedElementIds.empty()
								   ? string("Delete Selected")
								   : "Delete " + std::to_string(m_MarkedElementIds.size()) + " Marked";

	ImGui::BeginDisabled(!bCanDeleteSelected);

	if (ImGui::SmallButton(DeleteLabel.c_str()))
	{
		Try_DeleteSelectedElement();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	const EFFECT_ELEMENT_DESC* pSelectedForDuplicate = Find_SelectedElement();
	bool_t bCanDuplicateSelected = !Has_UnappliedDetailDraft();

	if (bCanDuplicateSelected && m_MarkedElementIds.empty())
	{
		bCanDuplicateSelected = EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection &&
								nullptr != pSelectedForDuplicate &&
								AuthoringFamily_CanCreate(Resolve_AuthoringFamily(*pSelectedForDuplicate));
	}
	else if (bCanDuplicateSelected)
	{
		for (const auto& Element : m_ActiveDocument->Elements)
		{
			if (m_MarkedElementIds.contains(Element.strElementId) &&
				!AuthoringFamily_CanCreate(Resolve_AuthoringFamily(Element)))
			{
				bCanDuplicateSelected = false;
				break;
			}
		}
	}

	const string DuplicateLabel = m_MarkedElementIds.empty()
									  ? string("Duplicate Selected")
									  : "Duplicate " + std::to_string(m_MarkedElementIds.size()) + " Marked";

	ImGui::BeginDisabled(!bCanDuplicateSelected);

	if (ImGui::SmallButton(DuplicateLabel.c_str()))
	{
		Try_DuplicateSelectedElement();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(Has_UnappliedDetailDraft() || m_MarkedElementIds.empty());

	if (ImGui::SmallButton("Create Group from Marked"))
	{
		(void)Try_CreateMarkedElementGroup();
	}

	ImGui::EndDisabled();

	const auto SelectedForOrder = ranges::find(
		m_ActiveDocument->Elements,
		m_EffectDetail.strSelectedElementId,
		&EFFECT_ELEMENT_DESC::strElementId);
	bool_t bCanMoveSelectedUp = false;
	bool_t bCanMoveSelectedDown = false;

	if (m_MarkedElementIds.empty() && !Has_UnappliedDetailDraft() &&
		SelectedForOrder != m_ActiveDocument->Elements.end())
	{
		const EFFECT_AUTHORING_FAMILY eSelectedFamily = Resolve_AuthoringFamily(*SelectedForOrder);

		bCanMoveSelectedUp = ranges::find(
								 m_ActiveDocument->Elements.begin(),
								 SelectedForOrder,
								 eSelectedFamily,
								 Resolve_AuthoringFamily) != SelectedForOrder;
		bCanMoveSelectedDown = ranges::find(
								   std::next(SelectedForOrder),
								   m_ActiveDocument->Elements.end(),
								   eSelectedFamily,
								   Resolve_AuthoringFamily) != m_ActiveDocument->Elements.end();
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!bCanMoveSelectedUp);

	if (ImGui::SmallButton("Up"))
	{
		Try_MoveSelectedElement(-1);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!bCanMoveSelectedDown);

	if (ImGui::SmallButton("Down"))
	{
		Try_MoveSelectedElement(1);
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Move the selected stable Element within its displayed Family order. Apply or Revert Detail first; marked multi-selection is not reordered implicitly.");
	}

	if (!m_MarkedElementIds.empty())
	{
		ImGui::SameLine();

		if (ImGui::SmallButton("Clear Marks"))
		{
			m_MarkedElementIds.clear();
		}
	}

	Render_AuthoringCommands();
	ImGui::TextDisabled(
		"Ctrl or Shift click Element rows to mark several. Play Group loops the marked selection immediately; Delete and Duplicate use the same marks.");
	ImGui::SameLine();

	const EFFECT_ELEMENT_DESC* pSelectedForSeed = Find_SelectedElement();
	const bool_t bCanSeedSelected = EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection &&
									nullptr != pSelectedForSeed && !Has_UnappliedDetailDraft() &&
									AuthoringFamily_CanCreate(Resolve_AuthoringFamily(*pSelectedForSeed));

	ImGui::BeginDisabled(!bCanSeedSelected);

	if (ImGui::SmallButton("Use Selected as New Layer Seed"))
	{
		Try_UseSelectedElementAsAuthoringPreset();
	}

	ImGui::EndDisabled();
	ImGui::TextDisabled(
		"Effect Detail edits one selected Element at a time; all Families and Elements below remain in this one saved Effect.");

	const string CurrentRootLabel =
		CurrentDisplayName + (m_bDocumentDirty ? " [UNSAVED]" : "") + "##" + m_ActiveDocument->strEffectAssetId;

	if (!ImGui::TreeNodeEx(CurrentRootLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow))
	{
		return;
	}

	Render_OwnerControlEditor();

	const bool hasElements = !m_ActiveDocument->Elements.empty();

	if (hasElements)
	{
		int View = m_bCurrentEffectGroupByAnchor ? 0 : 1;
		ImGui::SetNextItemWidth(180.f);

		if (ImGui::Combo("View", &View, "Anchor\0Element type\0"))
		{
			m_bCurrentEffectGroupByAnchor = View == 0;
		}
	}

	if (hasElements && m_bCurrentEffectGroupByAnchor)
	{
		Render_CurrentEffectAttachmentGroups();
	}
	else
	{
		// Build the visible family rows once after all document-edit commands above.
		// The view is frame-local, so reload/delete/reorder cannot leave a stale cache.
		array<vector<const EFFECT_ELEMENT_DESC*>, static_cast<size_t>(EFFECT_AUTHORING_FAMILY::END)> ElementFamilies;
		array<size_t, static_cast<size_t>(EFFECT_AUTHORING_FAMILY::END)> PlayLockedCounts{};

		for (const EFFECT_ELEMENT_DESC& Element : m_ActiveDocument->Elements)
		{
			const size_t iFamily = static_cast<size_t>(Resolve_AuthoringFamily(Element));

			// 판단 3. iFamily를 ElementFamilies의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (iFamily >= ElementFamilies.size())
			{
				continue;
			}

			ElementFamilies[iFamily].push_back(&Element);

			if (!Is_ElementPreviewAdmitted(Element))
			{
				++PlayLockedCounts[iFamily];
			}
		}

		for (int32_t iFamily = 0; iFamily < static_cast<int32_t>(EFFECT_AUTHORING_FAMILY::END); ++iFamily)
		{
			const EFFECT_AUTHORING_FAMILY eFamily = static_cast<EFFECT_AUTHORING_FAMILY>(iFamily);
			const auto& FamilyElements = ElementFamilies[static_cast<size_t>(iFamily)];
			const size_t iCount = FamilyElements.size();

			if (0u == iCount)
			{
				continue;
			}

			const size_t iPlayLockedCount = PlayLockedCounts[static_cast<size_t>(iFamily)];
			const bool_t bFamilyPreviewAdmitted = iPlayLockedCount < iCount;
			ImGui::PushID(iFamily);

			const string FamilyLabel =
				string(AuthoringFamily_Label(eFamily)) + " (" + std::to_string(iCount) +
				(iPlayLockedCount > 0u ? ", play-locked " + std::to_string(iPlayLockedCount) : string()) + ")";
			const bool_t bFamilyOpen = ImGui::TreeNodeEx(FamilyLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow);
			ImGui::SameLine();
			ImGui::BeginDisabled(!m_bActiveDocumentDrawable || !bFamilyPreviewAdmitted);

			if (ImGui::SmallButton("Play Family"))
			{
				Try_PlayUnifiedAuthoringFamily(m_ActiveDocument->strEffectAssetId, eFamily);
			}

			ImGui::EndDisabled();

			if (!bFamilyPreviewAdmitted && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
			{
				ImGui::SetTooltip(
					"Every Element in this Family is hidden or hard-locked by material/runtime admission. APPROXIMATE Elements remain playable for authoring only; editing and Save remain available.");
			}

			if (bFamilyOpen)
			{
				ImGuiListClipper Clipper;
				Clipper.Begin(static_cast<int>(FamilyElements.size()), ImGui::GetTextLineHeightWithSpacing());

				while (Clipper.Step())
				{
					for (int iRow = Clipper.DisplayStart; iRow < Clipper.DisplayEnd; ++iRow)
					{
						const EFFECT_ELEMENT_DESC& Element = *FamilyElements[static_cast<size_t>(iRow)];
						const size_t iOrdinal = static_cast<size_t>(iRow) + 1u;

						Render_ActiveAuthoredElementRow(Element, iOrdinal);
					}
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		}
	}

	if (!m_ActiveDocument->ModelCues.empty())
	{
		const bool_t bModelOpen = ImGui::TreeNodeEx(
			("Model / Summon (" + std::to_string(m_ActiveDocument->ModelCues.size()) + ")").c_str(),
			ImGuiTreeNodeFlags_OpenOnArrow);

		ImGui::SameLine();
		ImGui::BeginDisabled(!m_bActiveDocumentDrawable);

		if (ImGui::SmallButton("Play Family##active-model-cues"))
		{
			Try_PlayUnifiedModelCues(m_ActiveDocument->strEffectAssetId);
		}

		ImGui::EndDisabled();

		if (bModelOpen)
		{
			for (size_t iCue = 0u; iCue < m_ActiveDocument->ModelCues.size(); ++iCue)
			{
				const EFFECT_MODEL_CUE_DESC& Cue = m_ActiveDocument->ModelCues[iCue];
				ImGui::PushID(Cue.strCueId.c_str());

				const bool_t bSelected = EFFECT_DETAIL_SELECTION::MODEL_CUE == m_EffectDetail.eSelection &&
										 m_EffectDetail.strSelectedModelCueId == Cue.strCueId;
				const float fRowWidth = (std::max)(1.f, ImGui::GetContentRegionAvail().x - 54.f);
				const string RowLabel = FriendlyModelCueLabel(iCue + 1u, Cue);

				if (ImGui::Selectable(RowLabel.c_str(), bSelected, 0, ImVec2(fRowWidth, 0.f)))
				{
					Try_SelectModelCue(m_ActiveDocument->strEffectAssetId, Cue.strCueId);
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s\n%s", Cue.strModelAssetId.c_str(), Cue.strClipName.c_str());
				}

				ImGui::SameLine();

				if (ImGui::SmallButton("Solo"))
				{
					Try_SoloModelCue(m_ActiveDocument->strEffectAssetId, Cue.strCueId);
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}
	}

	ImGui::TreePop();
}

// 호출 위치 · CEffect_Tool::Render_ActiveAuthoredEffectTree
// 화면의 “Solo” 항목의 입력 분기에서 Try_SoloElement를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ActiveAuthoredElementRow(const EFFECT_ELEMENT_DESC& Element, const size_t iOrdinal)
{
	const auto eFamily = Resolve_AuthoringFamily(Element);
	ImGui::PushID(Element.strElementId.c_str());

	const bool_t bSelected = EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection &&
							 m_EffectDetail.strSelectedElementId == Element.strElementId;
	const float fRowWidth = (std::max)(1.f, ImGui::GetContentRegionAvail().x - 54.f);
	const bool_t bMarked = m_MarkedElementIds.contains(Element.strElementId);

	/* The row is where Elements get judged for deletion, so it has
					   to say when what is on screen is the source playing rather
					   than anything the authored values could change. */
	const string RowLabel = string(bMarked ? "[x] " : "") + (Element.SourceRecipe.bEnabled ? "(src) " : "") +
							FriendlyAuthoringElementLabel(eFamily, iOrdinal, Element);

	if (ImGui::Selectable(RowLabel.c_str(), bSelected || bMarked, 0, ImVec2(fRowWidth, 0.f)))
	{
		const ImGuiIO& Io = ImGui::GetIO();

		if (Io.KeyCtrl || Io.KeyShift)
		{
			/* Marking keeps the current Detail draft. The first modifier
                               click includes an already selected row in the group. */
			if (m_MarkedElementIds.empty() && EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection &&
				!m_EffectDetail.strSelectedElementId.empty() &&
				m_EffectDetail.strSelectedElementId != Element.strElementId)
			{
				m_MarkedElementIds.insert(m_EffectDetail.strSelectedElementId);
			}

			// 판단 1. m_MarkedElementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 m_MarkedElementIds.erase을 호출한다.
			if (!m_MarkedElementIds.insert(Element.strElementId).second)
			{
				m_MarkedElementIds.erase(Element.strElementId);
			}
		}
		else
		{
			if (Try_SelectElement(m_ActiveDocument->strEffectAssetId, Element.strElementId))
			{
				m_MarkedElementIds.clear();
			}
		}
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Stable Element: %s\n%s",
			Element.strElementId.c_str(),
			ElementPreviewAdmissionReason(Element));
	}

	ImGui::SameLine();

	const bool_t bElementPreviewAdmitted = Is_ElementPreviewAdmitted(Element);
	ImGui::BeginDisabled(!bElementPreviewAdmitted);

	// 판단 3. ‘Solo’에 선택 입력이 들어온 프레임에만 Try_SoloElement을 호출한다.
	if (ImGui::SmallButton("Solo"))
	{
		Try_SoloElement(m_ActiveDocument->strEffectAssetId, Element.strElementId);
	}

	ImGui::EndDisabled();

	if (!bElementPreviewAdmitted && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("%s", ElementPreviewAdmissionReason(Element));
	}

	ImGui::PopID();
}

// 화면의 “Add” 항목의 입력 분기에서 for를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_OwnerControlEditor()
{
	// 판단 1. m_ActiveDocument의 멤버 OwnerControls에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_ActiveDocument)
	{
		return;
	}

	const bool open = ImGui::TreeNodeEx("Owner Controls", ImGuiTreeNodeFlags_DefaultOpen);
	ImGui::SameLine();

	const bool locked = Has_UnappliedDetailDraft() || m_bOccurrenceTuningDirty;
	ImGui::BeginDisabled(locked);

	// 판단 2. ‘Add’에 선택 입력이 들어온 프레임에만 staged.OwnerControls에 결과를 추가한다.
	if (ImGui::SmallButton("Add##owner-control") && m_ActiveDocument->OwnerControls.size() < 64u)
	{
		EFFECT_DOCUMENT_DESC staged = *m_ActiveDocument;
		EFFECT_OWNER_CONTROL_DESC cue;

		for (uint32_t ordinal = 1u;; ++ordinal)
		{
			cue.strControlId = "owner.control." + std::to_string(ordinal);

			if ((ranges::find(staged.OwnerControls, cue.strControlId, &EFFECT_OWNER_CONTROL_DESC::strControlId) ==
				 staged.OwnerControls.end()))
			{
				break;
			}
		}

		cue.strKind = "MATERIAL_VECTOR";
		cue.strParameter = "transcolor";
		cue.Keys = {{0.f, {1.f, 1.f, 1.f, 1.f}}, {1.f, {1.f, 1.f, 1.f, 1.f}}};

		const string id = cue.strControlId;
		staged.OwnerControls.push_back(std::move(cue));

		if (Try_CommitDocument(std::move(staged)))
		{
			m_EffectDetail.strSelectedOwnerControlId = id;
		}
	}

	ImGui::EndDisabled();

	if (!open)
	{
		return;
	}

	ImGui::TextDisabled("Owner material, light and visibility curves share this Effect's Save and preview clock.");

	for (const auto& cue : m_ActiveDocument->OwnerControls)
	{
		const string label = cue.strControlId + " | " + cue.strKind;

		if (ImGui::Selectable(label.c_str(), m_EffectDetail.strSelectedOwnerControlId == cue.strControlId))
		{
			m_EffectDetail.strSelectedOwnerControlId = cue.strControlId;
		}
	}

	const auto selected = ranges::find(
		m_ActiveDocument->OwnerControls,
		m_EffectDetail.strSelectedOwnerControlId,
		&EFFECT_OWNER_CONTROL_DESC::strControlId);

	if (selected != m_ActiveDocument->OwnerControls.end())
	{
		EFFECT_OWNER_CONTROL_DESC edited = *selected;
		bool changed = false, deleted = false;

		if (!edited.SourceValues.empty() && ImGui::TreeNode("Original source values"))
		{
			for (size_t i = 0u; i < edited.SourceValues.size(); ++i)
			{
				ImGui::Text("[%zu] %.6g", i, edited.SourceValues[i]);
			}

			ImGui::TreePop();
		}

		ImGui::PushID(edited.strControlId.c_str());
		ImGui::BeginDisabled(locked);

		if (ImGui::SmallButton("Delete Control"))
		{
			deleted = true;
		}

		const char* kinds[] = {
			"MATERIAL_VECTOR",
			"DIRECTIONAL_BRIGHTNESS",
			"DIRECTIONAL_COLOR",
			"IDENTITY_VISIBILITY",
			"PAWN_VISIBILITY"};

		if (ImGui::BeginCombo("Kind", edited.strKind.c_str()))
		{
			for (const char* kind : kinds)
			{
				if (ImGui::Selectable(kind, edited.strKind == kind))
				{
					edited.strKind = kind;
					edited.strParameter = edited.strKind == "MATERIAL_VECTOR"       ? "transcolor"
										  : edited.strKind == "IDENTITY_VISIBILITY" ? "identity"
										  : edited.strKind == "PAWN_VISIBILITY"     ? "visibility"
																					: "";
					edited.iSourceTargetType = edited.strKind == "IDENTITY_VISIBILITY" ? 12u
											   : edited.strKind == "PAWN_VISIBILITY"   ? 0u
																					   : 4u;

					for (auto& key : edited.Keys)
					{
						key.Value = {1.f, 1.f, 1.f, 1.f};
					}

					changed = true;
				}
			}

			ImGui::EndCombo();
		}

		if (edited.strKind == "MATERIAL_VECTOR")
		{
			if (ImGui::BeginCombo("Parameter", edited.strParameter.c_str()))
			{
				for (const char* parameter : {"transcolor", "buffcolor"})
				{
					if (ImGui::Selectable(parameter, edited.strParameter == parameter))
					{
						edited.strParameter = parameter;
						changed = true;
					}
				}

				ImGui::EndCombo();
			}
		}

		if (edited.strKind == "IDENTITY_VISIBILITY")
		{
			ImGui::TextDisabled("Target: Identity parts");
		}
		else if (edited.strKind == "PAWN_VISIBILITY")
		{
			int recipient = edited.iSourceTargetType == 9u ? 1 : 0;

			if (ImGui::Combo("Target", &recipient, "Whole pawn\0Weapon\0"))
			{
				edited.iSourceTargetType = recipient ? 9u : 0u;
				changed = true;
			}
		}
		else
		{
			int recipient = static_cast<int>(edited.iSourceTargetType);

			if (ImGui::Combo("Target", &recipient, "Armor\0Weapon\0Armor and Weapon\0Default Mesh\0All\0"))
			{
				edited.iSourceTargetType = static_cast<uint32_t>(recipient);
				changed = true;
			}
		}

		changed |= ImGui::Checkbox("Local player only", &edited.bOnlyLocalPlayer);
		changed |= ImGui::DragFloat(
			"Start (seconds)",
			&edited.fStartSeconds,
			.01f,
			0.f,
			600.f,
			"%.3f",
			ImGuiSliderFlags_AlwaysClamp);
		ImGui::TextDisabled("Key times are relative to the control start. The first key stays at zero.");
		size_t deleteKey = edited.Keys.size();

		for (size_t i = 0u; i < edited.Keys.size(); ++i)
		{
			auto& key = edited.Keys[i];
			ImGui::PushID(static_cast<int>(i));
			ImGui::BeginDisabled(i == 0u);

			const float minimum = i ? edited.Keys[i - 1u].fSeconds + .001f : 0.f;
			const float maximum = i + 1u < edited.Keys.size() ? edited.Keys[i + 1u].fSeconds - .001f : 600.f;
			changed |=
				ImGui::DragFloat("Time", &key.fSeconds, .01f, minimum, maximum, "%.3f", ImGuiSliderFlags_AlwaysClamp);
			ImGui::EndDisabled();

			if (edited.strKind == "DIRECTIONAL_BRIGHTNESS")
			{
				changed |=
					ImGui::DragFloat("Multiplier", &key.Value.x, .01f, 0.f, 16.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
			}
			else if (edited.strKind == "IDENTITY_VISIBILITY" || edited.strKind == "PAWN_VISIBILITY")
			{
				bool visible = key.Value.x > .5f;

				if (ImGui::Checkbox("Visible", &visible))
				{
					key.Value.x = visible ? 1.f : 0.f;
					changed = true;
				}
			}
			else
			{
				changed |= ImGui::DragFloat4(
					"Value",
					&key.Value.x,
					.01f,
					-65536.f,
					65536.f,
					"%.3f",
					ImGuiSliderFlags_AlwaysClamp);
			}

			ImGui::BeginDisabled(i == 0u || edited.Keys.size() <= 2u);

			if (ImGui::SmallButton("Delete Key"))
			{
				deleteKey = i;
			}

			ImGui::EndDisabled();
			ImGui::PopID();
		}

		if (deleteKey < edited.Keys.size())
		{
			edited.Keys.erase(edited.Keys.begin() + deleteKey);
			changed = true;
		}

		ImGui::BeginDisabled(
			edited.Keys.size() >= 128u || edited.Keys.empty() || edited.Keys.back().fSeconds >= 599.999f);

		if (ImGui::SmallButton("Add Key"))
		{
			auto key = edited.Keys.back();
			key.fSeconds = (std::min)(600.f, key.fSeconds + .25f);
			edited.Keys.push_back(key);
			changed = true;
		}

		ImGui::EndDisabled();

		if (changed || deleted)
		{
			EFFECT_DOCUMENT_DESC staged = *m_ActiveDocument;
			const auto target =
				ranges::find(staged.OwnerControls, edited.strControlId, &EFFECT_OWNER_CONTROL_DESC::strControlId);

			if (deleted)
			{
				staged.OwnerControls.erase(target);
			}
			else
			{
				*target = std::move(edited);
			}

			if (Try_CommitDocument(std::move(staged)) && deleted)
			{
				m_EffectDetail.strSelectedOwnerControlId.clear();
			}
		}

		ImGui::EndDisabled();
		ImGui::PopID();
	}

	ImGui::TreePop();
}

// 활성 문서가 있으면 구성 내용을 편집 도구에 표시한다. 문서가 없으면 빈 상태를 표시한다.
void CEffect_Tool::Render_LoadedEffectContents()
{
	if (!m_ActiveDocument.has_value())
	{
		ImGui::TextDisabled("No Effect Document is loaded.");
		return;
	}

	ImGui::SeparatorText("Loaded Effect Contents");
	ImGui::TextWrapped("%s", m_ActiveDocument->strEffectAssetId.c_str());

	// 판단 1. ‘Play Complete Effect’에 선택 입력이 들어온 프레임에만 Start_WorldPreviewFromBeginning을 호출한다.
	if (ImGui::Button("Play Complete Effect") && Try_SetPreviewFilter(EFFECT_PREVIEW_FILTER::COMPLETE))
	{
		Start_WorldPreviewFromBeginning();
	}

	ImGui::SameLine();

	if (ImGui::Button("Hide Preview"))
	{
		Hide_WorldPreview();
	}

	ImGui::TextDisabled("Element row = edit | Solo = one Element | Play Group = one complete hit");

	if (!Render_ManualElementGroups(*m_ActiveDocument, m_ActiveDocument->strEffectAssetId, true))
	{
		ImGui::TextDisabled("This Document has no manual Hit groups; use All Effects for read-only references.");
	}
}

// 호출 위치 · CEffect_Tool::Render_LoadedEffectContents
// 화면의 “Play Group” 항목의 입력 분기에서 Try_SoloElementGroup를 호출해 편집 명령을 적용한다.
bool_t CEffect_Tool::Render_ManualElementGroups(
	const EFFECT_DOCUMENT_DESC& Document, const string& strEffectAssetId, const bool_t bDefaultOpen)
{
	map<string, vector<const EFFECT_ELEMENT_DESC*>> Groups;

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (Is_ManualElementGroupMember(Element))
		{
			Groups[Element.strGroupId].push_back(&Element);
		}
	}

	// 판단 1. Groups에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (Groups.empty())
	{
		return false;
	}

	ImGui::PushID((strEffectAssetId + ".manual-groups").c_str());

	const string RootLabel = "Element Groups (" + std::to_string(Groups.size()) + ")";
	const ImGuiTreeNodeFlags RootFlags =
		ImGuiTreeNodeFlags_OpenOnArrow | (bDefaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);

	if (ImGui::TreeNodeEx(RootLabel.c_str(), RootFlags))
	{
		for (const auto& [strGroupId, Elements] : Groups)
		{
			ImGui::PushID(strGroupId.c_str());

			const bool_t bGroupSelected = strGroupId == m_EffectDetail.strSelectedElementGroupId;
			const string GroupLabel = ManualGroup_Label(strGroupId) + " (" + std::to_string(Elements.size()) + ")";
			const ImGuiTreeNodeFlags GroupFlags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen |
												  (bGroupSelected ? ImGuiTreeNodeFlags_Selected : 0);
			const bool_t bGroupOpen = ImGui::TreeNodeEx(GroupLabel.c_str(), GroupFlags);

			// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 m_EffectDetail.strSelectedElementGroupId에 strGroupId
			// 값을 저장한다.
			if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
			{
				m_EffectDetail.strSelectedElementGroupId = strGroupId;
			}

			ImGui::SameLine();

			// 판단 3. ‘Play Group’에 선택 입력이 들어온 프레임에만 Try_SoloElementGroup을 호출한다.
			if (ImGui::SmallButton("Play Group"))
			{
				Try_SoloElementGroup(strEffectAssetId, strGroupId);
			}

			if (bGroupOpen)
			{
				for (const EFFECT_ELEMENT_DESC* pElement : Elements)
				{
					const bool_t bElementSelected = m_ActiveDocument.has_value() &&
													m_ActiveDocument->strEffectAssetId == strEffectAssetId &&
													EFFECT_DETAIL_SELECTION::ELEMENT == m_EffectDetail.eSelection &&
													pElement->strElementId == m_EffectDetail.strSelectedElementId;
					const string ElementLabel = ManualElement_Label(*pElement);
					const float fElementWidth = (std::max)(1.f, ImGui::GetContentRegionAvail().x - 58.f);

					if (ImGui::Selectable(ElementLabel.c_str(), bElementSelected, 0, ImVec2(fElementWidth, 0.f)))
					{
						Try_SelectElement(strEffectAssetId, pElement->strElementId);
					}

					// 판단 4. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip(
							"%s\nClick to edit this Element. Use Solo Group to preview the combined hit.",
							pElement->strElementId.c_str());
					}

					ImGui::SameLine();

					if (ImGui::SmallButton(("Solo##" + pElement->strElementId).c_str()))
					{
						Try_SoloElement(strEffectAssetId, pElement->strElementId);
					}
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		}

		ImGui::TreePop();
	}

	ImGui::PopID();

	return true;
}

void CEffect_Tool::Render_ResourceSlotCard(
	const EFFECT_ELEMENT_DESC* pElement,
	string& strResetSlot,
	bool_t bMeshAuthoringDraft,
	const EFFECT_RESOURCE_BINDING_DESC* pBinding,
	const string& strSlotId,
	const string& strLabel,
	const EFFECT_RESOURCE_FILE_KIND eFileKind,
	const bool_t bModified)
{
	ImGui::PushID(strSlotId.c_str());
	ImGui::BeginGroup();
	bool_t bClicked = false;

	// 판단 1. pBinding의 참조를 얻은 경우에만 멤버 strAssetId에 접근한다.
	if (nullptr != pBinding)
	{
		const CEffectThumbnailCache::RESULT Thumbnail = m_pThumbnailCache->Request(pBinding->strAssetId, eFileKind);

		if (nullptr != Thumbnail.pTextureView)
		{
			ImGui::Image(Thumbnail.pTextureView, ImVec2(64.f, 58.f));
			bClicked = ImGui::IsItemClicked();
		}
		else
		{
			bClicked =
				ImGui::Button(EFFECT_RESOURCE_FILE_KIND::MODEL == eFileKind ? "Mesh" : "DDS", ImVec2(64.f, 58.f));

			// 판단 1-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered() && nullptr != Thumbnail.pError)
			{
				ImGui::SetTooltip("%s", Thumbnail.pError->c_str());
			}
		}
	}
	else
	{
		bClicked = ImGui::Button("Empty", ImVec2(64.f, 58.f));
	}

	if (m_ResourceBrowser.strSelectedResourceSlotId == strSlotId)
	{
		ImGui::GetWindowDrawList()->AddRect(
			ImGui::GetItemRectMin(),
			ImGui::GetItemRectMax(),
			ImGui::GetColorU32(ImGuiCol_HeaderActive),
			2.f,
			0,
			2.f);
	}

	if (bClicked)
	{
		m_ResourceBrowser.strSelectedResourceSlotId = strSlotId;
		m_ResourceBrowser.strSelectedResourceAssetId.clear();
		m_ResourceBrowser.eResourceLibraryFileKind = eFileKind;
	}

	string ShortLabel = strLabel;

	if (ShortLabel.size() > 11u)
	{
		ShortLabel = ShortLabel.substr(0u, 9u) + "..";
	}

	ImGui::TextUnformatted(ShortLabel.c_str());

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Slot: %s", strSlotId.c_str());
	}

	if (nullptr != pBinding)
	{
		string Name = std::filesystem::path(pBinding->strAssetId).filename().string();

		if (Name.size() > 9u)
		{
			Name = Name.substr(0u, 7u) + "..";
		}

		ImGui::TextDisabled("%s", Name.c_str());

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", pBinding->strAssetId.c_str());
		}
	}

	if (bModified)
	{
		ImGui::TextColored(ImVec4(1.f, 0.72f, 0.22f, 1.f), "Modified");

		// 판단 3. ‘Reset to Source’에 선택 입력이 들어온 프레임에만 strResetSlot에 strSlotId 값을 저장한다.
		if (ImGui::SmallButton("Reset to Source"))
		{
			strResetSlot = strSlotId;
		}
	}
	else if (!bMeshAuthoringDraft)
	{
		ImGui::TextDisabled("Source");
	}

	ImGui::EndGroup();
	ImGui::PopID();
}

auto CEffect_Tool::Is_ResourceSlotModified(const EFFECT_ELEMENT_DESC* pElement, const string_view strSlotId)
{
	return pElement->AuthoringOverrides.ResourceBindings.end() !=
		   ranges::find(
			   pElement->AuthoringOverrides.ResourceBindings,
			   strSlotId,
			   &EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC::strSlotId);
}

auto CEffect_Tool::Is_AuthoringSlotId(vector<string_view>& AuthoringSlots, const string_view strSlotId)
{
	return AuthoringSlots.end() != std::find(AuthoringSlots.begin(), AuthoringSlots.end(), strSlotId);
}

// 직접 호출 · CEffect_Tool::Render_EffectToolWindow(Effect_Tool.cpp)
void CEffect_Tool::Render_ResourceSlots(const bool_t bMeshAuthoringDraft)
{
	const bool_t bManualDetail = !bMeshAuthoringDraft && m_EffectDetail.ElementDraft &&
								 m_EffectDetail.strDetailDraftElementId == m_EffectDetail.strSelectedElementId &&
								 Is_ManualParticleElement(*m_EffectDetail.ElementDraft);
	const EFFECT_ELEMENT_DESC* pElement = bMeshAuthoringDraft ? &m_MeshAuthoringDraft
										  : bManualDetail     ? &*m_EffectDetail.ElementDraft
															  : Find_SelectedElement();

	ImGui::SeparatorText(bMeshAuthoringDraft ? "Element Resource Slots" : "Selected Element Resource Set");

	// 판단 1. pElement의 멤버 eKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pElement)
	{
		if (!m_ActiveDocument.has_value())
		{
			ImGui::TextDisabled("Select a Skill, Component, or Emitter in All Effects.");
			return;
		}

		ImGui::TextWrapped("Skill: %s", m_ActiveDocument->strEffectAssetId.c_str());

		if (EFFECT_DETAIL_SELECTION::SKILL == m_EffectDetail.eSelection)
		{
			const shared_ptr<const EFFECT_ASSEMBLY_DESC> Assembly =
				CEffectCatalog::Find_Assembly(m_ActiveDocument->strEffectAssetId);

			ImGui::TextDisabled(
				"Skill selected | Components %zu | Elements %zu",
				nullptr == Assembly ? 0u : Assembly->ComponentCues.size(),
				m_ActiveDocument->Elements.size());
			ImGui::TextWrapped(
				"A Skill has no single Resource Set. Open its first Emitter or select "
				"a specific Component/Emitter in All Effects.");

			// 판단 1-1. ‘Open First Emitter’에 선택 입력이 들어온 프레임에만 Try_SelectFirstEmitter을 호출한다.
			if (ImGui::Button("Open First Emitter##resource.skill"))
			{
				Try_SelectFirstEmitter(m_ActiveDocument->strEffectAssetId, {});
			}
		}
		else if (EFFECT_DETAIL_SELECTION::PARTICLE_SYSTEM == m_EffectDetail.eSelection)
		{
			const PARTICLE_LAYER_SUMMARY Summary = Summarize_ParticleLayers(*m_ActiveDocument);
			ImGui::TextDisabled(
				"Cascade System selected | Emitters %zu | Mesh Particles %zu | Sprite Particles %zu | Unresolved %zu",
				Summary.iSourceEmitterCount,
				Summary.iMeshRendererCount,
				Summary.iSpriteRendererCount,
				Summary.iUnresolvedRendererCount);
			ImGui::TextWrapped(
				"The Cascade System owns many Resource Sets. Open an Emitter to see "
				"its mesh, every texture binding, and Material Instance parameters.");

			if (ImGui::Button("Open First Emitter##resource.system"))
			{
				Try_SelectFirstEmitter(m_ActiveDocument->strEffectAssetId, {});
			}
		}
		else if (EFFECT_DETAIL_SELECTION::COMPONENT == m_EffectDetail.eSelection)
		{
			const shared_ptr<const EFFECT_COMPONENT_DESC> Component =
				CEffectCatalog::Find_Component(m_EffectDetail.strSelectedComponentId);

			ImGui::TextDisabled(
				"Component selected | Emitters %zu",
				nullptr == Component ? 0u : Component->Emitters.size());
			ImGui::TextWrapped(
				"A Component owns one or more Emitter Resource Sets. Open an Emitter "
				"to inspect or bind its resources.");

			if (nullptr != Component && ImGui::Button("Open First Emitter##resource.component"))
			{
				Try_SelectFirstEmitter(m_ActiveDocument->strEffectAssetId, Component->strComponentAssetId);
			}
		}
		else
		{
			ImGui::TextDisabled("Select an Emitter to inspect its dynamic Resource Set.");
		}

		return;
	}

	if (EFFECT_ELEMENT_KIND::PARTICLE == pElement->eKind)
	{
		ImGui::Text(
			"%s | %s | %s",
			pElement->strDisplayName.c_str(),
			Kind_Label(pElement->eKind),
			Element_RendererLabel(*pElement));
	}
	else
	{
		ImGui::Text("%s | %s", pElement->strDisplayName.c_str(), Kind_Label(pElement->eKind));
	}

	ImGui::TextDisabled("Emitter Element ID: %s", pElement->strElementId.c_str());
	string strResetSlot;

	if (bMeshAuthoringDraft)
	{
		const bool_t bRequiresMesh = AuthoringFamily_RequiresMesh(m_eSelectedAuthoringFamily);
		// CEffect_Tool::Render_ResourceSlots의 Slots 표에서 한 행을 구성한다. pSlotId, pLabel를 같은 행에서 읽는다.
		struct AUTHORING_SLOT_CARD final
		{
			const char* pSlotId;
			const char* pLabel;
			EFFECT_RESOURCE_FILE_KIND eKind;
		};
		constexpr AUTHORING_SLOT_CARD Slots[] = {
			{"meshModel", "Mesh", EFFECT_RESOURCE_FILE_KIND::MODEL},
			{"base", "Base", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"noise", "Noise", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"mask", "Mask", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"emissive", "Emissive", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"dissolve", "Dissolve", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"base2", "Base 2", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"mask2", "Mask 2", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"noise2", "Noise 2", EFFECT_RESOURCE_FILE_KIND::TEXTURE}};
		const float fCardWidth = 78.f;
		const size_t iColumns =
			static_cast<size_t>((std::max)(1, static_cast<int32_t>(ImGui::GetContentRegionAvail().x / fCardWidth)));
		const size_t iFirstSlot = bRequiresMesh ? 0u : 1u;

		for (size_t iSlot = iFirstSlot; iSlot < sizeof(Slots) / sizeof(Slots[0]); ++iSlot)
		{
			if (0u != (iSlot - iFirstSlot) % iColumns)
			{
				ImGui::SameLine();
			}

			const AUTHORING_SLOT_CARD& Slot = Slots[iSlot];

			Render_ResourceSlotCard(
				pElement,
				strResetSlot,
				bMeshAuthoringDraft,
				Find_Binding(*pElement, Slot.pSlotId),
				Slot.pSlotId,
				Slot.pLabel,
				Slot.eKind,
				false);
		}

		if (m_ResourceBrowser.strSelectedResourceSlotId == "meshModel")
		{
			ImGui::TextDisabled("Mesh: one WModel carrier shape (required for Mesh and Mesh Particle).");
		}
		else if (m_ResourceBrowser.strSelectedResourceSlotId == "base")
		{
			ImGui::TextDisabled("Base: RGB color and A opacity (required).");
		}
		else if (m_ResourceBrowser.strSelectedResourceSlotId == "noise")
		{
			ImGui::TextDisabled("Noise: RG surface distortion; R also modulates dissolve.");
		}
		else if (m_ResourceBrowser.strSelectedResourceSlotId == "mask")
		{
			ImGui::TextDisabled("Mask: R channel multiplies opacity.");
		}
		else if (m_ResourceBrowser.strSelectedResourceSlotId == "emissive")
		{
			ImGui::TextDisabled(
				"Emissive: RGB adds local HDR color using Emissive Intensity. Scene Bloom is configured separately in F1 Rendering Workbench.");
		}
		else if (m_ResourceBrowser.strSelectedResourceSlotId == "dissolve")
		{
			ImGui::TextDisabled("Dissolve: R channel is the lifetime threshold.");
		}
		else if (m_ResourceBrowser.strSelectedResourceSlotId == "base2")
		{
			ImGui::TextDisabled("Base 2: second diffuse layer, multiplied over Base.");
		}
		else if (m_ResourceBrowser.strSelectedResourceSlotId == "mask2")
		{
			ImGui::TextDisabled("Mask 2: second R-channel opacity, multiplied into Mask.");
		}
		else if (m_ResourceBrowser.strSelectedResourceSlotId == "noise2")
		{
			ImGui::TextDisabled("Noise 2: second RG distortion, averaged with Noise.");
		}

		return;
	}

	ImGui::SeparatorText("Declared Resources");

	const float fCardWidth = 78.f;
	const size_t iColumns =
		static_cast<size_t>((std::max)(1, static_cast<int32_t>(ImGui::GetContentRegionAvail().x / fCardWidth)));

	size_t iRendered = 0u;

	/* An editable Element must expose every slot its kind and material
	   template allow, not only the ones that already carry an assetId.
	   Otherwise a freshly created Element that was seeded with nothing has no
	   card to select and can never be bound after creation. */
	const bool_t bEditableElement = EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource ||
									EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource;
	vector<string_view> AuthoringSlots;
	const bool_t bManualParticle = Is_ManualParticleElement(*pElement);
	const bool_t bManualStandardSurface = bManualParticle && pElement->Material.strTemplateId == "effect.standard" &&
										  !pElement->Material.SourceMaterial.bEnabled &&
										  !pElement->Material.Execution.bEnabled;

	// 판단 2. 수동 모듈은 발생·수명만 소유한다. 표준 표면의 빈 texture 슬롯도
	// 생성 직후 연결할 수 있어야 하며 sprite/ribbon에 mesh slot을 추가하지 않는다.
	if (bEditableElement && (!bManualParticle || bManualStandardSurface))
	{
		// CEffect_Tool::Render_ResourceSlots에서 한 번의 처리 동안 pSlotId, pLabel를 같은 항목으로 취급한다.
		struct AUTHORING_SLOT_CARD final
		{
			const char* pSlotId;
			const char* pLabel;
			EFFECT_RESOURCE_FILE_KIND eKind;
		};
		constexpr AUTHORING_SLOT_CARD Slots[] = {
			{"meshModel", "Mesh", EFFECT_RESOURCE_FILE_KIND::MODEL},
			{"base", "Base", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"noise", "Noise", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"mask", "Mask", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"emissive", "Emissive", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"dissolve", "Dissolve", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"base2", "Base 2", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"mask2", "Mask 2", EFFECT_RESOURCE_FILE_KIND::TEXTURE},
			{"noise2", "Noise 2", EFFECT_RESOURCE_FILE_KIND::TEXTURE}};

		// 판단 2-1. AuthoringSlots에 넣을 값은 Slots의 각 항목에서 가져온다.
		for (const AUTHORING_SLOT_CARD& Slot : Slots)
		{
			if (bManualParticle && Slot.eKind == EFFECT_RESOURCE_FILE_KIND::MODEL)
			{
				continue;
			}

			if (!Slot_Allowed(*pElement, Slot.pSlotId))
			{
				continue;
			}

			if (0u != iRendered % iColumns)
			{
				ImGui::SameLine();
			}

			Render_ResourceSlotCard(
				pElement,
				strResetSlot,
				bMeshAuthoringDraft,
				Find_Binding(*pElement, Slot.pSlotId),
				Slot.pSlotId,
				Slot.pLabel,
				Slot.eKind,
				Is_ResourceSlotModified(pElement, Slot.pSlotId));
			AuthoringSlots.push_back(Slot.pSlotId);
			++iRendered;
		}
	}

	for (size_t iBinding = 0u; iBinding < pElement->ResourceBindings.size(); ++iBinding)
	{
		const EFFECT_RESOURCE_BINDING_DESC& Binding = pElement->ResourceBindings[iBinding];

		// 판단 3. 빈 자산 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (Binding.strAssetId.empty())
		{
			continue;
		}

		if (Is_AuthoringSlotId(AuthoringSlots, Binding.strSlotId))
		{
			continue;
		}

		if (0u != iRendered % iColumns)
		{
			ImGui::SameLine();
		}

		Render_ResourceSlotCard(
			pElement,
			strResetSlot,
			bMeshAuthoringDraft,
			&Binding,
			Binding.strSlotId,
			Slot_Label(*pElement, Binding.strSlotId),
			Resource_FileKind(Binding),
			Is_ResourceSlotModified(pElement, Binding.strSlotId));
		++iRendered;
	}

	for (const EFFECT_MATERIAL_TEXTURE_LANE_DESC& Lane : pElement->Material.Execution.TextureLanes)
	{
		if (Lane.strLaneId.empty() || Lane.strAssetId.empty())
		{
			continue;
		}

		if (0u != iRendered % iColumns)
		{
			ImGui::SameLine();
		}

		const string strSlotId = Build_EffectMaterialExecutionLaneStableSlotId(Lane.strLaneId);
		const EFFECT_RESOURCE_BINDING_DESC DisplayBinding{strSlotId, Lane.strAssetId};

		Render_ResourceSlotCard(
			pElement,
			strResetSlot,
			bMeshAuthoringDraft,
			&DisplayBinding,
			strSlotId,
			Lane.strRole.empty() ? Lane.strLaneId : Lane.strRole,
			EFFECT_RESOURCE_FILE_KIND::TEXTURE,
			Is_ResourceSlotModified(pElement, strSlotId));
		++iRendered;
	}

	for (const EFFECT_NAMED_TEXTURE_DESC& Texture : pElement->Material.SourceMaterial.Textures)
	{
		if (Texture.strName.empty() || (Texture.strAssetId.empty() && !Is_ManualParticleElement(*pElement)))
		{
			continue;
		}

		if (0u != iRendered % iColumns)
		{
			ImGui::SameLine();
		}

		const string strSlotId = Build_EffectSourceMaterialTextureStableSlotId(Texture.strName);
		const EFFECT_RESOURCE_BINDING_DESC DisplayBinding{strSlotId, Texture.strAssetId};
		const string_view Role = Get_EffectMaterialDomainTextureLabel(*pElement, Texture.strName);

		Render_ResourceSlotCard(
			pElement,
			strResetSlot,
			bMeshAuthoringDraft,
			Texture.strAssetId.empty() ? nullptr : &DisplayBinding,
			strSlotId,
			Role.empty() ? Texture.strName : string(Role),
			EFFECT_RESOURCE_FILE_KIND::TEXTURE,
			Is_ResourceSlotModified(pElement, strSlotId));
		++iRendered;
	}

	if (!Is_AuthoringSlotId(AuthoringSlots, "base") && Is_MissingBaseSourceDecal(*pElement))
	{
		if (0u != iRendered % iColumns)
		{
			ImGui::SameLine();
		}

		Render_ResourceSlotCard(
			pElement,
			strResetSlot,
			bMeshAuthoringDraft,
			nullptr,
			"base",
			"Base (Decal)",
			EFFECT_RESOURCE_FILE_KIND::TEXTURE,
			false);
		++iRendered;
	}

	if (0u == iRendered)
	{
		ImGui::TextDisabled("(no resources bound)");
	}

	ImGui::TextDisabled(
		bEditableElement
			? "Empty slots are bindable: pick one card, choose a DDS or WModel in Resource Library, then Bind Selected and Save Changes."
			: "Only compiler-declared DDS/WModel lanes are shown. Add lanes while creating a new Element draft.");

	if (!strResetSlot.empty())
	{
		Try_ResetAuthoringResourceOverride(strResetSlot);
	}
}

// 직접 호출 · CEffect_Tool::Render_EffectToolWindow(Effect_Tool.cpp)
// 화면의 “Reload Selected Category” 항목의 입력 분기에서 Refresh_ResourceCatalogDomain를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ResourceGrid(const bool_t bMeshAuthoringDraft)
{
	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "EffectTool.ResourceGrid");
	if (Render_WorldObjectResourceGrid(bMeshAuthoringDraft))
	{
		return;
	}

	const bool_t bManualDetail = !bMeshAuthoringDraft && m_EffectDetail.ElementDraft &&
								 m_EffectDetail.strDetailDraftElementId == m_EffectDetail.strSelectedElementId &&
								 Is_ManualParticleElement(*m_EffectDetail.ElementDraft);
	const EFFECT_ELEMENT_DESC* pElement = bMeshAuthoringDraft ? &m_MeshAuthoringDraft
										  : bManualDetail     ? &*m_EffectDetail.ElementDraft
															  : Find_SelectedElement();
	const EFFECT_MATERIAL_TEXTURE_LANE_DESC* pMaterialLane =
		nullptr == pElement ? nullptr
							: Find_MaterialExecutionLane(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
	const EFFECT_NAMED_TEXTURE_DESC* pSourceTexture =
		nullptr == pElement ? nullptr
							: Find_SourceMaterialTexture(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
	const bool_t bMaterialLaneSelected = nullptr != pMaterialLane || nullptr != pSourceTexture;
	const EFFECT_RESOURCE_BINDING_DESC* pSelectedBinding =
		nullptr == pElement ? nullptr : Find_Binding(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
	const bool_t bSlotSelected =
		nullptr != pElement &&
		(bMaterialLaneSelected ||
		 (Slot_Allowed(*pElement, m_ResourceBrowser.strSelectedResourceSlotId) &&
		  (!bMeshAuthoringDraft ||
		   AuthoringFamily_AllowsSlot(m_eSelectedAuthoringFamily, m_ResourceBrowser.strSelectedResourceSlotId))));
	const bool_t bSelectedSlotModified =
		nullptr != pElement &&
		pElement->AuthoringOverrides.ResourceBindings.end() != ranges::find(
																   pElement->AuthoringOverrides.ResourceBindings,
																   m_ResourceBrowser.strSelectedResourceSlotId,
																   &EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC::strSlotId);
	const bool_t bSelectedOptionalAuthoredBinding =
		!bMeshAuthoringDraft && nullptr != pElement && nullptr != pSelectedBinding && !bMaterialLaneSelected &&
		!bSelectedSlotModified &&
		(EFFECT_DOCUMENT_SOURCE::NEW_DOCUMENT == m_eActiveDocumentSource ||
		 EFFECT_DOCUMENT_SOURCE::AUTHORED == m_eActiveDocumentSource) &&
		Is_OptionalHandAuthoredResourceSlot(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);
	const bool_t bSelectedDecalBaseException = nullptr != pElement &&
											   Is_BaseTextureSlot(m_ResourceBrowser.strSelectedResourceSlotId) &&
											   Is_SourceDecalBaseAdmissionCarrier(*pElement);
	const bool_t bAdapterPacketInspection = !bMeshAuthoringDraft &&
											EFFECT_DOCUMENT_SOURCE::RUNTIME_VISUAL_PROGRAM == m_eActiveDocumentSource &&
											nullptr != m_pSelectedVisualSourceProjection &&
											m_pSelectedVisualSourceProjection->Get_ProjectionKind() ==
												EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1;
	EFFECT_RESOURCE_FILE_KIND eWanted = bMaterialLaneSelected ? EFFECT_RESOURCE_FILE_KIND::TEXTURE
										: bSlotSelected
											? Slot_FileKind(*pElement, m_ResourceBrowser.strSelectedResourceSlotId)
											: m_ResourceBrowser.eResourceLibraryFileKind;

	if (eWanted >= EFFECT_RESOURCE_FILE_KIND::END)
	{
		eWanted = EFFECT_RESOURCE_FILE_KIND::MODEL;
	}

	const string Filter = m_ResourceBrowser.ResourceFilter.data();
	string BoundAssetId;
	const EFFECT_RESOURCE_FILE_KIND eSlotFileKind =
		bMaterialLaneSelected ? EFFECT_RESOURCE_FILE_KIND::TEXTURE
		: bSlotSelected       ? Slot_FileKind(*pElement, m_ResourceBrowser.strSelectedResourceSlotId)
							  : EFFECT_RESOURCE_FILE_KIND::END;
	bool_t bCompatibleSlot = bSlotSelected && eSlotFileKind == eWanted;

	if (bSlotSelected)
	{
		if (bMaterialLaneSelected)
		{
			BoundAssetId = nullptr != pMaterialLane ? pMaterialLane->strAssetId : pSourceTexture->strAssetId;
		}
		// 판단 1. pSelectedBinding의 참조를 얻은 경우에만 멤버 strAssetId에 접근한다.
		else if (nullptr != pSelectedBinding)
		{
			BoundAssetId = pSelectedBinding->strAssetId;
		}
	}

	ImGui::SeparatorText("Resource Library");

	if (!m_ResourceBrowser.bResourceCatalogRefreshAttempted)
	{
		Refresh_ResourceCatalog();
	}

	// 판단 2. ‘Authoring Category’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Authoring Category##ResourceDomain", m_DataFilesWindow.strSelectedDomainId.c_str()))
	{
		for (const EFFECT_RESOURCE_DOMAIN_CATALOG& Domain : m_ResourceBrowser.Domains)
		{
			if (ImGui::Selectable(
					Domain.strDomainId.c_str(),
					Domain.strDomainId == m_DataFilesWindow.strSelectedDomainId))
			{
				Select_AuthoringDomain(Domain.strDomainId);
			}
		}

		ImGui::EndCombo();
	}

	ImGui::SameLine();

	if (ImGui::Button("Reload Selected Category"))
	{
		Refresh_ResourceCatalogDomain(m_DataFilesWindow.strSelectedDomainId, true);
	}

	if (!bMeshAuthoringDraft)
	{
		if (ImGui::RadioButton("Meshes", EFFECT_RESOURCE_FILE_KIND::MODEL == eWanted))
		{
			eWanted = EFFECT_RESOURCE_FILE_KIND::MODEL;
			m_ResourceBrowser.eResourceLibraryFileKind = eWanted;
			m_ResourceBrowser.strSelectedResourceAssetId.clear();
		}

		ImGui::SameLine();

		if (ImGui::RadioButton("Textures", EFFECT_RESOURCE_FILE_KIND::TEXTURE == eWanted))
		{
			eWanted = EFFECT_RESOURCE_FILE_KIND::TEXTURE;
			m_ResourceBrowser.eResourceLibraryFileKind = eWanted;
			m_ResourceBrowser.strSelectedResourceAssetId.clear();
		}
	}

	if (bMeshAuthoringDraft && EFFECT_RESOURCE_FILE_KIND::MODEL == eWanted)
	{
		constexpr const char* ShapeCategories[] = {
			"All",
			"Ring / Torus / Circle",
			"Slash / Trail / Plane",
			"Crack / Broken",
			"Sphere / Hemisphere",
			"Cylinder / Cone",
			"Helix",
			"Box / Cube / Square",
			"Wave / Aurora / Electric",
			"Other"};

		if (ImGui::BeginCombo("Mesh Shape Category", m_ResourceBrowser.strMeshShapeCategory.c_str()))
		{
			for (const char* pCategory : ShapeCategories)
			{
				if (ImGui::Selectable(pCategory, m_ResourceBrowser.strMeshShapeCategory == pCategory))
				{
					m_ResourceBrowser.strMeshShapeCategory = pCategory;
					m_ResourceBrowser.iResourceViewRevision = UINT64_MAX;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::TextDisabled("Shape categories are filename search hints; assetId remains authoritative.");
	}

	if (EFFECT_RESOURCE_FILE_KIND::TEXTURE == eWanted)
	{
		constexpr const char* TextureKindCategories[] = {
			"All",
			"Base / Sprite",
			"Noise / Distortion",
			"Normal / Bump",
			"Decal / Ground",
			"Ring / Shockwave",
			"Trail / Beam",
			"Cloud / Smoke / Fire",
			"Fluid / Water",
			"Other"};

		if (ImGui::BeginCombo("Texture Kind", m_ResourceBrowser.strTextureKindCategory.c_str()))
		{
			for (const char* pCategory : TextureKindCategories)
			{
				if (ImGui::Selectable(pCategory, m_ResourceBrowser.strTextureKindCategory == pCategory))
				{
					m_ResourceBrowser.strTextureKindCategory = pCategory;
					m_ResourceBrowser.iResourceViewRevision = UINT64_MAX;
				}
			}

			ImGui::EndCombo();
		}

		ImGui::TextDisabled("Kind categories are filename search hints; assetId remains authoritative.");
	}

	bCompatibleSlot = bSlotSelected && eSlotFileKind == eWanted;

	const auto DomainIterator = ranges::find(
		m_ResourceBrowser.Domains,
		m_DataFilesWindow.strSelectedDomainId,
		&EFFECT_RESOURCE_DOMAIN_CATALOG::strDomainId);

	if (DomainIterator == m_ResourceBrowser.Domains.end())
	{
		ImGui::TextWrapped(
			"%s",
			m_ResourceBrowser.strStatus.empty() ? "The selected Resources/Effect category is unavailable."
												: m_ResourceBrowser.strStatus.c_str());

		if (ImGui::Button("Retry Resource Library"))
		{
			Refresh_ResourceCatalog();
		}

		return;
	}

	if (m_ResourceBrowser.ResourceCatalogByDomain.end() ==
		m_ResourceBrowser.ResourceCatalogByDomain.find(m_DataFilesWindow.strSelectedDomainId))
	{
		ImGui::TextWrapped(
			"%s",
			m_ResourceBrowser.strStatus.empty() ? "The selected Resources/Effect category has not loaded."
												: m_ResourceBrowser.strStatus.c_str());

		if (ImGui::Button("Retry Selected Category"))
		{
			Refresh_ResourceCatalogDomain(m_DataFilesWindow.strSelectedDomainId, true);
		}

		return;
	}

	const size_t iFileKind = static_cast<size_t>(eWanted);

	// 판단 3. iFileKind를 DomainIterator->Categories의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iFileKind >= DomainIterator->Categories.size())
	{
		return;
	}

	const vector<string>& Categories = DomainIterator->Categories[iFileKind];
	string Category = m_ResourceBrowser.ResourceCategory.data();

	if (Category.empty() || std::find(Categories.begin(), Categories.end(), Category) == Categories.end())
	{
		Category = "All";
		Copy_Buffer(m_ResourceBrowser.ResourceCategory.data(), m_ResourceBrowser.ResourceCategory.size(), Category);
	}

	if (ImGui::BeginCombo("Resource Folder", Category.c_str()))
	{
		for (const string& Candidate : Categories)
		{
			if (ImGui::Selectable(Candidate.c_str(), Candidate == Category))
			{
				Category = Candidate;
				Copy_Buffer(
					m_ResourceBrowser.ResourceCategory.data(),
					m_ResourceBrowser.ResourceCategory.size(),
					Category);
			}
		}

		ImGui::EndCombo();
	}

	if (bSlotSelected)
	{
		const string strSelectedSlotLabel =
			nullptr != pMaterialLane
				? (pMaterialLane->strRole.empty() ? pMaterialLane->strLaneId : pMaterialLane->strRole)
			: nullptr != pSourceTexture ? pSourceTexture->strName
										: Slot_Label(*pElement, m_ResourceBrowser.strSelectedResourceSlotId);

		ImGui::TextDisabled(
			"Selected slot: %s / %s%s",
			strSelectedSlotLabel.c_str(),
			EFFECT_RESOURCE_FILE_KIND::MODEL == eSlotFileKind ? "WModel" : "DDS",
			bCompatibleSlot ? "" : " | switch Library kind to bind");
	}

	ImGui::TextDisabled(
		"%s: %zu candidates",
		m_DataFilesWindow.strSelectedDomainId.c_str(),
		DomainIterator->ResourceCounts[iFileKind]);
	ImGui::BeginDisabled(
		bAdapterPacketInspection || !bCompatibleSlot || m_ResourceBrowser.strSelectedResourceAssetId.empty());

	if (ImGui::Button(bMeshAuthoringDraft ? "Use Selected" : "Bind Selected"))
	{
		if (bMeshAuthoringDraft)
		{
			Try_BindMeshAuthoringResource(m_ResourceBrowser.strSelectedResourceAssetId);
		}
		else
		{
			Try_BindResource(m_ResourceBrowser.strSelectedResourceAssetId);
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(
		bAdapterPacketInspection || !bSlotSelected ||
		(!bMeshAuthoringDraft && !bSelectedSlotModified && !bSelectedDecalBaseException &&
		 !bSelectedOptionalAuthoredBinding));

	if (ImGui::Button(
			bMeshAuthoringDraft                ? "Clear Slot"
			: bSelectedOptionalAuthoredBinding ? "Delete Selected Slot"
											   : "Reset Selected to Source"))
	{
		if (bMeshAuthoringDraft)
		{
			Try_ClearMeshAuthoringSlot();
		}
		else
		{
			Try_ClearSelectedSlot();
		}
	}

	ImGui::EndDisabled();

	if (bAdapterPacketInspection)
	{
		ImGui::TextDisabled(
			"Exact adapter resources are inspection-only. Create the generic Authored starting copy before binding or clearing slots.");
	}

	const float CardWidth = 92.f;
	const int32_t Columns = (std::max)(1, static_cast<int32_t>(ImGui::GetContentRegionAvail().x / CardWidth));

	Rebuild_ResourceBrowserView(
		eWanted,
		Filter,
		m_DataFilesWindow.strSelectedDomainId,
		Category,
		EFFECT_RESOURCE_FILE_KIND::TEXTURE == eWanted
			? m_ResourceBrowser.strTextureKindCategory
			: (bMeshAuthoringDraft ? m_ResourceBrowser.strMeshShapeCategory : "All"));

	const int32_t Rows =
		static_cast<int32_t>((m_ResourceBrowser.VisibleResourceIndices.size() + Columns - 1u) / Columns);
	ImGuiListClipper Clipper;
	Clipper.Begin(Rows, 112.f);

	while (Clipper.Step())
	{
		for (int32_t iRow = Clipper.DisplayStart; iRow < Clipper.DisplayEnd; ++iRow)
		{
			for (int32_t iColumn = 0; iColumn < Columns; ++iColumn)
			{
				const size_t iEntry = static_cast<size_t>(iRow * Columns + iColumn);

				if (iEntry >= m_ResourceBrowser.VisibleResourceIndices.size())
				{
					break;
				}

				const EFFECT_RESOURCE_CATALOG_ENTRY& Entry =
					m_ResourceBrowser.Catalog[m_ResourceBrowser.VisibleResourceIndices[iEntry]];

				ImGui::PushID(Entry.strAssetId.c_str());

				if (0 != iColumn)
				{
					ImGui::SameLine();
				}

				ImGui::BeginGroup();
				bool_t bClicked = false;
				const CEffectThumbnailCache::RESULT Thumbnail =
					m_pThumbnailCache->Request(Entry.strAssetId, Entry.eFileKind);

				if (nullptr != Thumbnail.pTextureView)
				{
					ImGui::Image(Thumbnail.pTextureView, ImVec2(80.f, 80.f));
					bClicked = ImGui::IsItemClicked();
				}
				else
				{
					bClicked = ImGui::Button(
						EFFECT_RESOURCE_FILE_KIND::MODEL == Entry.eFileKind ? "Mesh" : "DDS",
						ImVec2(80.f, 80.f));

					// 판단 4. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
					if (ImGui::IsItemHovered() && nullptr != Thumbnail.pError)
					{
						ImGui::SetTooltip("%s", Thumbnail.pError->c_str());
					}
				}

				if (Entry.strAssetId == BoundAssetId)
				{
					ImGui::GetWindowDrawList()->AddRect(
						ImGui::GetItemRectMin(),
						ImGui::GetItemRectMax(),
						ImGui::GetColorU32(ImGuiCol_HeaderActive),
						2.f,
						0,
						3.f);
				}
				else if (Entry.strAssetId == m_ResourceBrowser.strSelectedResourceAssetId)
				{
					ImGui::GetWindowDrawList()->AddRect(
						ImGui::GetItemRectMin(),
						ImGui::GetItemRectMax(),
						ImGui::GetColorU32(ImGuiCol_NavHighlight),
						2.f,
						0,
						2.f);
				}

				string Name = std::filesystem::path(Entry.strAssetId).filename().string();

				if (Name.size() > 13u)
				{
					Name = Name.substr(0u, 10u) + "...";
				}

				ImGui::TextUnformatted(Name.c_str());

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s", Entry.strAssetId.c_str());
				}

				ImGui::EndGroup();

				if (bClicked)
				{
					m_ResourceBrowser.strSelectedResourceAssetId = Entry.strAssetId;

					if (bMeshAuthoringDraft)
					{
						Try_BindMeshAuthoringResource(Entry.strAssetId);
					}
				}

				ImGui::PopID();
			}
		}
	}
}

// 화면의 “Play All” 항목의 입력 분기에서 Resolve_DirectAuthoredEditablePath를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_UnifiedEffectTree(
	const UNIFIED_EFFECT_CACHE& Cache,
	const string& strFallbackDisplayName,
	const VALTAN_CLIP_OCCURRENCE_VIEW* pValtanClip,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pValtanCue)
{
	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "EffectTool.UnifiedEffectTree");
	const bool_t bValtanProductRow = nullptr != pValtanClip && nullptr != pValtanCue;

	if (!Cache.bValid)
	{
		return;
	}

	const bool_t bActive = Is_UnifiedEffectActive(Cache);
	const EFFECT_DOCUMENT_DESC& Document = bActive ? *m_ActiveDocument : Cache.Document;
	const bool_t bDrawable = bActive ? m_bActiveDocumentDrawable : Cache.bDrawable;
	string strActivePreviewReadinessError;
	const bool_t bPreviewReady = bActive
									 ? Validate_UnifiedEffectPreviewReadiness(Document, strActivePreviewReadinessError)
									 : Cache.bPreviewReady;
	const string& PreviewReadinessError = bActive ? strActivePreviewReadinessError : Cache.strPreviewReadinessError;
	const string& DrawableError = bActive ? m_strActiveDocumentDrawableError : Cache.strDrawableError;
	string strEditableStatus;
	const std::filesystem::path* pEditablePath =
		Observe_DirectAuthoredEditablePath(Cache.Document.strEffectAssetId, strEditableStatus);
	const string RootLabel = strFallbackDisplayName + "##mapped-effect";
	ImGui::PushID(Cache.Document.strEffectAssetId.c_str());

	const bool_t bOpen = ImGui::TreeNodeEx(
		RootLabel.c_str(),
		ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | (bActive ? ImGuiTreeNodeFlags_Selected : 0));

	if (!bOpen)
	{
		ImGui::PopID();
		return;
	}

	ImGui::BeginDisabled(nullptr == pEditablePath || !bDrawable || !bPreviewReady);

	if (ImGui::SmallButton("Play All") && nullptr != pEditablePath)
	{
		string strExactStatus;
		const std::filesystem::path* pExactPath =
			Resolve_DirectAuthoredEditablePath(Cache.Document.strEffectAssetId, strExactStatus);

		if (nullptr == pExactPath)
		{
			m_Preview.strStatus = std::move(strExactStatus);
		}
		else
		{
			bool_t bTargetReady = true;

			if (bValtanProductRow)
			{
				bTargetReady = bActive ? Play_ValtanProductCue(*pValtanClip, *pValtanCue)
									   : Try_OpenValtanAuthoredEffect(
											 *pExactPath,
											 Cache.Document.strEffectAssetId,
											 *pValtanClip,
											 *pValtanCue,
											 true);
			}

			if (bTargetReady)
			{
				Try_PlayUnifiedEffect(Cache);
			}
		}
	}

	ImGui::EndDisabled();

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (nullptr == pEditablePath && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("%s", strEditableStatus.c_str());
	}
	// 판단 1-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	else if (!bDrawable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(("Finish required WModel/DDS bindings before preview: " + DrawableError).c_str());
	}
	// 판단 1-1-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	else if (!bPreviewReady && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("%s", PreviewReadinessError.c_str());
	}
	// 판단 1-1-1-1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	else if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("Load this saved Skill Effect if needed, then play it from the beginning.");
	}

	if (!bDrawable)
	{
		ImGui::TextDisabled("Saved partial Effect: %s", DrawableError.c_str());
	}
	else if (!bPreviewReady)
	{
		ImGui::TextWrapped("Play All unavailable: %s", PreviewReadinessError.c_str());
	}

	if (bActive && !m_Preview.strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_Preview.strStatus.c_str());
	}

	// Keep the view local to this draw: document edits never leave cached pointers.
	array<vector<const EFFECT_ELEMENT_DESC*>, static_cast<size_t>(EFFECT_AUTHORING_FAMILY::END)> ElementFamilies;
	array<size_t, static_cast<size_t>(EFFECT_AUTHORING_FAMILY::END)> PlayLockedCounts{};
	{
		// Engine::CProfilerScope FamilyProfile(
		// CGameInstance::Get().Get_Profiler(), "EffectTool.UnifiedFamilyRows");
		for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
		{
			const size_t iFamily = static_cast<size_t>(Resolve_AuthoringFamily(Element));

			// 판단 2. iFamily를 ElementFamilies의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (iFamily >= ElementFamilies.size())
			{
				continue;
			}

			ElementFamilies[iFamily].push_back(&Element);

			if (!Is_ElementPreviewAdmitted(Element))
			{
				++PlayLockedCounts[iFamily];
			}
		}
	}

	for (int32_t iFamily = 0; iFamily < static_cast<int32_t>(EFFECT_AUTHORING_FAMILY::END); ++iFamily)
	{
		const EFFECT_AUTHORING_FAMILY eFamily = static_cast<EFFECT_AUTHORING_FAMILY>(iFamily);
		const auto& FamilyElements = ElementFamilies[static_cast<size_t>(iFamily)];
		const size_t iCount = FamilyElements.size();

		if (0u == iCount)
		{
			continue;
		}

		const size_t iPlayLockedCount = PlayLockedCounts[static_cast<size_t>(iFamily)];
		const bool_t bFamilyPreviewAdmitted = iPlayLockedCount < iCount;
		ImGui::PushID(iFamily);

		const string FamilyLabel =
			string(AuthoringFamily_Label(eFamily)) + " (" + std::to_string(iCount) +
			(iPlayLockedCount > 0u ? ", play-locked " + std::to_string(iPlayLockedCount) : string()) + ")";
		const bool_t bFamilyOpen = ImGui::TreeNodeEx(FamilyLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow);
		ImGui::SameLine();
		ImGui::BeginDisabled(!bActive || !bDrawable || !bPreviewReady || !bFamilyPreviewAdmitted);

		// 판단 3. ‘Play Family’에 선택 입력이 들어온 프레임에만 Try_PlayUnifiedAuthoringFamily을 호출한다.
		if (ImGui::SmallButton("Play Family"))
		{
			Try_PlayUnifiedAuthoringFamily(Document.strEffectAssetId, eFamily);
		}

		ImGui::EndDisabled();

		if (!bActive && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("Load this Effect before playing one Family.");
		}
		else if (!bFamilyPreviewAdmitted && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"Every Element in this Family is hidden or hard-locked by material/runtime admission. APPROXIMATE Elements remain playable for authoring only; Load/edit/Save remain available.");
		}

		if (bFamilyOpen)
		{
			ImGuiListClipper Clipper;
			Clipper.Begin(static_cast<int>(FamilyElements.size()), ImGui::GetTextLineHeightWithSpacing());

			while (Clipper.Step())
			{
				for (int iRow = Clipper.DisplayStart; iRow < Clipper.DisplayEnd; ++iRow)
				{
					const EFFECT_ELEMENT_DESC& Element = *FamilyElements[static_cast<size_t>(iRow)];
					const size_t iOrdinal = static_cast<size_t>(iRow) + 1u;
					ImGui::PushID(Element.strElementId.c_str());

					const string RowLabel = FriendlyAuthoringElementLabel(eFamily, iOrdinal, Element);
					ImGui::TextUnformatted(RowLabel.c_str());

					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip(
							"Stable Element: %s\nFamily Group: %s\n"
							"Start: %.3f s\nSlots: %s",
							Element.strElementId.c_str(),
							Element.strGroupId.empty() ? "(ungrouped)" : Element.strGroupId.c_str(),
							Element.Detail.Timing.fStartDelaySeconds,
							AuthoringElementResourceSlotSummary(Element).c_str());
					}

					ImGui::SameLine();
					ImGui::BeginDisabled(nullptr == pEditablePath);

					if (ImGui::SmallButton("Load"))
					{
						Try_LoadUnifiedElement(Cache, Element.strElementId);
					}

					ImGui::EndDisabled();

					if (nullptr == pEditablePath && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
					{
						ImGui::SetTooltip("%s", strEditableStatus.c_str());
					}

					ImGui::SameLine();

					const bool_t bElementPreviewAdmitted = Is_ElementPreviewAdmitted(Element);
					ImGui::BeginDisabled(!bActive || !bPreviewReady || !bElementPreviewAdmitted);

					if (ImGui::SmallButton("Solo"))
					{
						Try_SoloElement(Document.strEffectAssetId, Element.strElementId);
					}

					ImGui::EndDisabled();

					if (!bElementPreviewAdmitted && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
					{
						ImGui::SetTooltip(
							"Solo is play-locked because this Element is hidden or hard-locked by material/runtime admission. APPROXIMATE Elements remain playable for authoring only; Load/edit/Save remain available.");
					}

					if (!bActive && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
					{
						ImGui::SetTooltip("Load this Effect first; Solo never changes Current Effect.");
					}

					ImGui::PopID();
				}
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	if (!Document.ModelCues.empty())
	{
		const string ModelFamilyLabel = "Model / Summon (" + std::to_string(Document.ModelCues.size()) + ")";
		const bool_t bModelOpen = ImGui::TreeNodeEx(ModelFamilyLabel.c_str(), ImGuiTreeNodeFlags_OpenOnArrow);
		ImGui::SameLine();
		ImGui::BeginDisabled(!bActive || !bDrawable || !bPreviewReady);

		if (ImGui::SmallButton("Play Family##model-cues"))
		{
			Try_PlayUnifiedModelCues(Document.strEffectAssetId);
		}

		ImGui::EndDisabled();

		if (bModelOpen)
		{
			for (size_t iCue = 0u; iCue < Document.ModelCues.size(); ++iCue)
			{
				const EFFECT_MODEL_CUE_DESC& Cue = Document.ModelCues[iCue];
				ImGui::PushID(Cue.strCueId.c_str());

				const string RowLabel = FriendlyModelCueLabel(iCue + 1u, Cue);
				ImGui::TextUnformatted(RowLabel.c_str());

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("%s\n%s", Cue.strModelAssetId.c_str(), Cue.strClipName.c_str());
				}

				ImGui::SameLine();
				ImGui::BeginDisabled(nullptr == pEditablePath);

				if (ImGui::SmallButton("Load"))
				{
					Try_LoadUnifiedModelCue(Cache, Cue.strCueId);
				}

				ImGui::EndDisabled();

				if (nullptr == pEditablePath && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("%s", strEditableStatus.c_str());
				}

				ImGui::SameLine();
				ImGui::BeginDisabled(!bActive || !bPreviewReady);

				if (ImGui::SmallButton("Solo"))
				{
					Try_SoloModelCue(Document.strEffectAssetId, Cue.strCueId);
				}

				ImGui::EndDisabled();

				if (!bActive && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("Load this Effect first; Solo never changes Current Effect.");
				}

				ImGui::PopID();
			}

			ImGui::TreePop();
		}
	}

	ImGui::TreePop();
	ImGui::PopID();
}

// 호출 위치 · CEffect_Tool::Render_ResourceGrid
// Staged의 내용을 m_ResourceBrowser.VisibleResourceIndices로 이동해 보관한다. m_ResourceBrowser.iResourceCatalogRevision 값을 m_ResourceBrowser.iResourceViewRevision에 대응시켜 기록한다.
void CEffect_Tool::Rebuild_ResourceBrowserView(
	const EFFECT_RESOURCE_FILE_KIND eFileKind,
	const string& strFilter,
	const string& strDomainId,
	const string& strCategory,
	const string& strKindCategory)
{
	// 판단 1. 카탈로그 리비전·도메인과 자원 종류 필터가 동일하면 같은 뷰를 다시 계산하지 않는다. 달라졌을 때만 카탈로그의 해당 인덱스를 모은다.
	if (m_ResourceBrowser.iResourceViewRevision == m_ResourceBrowser.iResourceCatalogRevision &&
		m_ResourceBrowser.eResourceViewFileKind == eFileKind && m_ResourceBrowser.strResourceViewFilter == strFilter &&
		m_ResourceBrowser.strResourceViewDomainId == strDomainId &&
		m_ResourceBrowser.strResourceViewCategory == strCategory &&
		m_ResourceBrowser.strResourceViewKindCategory == strKindCategory)
	{
		return;
	}

	vector<size_t> Staged;
	Staged.reserve(m_ResourceBrowser.Catalog.size());

	for (size_t iEntry = 0u; iEntry < m_ResourceBrowser.Catalog.size(); ++iEntry)
	{
		const EFFECT_RESOURCE_CATALOG_ENTRY& Entry = m_ResourceBrowser.Catalog[iEntry];

		if (Entry.eFileKind != eFileKind || Entry.strDomainId != strDomainId ||
			!Contains_NoCase(Entry.strAssetId, strFilter) ||
			(EFFECT_RESOURCE_FILE_KIND::MODEL == eFileKind &&
			 !Matches_MeshShapeCategory(Entry.strAssetId, strKindCategory)) ||
			(EFFECT_RESOURCE_FILE_KIND::TEXTURE == eFileKind &&
			 !Matches_TextureKindCategory(Entry.strAssetId, strKindCategory)) ||
			(strCategory != "All" && Entry.strCategory != strCategory))
		{
			continue;
		}

		Staged.push_back(iEntry);
	}

	m_ResourceBrowser.VisibleResourceIndices = std::move(Staged);
	m_ResourceBrowser.iResourceViewRevision = m_ResourceBrowser.iResourceCatalogRevision;
	m_ResourceBrowser.eResourceViewFileKind = eFileKind;
	m_ResourceBrowser.strResourceViewFilter = strFilter;
	m_ResourceBrowser.strResourceViewDomainId = strDomainId;
	m_ResourceBrowser.strResourceViewCategory = strCategory;
	m_ResourceBrowser.strResourceViewKindCategory = strKindCategory;
}

// 직접 호출 · CEffect_Tool::Render_AnimationControls(Effect_Tool_Detail.cpp)
// pSpec가 null인 경우 또는 pSpec->pAssetName가 null인 경우 이 단계에서 반환한다. m_AnimationClipDisplayLabels에 보관한 항목을 비운다. 입력 pModel를 Collect_AnimationClipNames에 전달한다.
void CEffect_Tool::Refresh_AnimationClipLabels(const shared_ptr<Engine::CModel>& pModel, const bool_t bForce)
{
	const uint64_t iTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	const uint32_t iAnimationCount = nullptr == pModel ? 0u : pModel->Get_NumAnimations();

	if (!bForce && m_iAnimationClipLabelTargetGeneration == iTargetGeneration &&
		m_AnimationClipDisplayLabels.size() == iAnimationCount && m_AnimationClipSearchTokens.size() == iAnimationCount)
	{
		return;
	}

	m_iAnimationClipLabelTargetGeneration = iTargetGeneration;
	m_AnimationClipDisplayLabels.clear();
	m_AnimationClipDisplayLabels.reserve(iAnimationCount);
	m_AnimationClipSearchTokens.clear();
	m_AnimationClipSearchTokens.reserve(iAnimationCount);

	for (uint32_t iAnimation = 0u; iAnimation < iAnimationCount; ++iAnimation)
	{
		const char* pName = pModel->Get_AnimationName(iAnimation);

		m_AnimationClipDisplayLabels.emplace_back(nullptr == pName ? "Invalid" : pName);
		m_AnimationClipSearchTokens.emplace_back(nullptr == pName ? "Invalid" : pName);
	}

	if (CAnimationTargetService::Resolve_AssetName() == VALTAN_ANIMATION_ASSET_NAME)
	{
		BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT Bindings;
		string BindingStatus;

		if (!CValtanPatternAnimationBindingDocument::Load(
				"Valtan",
				"BOSS_VALTAN",
				Collect_AnimationClipNames(pModel),
				Bindings,
				BindingStatus))
		{
			m_strAnimationClipLabelStatus = "Valtan labels preserved raw clip names: " + BindingStatus;
			return;
		}

		unordered_map<string, vector<string>> ActionsByClip;

		for (const BOSS_PATTERN_ANIMATION_BINDING& Binding : Bindings.Bindings)
		{
			for (const string& ClipName : Binding.Clips)
			{
				ActionsByClip[ClipName].push_back(Binding.strActionId);
			}
		}

		size_t iLabeledClipCount = 0u;

		for (uint32_t iAnimation = 0u; iAnimation < iAnimationCount; ++iAnimation)
		{
			const char_t* pName = pModel->Get_AnimationName(iAnimation);

			if (nullptr == pName)
			{
				continue;
			}

			const auto Actions = ActionsByClip.find(pName);

			// 판단 1. ActionsByClip의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (Actions == ActionsByClip.end() || Actions->second.empty())
			{
				continue;
			}

			const vector<string>& ClipActions = Actions->second;
			string Label = "[Valtan] " + ClipActions.front();

			if (ClipActions.size() > 1u)
			{
				Label += " (+" + std::to_string(ClipActions.size() - 1u) + ")";
			}

			Label += " | ";
			Label += pName;
			m_AnimationClipDisplayLabels[iAnimation] = std::move(Label);
			string SearchTokens = pName;

			for (const string& Action : ClipActions)
			{
				SearchTokens += " " + Action;
			}

			m_AnimationClipSearchTokens[iAnimation] = std::move(SearchTokens);
			++iLabeledClipCount;
		}

		m_strAnimationClipLabelStatus =
			"Valtan: " + std::to_string(iLabeledClipCount) + " clips labeled from pattern action bindings.";
		return;
	}

	const CHARACTER_SPEC* pSpec = Resolve_CurrentTargetSpec();

	if (nullptr == pSpec || nullptr == pSpec->pAssetName)
	{
		m_strAnimationClipLabelStatus = "No playable-class skill binding owns the selected model.";
		return;
	}

	string CatalogStatus;

	if (!Ensure_PlayerSkillCatalog(CatalogStatus))
	{
		m_strAnimationClipLabelStatus = "PlayerSkills label load failed: " + CatalogStatus;
		return;
	}

	const vector<PLAYER_SKILL_DEFINITION>& Skills = CPlayerSkillCatalog::Get_Skills();
	ANIMATION_SKILL_BINDING_DOCUMENT Bindings;
	string BindingStatus;

	if (!CAnimationSkillBindingDocument::Load(
			pSpec->pAssetName,
			pSpec->eCharacterClass,
			Skills,
			Collect_AnimationClipNames(pModel),
			Bindings,
			BindingStatus))
	{
		m_strAnimationClipLabelStatus = "Skill binding labels preserved raw clip names: " + BindingStatus;
		return;
	}

	size_t iLabeledClipCount = 0u;

	for (const ANIMATION_SKILL_BINDING& Binding : Bindings.Bindings)
	{
		auto Skill = Skills.begin();

		for (; Skill != Skills.end(); ++Skill)
		{
			const auto& Candidate = *Skill;

			if (Candidate.eCharacterClass == pSpec->eCharacterClass && Candidate.iSkillId == Binding.iSkillId)
			{
				break;
			}
		}

		// 판단 2. Skills의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (Skill == Skills.end())
		{
			continue;
		}

		vector<ANIMATION_SKILL_CLIP> BoundClips;

		for (const ANIMATION_SKILL_STAGE& Stage : Binding.Stages)
		{
			BoundClips.insert(BoundClips.end(), Stage.Clips.begin(), Stage.Clips.end());
		}

		for (size_t iClip = 0u; iClip < BoundClips.size(); ++iClip)
		{
			const ANIMATION_SKILL_CLIP& Clip = BoundClips[iClip];

			for (uint32_t iAnimation = 0u; iAnimation < iAnimationCount; ++iAnimation)
			{
				const char* pName = pModel->Get_AnimationName(iAnimation);

				// 판단 3. 이번 순회가 찾는 이름은 pName다. Clip.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (nullptr == pName || Clip.strClipName != pName)
				{
					continue;
				}

				string Label = "[" + Skill->strInputSlot + "] " + Skill->strDisplayName;

				if (BoundClips.size() > 1u)
				{
					Label += " " + std::to_string(iClip + 1u) + "/" + std::to_string(BoundClips.size());
				}

				Label += " | " + Clip.strClipName;
				m_AnimationClipDisplayLabels[iAnimation] = std::move(Label);
				m_AnimationClipSearchTokens[iAnimation] = m_AnimationClipDisplayLabels[iAnimation];
				++iLabeledClipCount;
				break;
			}
		}
	}

	m_strAnimationClipLabelStatus = string(pSpec->pAssetName) + ": " + std::to_string(iLabeledClipCount) +
									" skill-bound clips labeled from Authored bindings.";
}

NS_END

NS_BEGIN(EffectToolDetail)

// 직접 호출 · CEffect_Tool::Render_ResourceSlots
// eKind의 Client::EFFECT_ELEMENT_KIND::MESH 분기는 "Standalone Mesh"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* Kind_Label(const Client::EFFECT_ELEMENT_KIND eKind)
{
	// 판단 1. eKind의 각 값에 대응하는 문자열을 여기서 선택한다. Client::EFFECT_ELEMENT_KIND::MESH에는 "Standalone Mesh"이
	// 대응한다.
	switch (eKind)
	{
	case Client::EFFECT_ELEMENT_KIND::MESH:
		return "Standalone Mesh";
	case Client::EFFECT_ELEMENT_KIND::SPRITE:
		return "Standalone Sprite";
	case Client::EFFECT_ELEMENT_KIND::PARTICLE:
		return "Cascade Particle";
	case Client::EFFECT_ELEMENT_KIND::DECAL:
		return "Decal";
	case Client::EFFECT_ELEMENT_KIND::TRAIL:
		return "Trail";
	case Client::EFFECT_ELEMENT_KIND::LIGHT:
		return "Light";
	case Client::EFFECT_ELEMENT_KIND::SCREEN_POST:
		return "Screen Post";
	case Client::EFFECT_ELEMENT_KIND::END:
	default:
		return "Invalid";
	}
}

// 호출 위치 · EffectToolDetail::FriendlyAuthoringElementLabel
// eFamily를 Client의 Get_EffectToolAuthoringFamilyLabel에 넘겨 그 결과를 반환한다.
const char* AuthoringFamily_Label(const Client::EFFECT_AUTHORING_FAMILY eFamily)
{
	return Client::Get_EffectToolAuthoringFamilyLabel(eFamily);
}

// eFamily의 Client::EFFECT_AUTHORING_FAMILY::MESH 분기는 Client::EFFECT_ELEMENT_KIND::MESH로 대응한다. 별도 분기가 없는 값은 Client::EFFECT_ELEMENT_KIND::END를 반환한다.
Client::EFFECT_ELEMENT_KIND AuthoringFamily_Kind(const Client::EFFECT_AUTHORING_FAMILY eFamily)
{
	switch (eFamily)
	{
	case Client::EFFECT_AUTHORING_FAMILY::MESH:
		return Client::EFFECT_ELEMENT_KIND::MESH;
	case Client::EFFECT_AUTHORING_FAMILY::SPRITE:
		return Client::EFFECT_ELEMENT_KIND::SPRITE;
	case Client::EFFECT_AUTHORING_FAMILY::MESH_PARTICLE:
	case Client::EFFECT_AUTHORING_FAMILY::SPRITE_PARTICLE:
		return Client::EFFECT_ELEMENT_KIND::PARTICLE;
	case Client::EFFECT_AUTHORING_FAMILY::LOCAL_DECAL:
		return Client::EFFECT_ELEMENT_KIND::DECAL;
	case Client::EFFECT_AUTHORING_FAMILY::TRAIL_RIBBON:
		return Client::EFFECT_ELEMENT_KIND::TRAIL;
	case Client::EFFECT_AUTHORING_FAMILY::PRESENTATION_LIGHT:
		return Client::EFFECT_ELEMENT_KIND::LIGHT;
	case Client::EFFECT_AUTHORING_FAMILY::PRESENTATION_SCREEN_POST:
		return Client::EFFECT_ELEMENT_KIND::SCREEN_POST;
	case Client::EFFECT_AUTHORING_FAMILY::END:
	default:
		return Client::EFFECT_ELEMENT_KIND::END;
	}
}

// 메시부터 트레일 리본까지 직접 생성이 허용된 저작 계열 범위인지 검사한다.
bool_t AuthoringFamily_CanCreate(const Client::EFFECT_AUTHORING_FAMILY eFamily)
{
	return eFamily >= Client::EFFECT_AUTHORING_FAMILY::MESH && eFamily <= Client::EFFECT_AUTHORING_FAMILY::TRAIL_RIBBON;
}

// eFamily 값이 Client::EFFECT_AUTHORING_FAMILY::MESH와 같은 경우 또는 eFamily 값이 Client::EFFECT_AUTHORING_FAMILY::MESH_PARTICLE와 같은 경우 true를 반환한다.
bool_t AuthoringFamily_RequiresMesh(const Client::EFFECT_AUTHORING_FAMILY eFamily)
{
	return eFamily == Client::EFFECT_AUTHORING_FAMILY::MESH ||
		   eFamily == Client::EFFECT_AUTHORING_FAMILY::MESH_PARTICLE;
}

// 직접 호출 · CEffect_Tool::Initialize_NewElementIdentity(Effect_Tool_Editing.cpp)
// eFamily의 Client::EFFECT_AUTHORING_FAMILY::MESH 분기는 "mesh"로 대응한다. 별도 분기가 없는 값은 "element"를 반환한다.
const char* AuthoringFamily_ElementPrefix(const Client::EFFECT_AUTHORING_FAMILY eFamily)
{
	// 판단 1. eFamily의 각 값에 대응하는 문자열을 여기서 선택한다. Client::EFFECT_AUTHORING_FAMILY::MESH에는 "mesh"이 대응한다.
	switch (eFamily)
	{
	case Client::EFFECT_AUTHORING_FAMILY::MESH:
		return "mesh";
	case Client::EFFECT_AUTHORING_FAMILY::SPRITE:
		return "sprite";
	case Client::EFFECT_AUTHORING_FAMILY::MESH_PARTICLE:
		return "mesh_particle";
	case Client::EFFECT_AUTHORING_FAMILY::SPRITE_PARTICLE:
		return "sprite_particle";
	case Client::EFFECT_AUTHORING_FAMILY::LOCAL_DECAL:
		return "local_decal";
	case Client::EFFECT_AUTHORING_FAMILY::TRAIL_RIBBON:
		return "trail_ribbon";
	case Client::EFFECT_AUTHORING_FAMILY::PRESENTATION_LIGHT:
		return "presentation_light";
	case Client::EFFECT_AUTHORING_FAMILY::PRESENTATION_SCREEN_POST:
		return "presentation_screen_post";
	case Client::EFFECT_AUTHORING_FAMILY::END:
	default:
		return "element";
	}
}

Client::EFFECT_AUTHORING_FAMILY Resolve_AuthoringFamily(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Client::Resolve_EffectToolAuthoringFamily(Element);
}

bool_t Can_EditElementFollowAttachment(const Client::EFFECT_ELEMENT_DESC& Element)
{
	// 판단 1. 독립 수동 모듈만 편집 대상으로 추가한다. 복원 문서의 source 계약은 그대로 잠근다.
	if (Client::Is_ManualParticleElement(Element))
	{
		return true;
	}

	// 판단 2. 기존 Trail/native Sprite Particle 편집 범위는 유지한다. 새로 허용하는
	// generic Mesh/Sprite/Mesh Particle/Decal은 source 좌표계와 carrier 소유를 침범하지 않는다.
	if (Element.eKind == Client::EFFECT_ELEMENT_KIND::TRAIL ||
		(Resolve_AuthoringFamily(Element) == Client::EFFECT_AUTHORING_FAMILY::SPRITE_PARTICLE &&
		 !Element.SourceRecipe.bEnabled && Element.RuntimeCarrier.Is_Empty()))
	{
		return true;
	}

	const bool_t bGenericKind =
		Element.eKind == Client::EFFECT_ELEMENT_KIND::MESH || Element.eKind == Client::EFFECT_ELEMENT_KIND::SPRITE ||
		Element.eKind == Client::EFFECT_ELEMENT_KIND::PARTICLE || Element.eKind == Client::EFFECT_ELEMENT_KIND::DECAL;

	return bGenericKind && Is_DirectHandAuthoredElement(Element) && !Element.SourceTransformTrack.has_value() &&
		   Element.RuntimeCarrier.Is_Empty() && !Element.TransformInheritance.bEnabled &&
		   Element.Renderer.eType == Client::EFFECT_RENDERER_TYPE::END &&
		   Element.Material.strTemplateId == Client::EFFECT_STANDARD_MATERIAL_TEMPLATE_ID &&
		   !Element.Material.Execution.bFailClosed && !Element.Material.Execution.bAuthoringApproximate &&
		   ((Element.eKind != Client::EFFECT_ELEMENT_KIND::MESH &&
			 Resolve_AuthoringFamily(Element) != Client::EFFECT_AUTHORING_FAMILY::MESH_PARTICLE) ||
			(!Element.Detail.Mesh.bUseModelMaterial && Element.Detail.Mesh.SourceMaterialSlots.empty()));
}

// 직접 호출 · CEffect_Tool::Render_KindDetail(Effect_Tool_MaterialDetail.cpp)
// 열거값을 Client::EFFECT_SCREEN_POST_PROFILE::RGB_NOISE_RECONSTRUCTED_V1 → "RGB Noise (Reconstructed v1)", Client::EFFECT_SCREEN_POST_PROFILE::ZOOM_BLUR_RECONSTRUCTED_V1 → "Zoom Blur (Reconstructed v1)" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char_t* ScreenPostProfile_Label(const Client::EFFECT_SCREEN_POST_PROFILE eProfile)
{
	switch (eProfile)
	{
	case Client::EFFECT_SCREEN_POST_PROFILE::RGB_NOISE_RECONSTRUCTED_V1:
		return "RGB Noise (Reconstructed v1)";
	case Client::EFFECT_SCREEN_POST_PROFILE::ZOOM_BLUR_RECONSTRUCTED_V1:
		return "Zoom Blur (Reconstructed v1)";
	case Client::EFFECT_SCREEN_POST_PROFILE::CHROMATIC_ABERRATION_RECONSTRUCTED_V1:
		return "Chromatic Aberration (Reconstructed v1)";
	case Client::EFFECT_SCREEN_POST_PROFILE::FILM_NOISE_RECONSTRUCTED_V1:
		return "Film Noise (Reconstructed v1)";
	case Client::EFFECT_SCREEN_POST_PROFILE::MOTION_BLUR_RECONSTRUCTED_V1:
		return "Motion Blur (Native)";
	case Client::EFFECT_SCREEN_POST_PROFILE::SCENE_CAPTURE_CUBE_V1:
		return "Captured Scene to Cube (Live Background)";
	case Client::EFFECT_SCREEN_POST_PROFILE::SCENE_COLLAPSE_CAPTURE_V1:
		return "Scene Image Collapse (Capture)";
	case Client::EFFECT_SCREEN_POST_PROFILE::END:
	default:
		return "Unresolved";
	}
}

// Document.Elements의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
static bool Matches_ElementMaterial(const Client::EFFECT_ELEMENT_DESC& Element)
{
	return Client::Get_EffectAuthoringFidelity(Element.Material.Execution) ==
		   Client::EFFECT_AUTHORING_FIDELITY::APPROXIMATE;
}

bool_t HasAuthoringApproximate(const Client::EFFECT_DOCUMENT_DESC& Document)
{
	return std::any_of(Document.Elements.begin(), Document.Elements.end(), Matches_ElementMaterial);
}

// Client::Get_EffectAuthoringFidelity에 Element.Material.Execution를 인자로 전달한다.
string FriendlyAuthoringElementLabel(
	const Client::EFFECT_AUTHORING_FAMILY eFamily, const size_t iOrdinal, const Client::EFFECT_ELEMENT_DESC& Element)
{
	ostringstream Label;
	Label << AuthoringFamily_Label(eFamily) << ' ';

	if (iOrdinal < 10u)
	{
		Label << '0';
	}

	Label << iOrdinal << " | " << PrimaryAuthoringResourceLeaf(Element) << " | t+" << std::fixed << std::setprecision(3)
		  << Element.Detail.Timing.fStartDelaySeconds << 's';

	if (Element.strSourceNode.starts_with("valtan.source."))
	{
		Label << " [SOURCE]";
	}
	else if (Element.strSourceNode.starts_with("project-authored:"))
	{
		Label << " [PROJECT]";
	}

	const Client::EFFECT_AUTHORING_FIDELITY eFidelity = Client::Get_EffectAuthoringFidelity(Element.Material.Execution);

	if (eFidelity == Client::EFFECT_AUTHORING_FIDELITY::APPROXIMATE)
	{
		Label << " [APPROXIMATE]";
	}
	else if (eFidelity == Client::EFFECT_AUTHORING_FIDELITY::PROJECT_TUNED_APPROX)
	{
		Label << " [PROJECT_TUNED_APPROX]";
	}

	return Label.str();
}

// 메시 형상 슬롯은 메시가 필요한 계열에만 허용하고 이외 슬롯은 공통 선택 규칙을 따른다.
bool_t AuthoringFamily_AllowsSlot(const Client::EFFECT_AUTHORING_FAMILY eFamily, const string_view strSlotId)
{
	return strSlotId != Client::EFFECT_MESH_SHAPE_SLOT_ID || AuthoringFamily_RequiresMesh(eFamily);
}

// eSlot의 Client::EFFECT_RESOURCE_SLOT::MESH_MODEL 분기는 "Mesh"로 대응한다. 별도 분기가 없는 값은 "Invalid"를 반환한다.
const char* Slot_Label(const Client::EFFECT_RESOURCE_SLOT eSlot)
{
	switch (eSlot)
	{
	case Client::EFFECT_RESOURCE_SLOT::MESH_MODEL:
		return "Mesh";
	case Client::EFFECT_RESOURCE_SLOT::BASE_TEXTURE:
		return "Base";
	case Client::EFFECT_RESOURCE_SLOT::NOISE_TEXTURE:
		return "Noise";
	case Client::EFFECT_RESOURCE_SLOT::MASK_TEXTURE:
		return "Mask";
	case Client::EFFECT_RESOURCE_SLOT::EMISSIVE_TEXTURE:
		return "Emissive";
	case Client::EFFECT_RESOURCE_SLOT::DISSOLVE_TEXTURE:
		return "Dissolve";
	case Client::EFFECT_RESOURCE_SLOT::BASE2_TEXTURE:
		return "Base 2";
	case Client::EFFECT_RESOURCE_SLOT::MASK2_TEXTURE:
		return "Mask 2";
	case Client::EFFECT_RESOURCE_SLOT::NOISE2_TEXTURE:
		return "Noise 2";
	case Client::EFFECT_RESOURCE_SLOT::END:
	default:
		return "Invalid";
	}
}

// 원본 재질 상태 열거값을 도구 표시용 문자열로 바꾼다. END나 정의되지 않은 값은 INVALID로 표시한다.
const char* SourceMaterialStatus_Label(const Client::EFFECT_SOURCE_MATERIAL_STATUS eStatus)
{
	using Client::EFFECT_SOURCE_MATERIAL_STATUS;

	switch (eStatus)
	{
	case EFFECT_SOURCE_MATERIAL_STATUS::SOURCE_EXACT:
		return "SOURCE_EXACT";
	case EFFECT_SOURCE_MATERIAL_STATUS::RUNTIME_EXACT:
		return "RUNTIME_EXACT";
	case EFFECT_SOURCE_MATERIAL_STATUS::RECONSTRUCTED_PROFILE:
		return "RECONSTRUCTED_PROFILE";
	case EFFECT_SOURCE_MATERIAL_STATUS::UNSUPPORTED:
		return "UNSUPPORTED";
	case EFFECT_SOURCE_MATERIAL_STATUS::MISSING_RESOURCE:
		return "MISSING_RESOURCE";
	case EFFECT_SOURCE_MATERIAL_STATUS::END:
	default:
		return "INVALID";
	}
}

// Filter가 비어 있는 경우 true를 반환한다. Filter에 empty를 전달한다.
static bool Equal_IgnoreCase(const char Left, const char Right)
{
	return std::tolower(static_cast<unsigned char>(Left)) == std::tolower(static_cast<unsigned char>(Right));
}

bool Contains_NoCase(const string& Value, const string_view Filter)
{
	if (Filter.empty())
	{
		return true;
	}

	return Value.end() != std::search(Value.begin(), Value.end(), Filter.begin(), Filter.end(), Equal_IgnoreCase);
}

static bool Contains_AssetToken(const string& strAssetId, const initializer_list<string_view> Tokens)
{
	// 판단 1. Tokens의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& Token : Tokens)
	{
		if (Contains_NoCase(strAssetId, Token))
		{
			return true;
		}
	}

	return false;
}

bool Matches_MeshShapeCategory(const string& strAssetId, const string_view strCategory)
{
	// 판단 1. 카테고리 필터가 비거나 All이면 모두 허용한다. 선택한 카테고리가 있으면 메시 형상 분류를 대조한다.
	if (strCategory.empty() || "All" == strCategory)
	{
		return true;
	}

	if ("Ring / Torus / Circle" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"ring", "torus", "circle"});
	}

	if ("Slash / Trail / Plane" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"slash", "swing", "sword", "trail", "plane"});
	}

	if ("Crack / Broken" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"crack", "broken"});
	}

	if ("Sphere / Hemisphere" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"sphere", "hemisphere"});
	}

	if ("Cylinder / Cone" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"cylinder", "cone"});
	}

	if ("Helix" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"helix"});
	}

	if ("Box / Cube / Square" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"box", "cube", "square"});
	}

	if ("Wave / Aurora / Electric" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"wave", "aurora", "electric"});
	}

	if ("Other" == strCategory)
	{
		return !Contains_AssetToken(strAssetId, {"ring",     "torus",  "circle",  "slash",  "swing",  "sword",
												 "trail",    "plane",  "crack",   "broken", "sphere", "hemisphere",
												 "cylinder", "cone",   "helix",   "box",    "cube",   "square",
												 "wave",     "aurora", "electric"});
	}

	return true;
}

// Effect DDS filenames follow fx_<bucket>_<kind>_<index>[_variant]. The
// bucket letter only mirrors the source package folder, so the kind token
// is the only part that says what the texture is for. Tokens that also
// appear inside unrelated words are anchored with the separator.
bool Matches_TextureKindCategory(const string& strAssetId, const string_view strCategory)
{
	// 판단 1. 카테고리 선택이 비거나 All이면 모든 텍스처를 허용하고 나머지는 텍스처 종류와 필터를 대조한다.
	if (strCategory.empty() || "All" == strCategory)
	{
		return true;
	}

	if ("Base / Sprite" == strCategory)
	{
		return Contains_AssetToken(
			strAssetId,
			{"atypical", "glow", "shine", "star", "_hit", "spatter", "fragment", "stoneparts", "aura"});
	}

	if ("Noise / Distortion" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"noise", "flow", "turbulence"});
	}

	if ("Normal / Bump" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"normal", "_n.", "_n_"});
	}

	if ("Decal / Ground" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"decal", "grid", "symbol", "sector"});
	}

	if ("Ring / Shockwave" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"ring", "wave"});
	}

	if ("Trail / Beam" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"trail", "_line", "auraline", "thunder", "electric", "electile"});
	}

	if ("Cloud / Smoke / Fire" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"cloud", "smoke", "fire", "fogsheet"});
	}

	if ("Fluid / Water" == strCategory)
	{
		return Contains_AssetToken(strAssetId, {"fluid", "liquid", "water", "softriver", "_ice"});
	}

	if ("Other" == strCategory)
	{
		return !Contains_AssetToken(
			strAssetId,
			{"atypical", "glow",  "shine",      "star",     "_hit",  "spatter",  "fragment", "stoneparts", "aura",
			 "noise",    "flow",  "turbulence", "normal",   "_n.",   "_n_",      "decal",    "grid",       "symbol",
			 "sector",   "ring",  "wave",       "trail",    "_line", "auraline", "thunder",  "electric",   "electile",
			 "cloud",    "smoke", "fire",       "fogsheet", "fluid", "liquid",   "water",    "softriver",  "_ice"});
	}

	return true;
}

// 영문 대문자를 소문자로 바꿔 이름의 대소문자 차이 없이 비교할 수 있게 한다.
static char Lowercase_Character(const char Value)
{
	return static_cast<char>(std::tolower(static_cast<unsigned char>(Value)));
}

string Lower_Ascii(const string_view Value)
{
	string Result(Value);
	std::transform(Result.begin(), Result.end(), Result.begin(), Lowercase_Character);

	return Result;
}

// 리소스 바인딩 경로의 확장자를 소문자로 표준화해 도구에서 처리할 파일 종류를 구분한다.
Client::EFFECT_RESOURCE_FILE_KIND Resource_FileKind(const Client::EFFECT_RESOURCE_BINDING_DESC& Binding)
{
	const string Extension = Lower_Ascii(std::filesystem::path(Binding.strAssetId).extension().string());

	return Extension == ".wmodel" ? Client::EFFECT_RESOURCE_FILE_KIND::MODEL
								  : Client::EFFECT_RESOURCE_FILE_KIND::TEXTURE;
}

// 요소 종류와 슬롯 조합을 확인해 해당 이펙트에 바인딩할 수 있는 자원 슬롯인지 판정한다.
bool Slot_Allowed(const Client::EFFECT_ELEMENT_KIND eKind, const Client::EFFECT_RESOURCE_SLOT eSlot)
{
	if (Client::EFFECT_ELEMENT_KIND::LIGHT == eKind || Client::EFFECT_ELEMENT_KIND::SCREEN_POST == eKind)
	{
		return false;
	}

	if (Client::EFFECT_RESOURCE_SLOT::MESH_MODEL == eSlot)
	{
		return Client::EFFECT_ELEMENT_KIND::MESH == eKind || Client::EFFECT_ELEMENT_KIND::PARTICLE == eKind;
	}

	return eKind < Client::EFFECT_ELEMENT_KIND::END && eSlot >= Client::EFFECT_RESOURCE_SLOT::BASE_TEXTURE &&
		   eSlot <= Client::EFFECT_RESOURCE_SLOT::DISSOLVE_TEXTURE;
}

// 메시 모델 슬롯에는 모델 파일을, 다른 슬롯에는 텍스처 파일을 선택하도록 파일 종류를 반환한다.
Client::EFFECT_RESOURCE_FILE_KIND Slot_FileKind(const Client::EFFECT_RESOURCE_SLOT eSlot)
{
	return Client::EFFECT_RESOURCE_SLOT::MESH_MODEL == eSlot ? Client::EFFECT_RESOURCE_FILE_KIND::MODEL
															 : Client::EFFECT_RESOURCE_FILE_KIND::TEXTURE;
}

// 메시 요소는 형상 슬롯을, 다른 요소는 표준 재질의 첫 입력 슬롯을 기본 선택으로 사용한다.
string Default_SlotId(const Client::EFFECT_ELEMENT_KIND eKind)
{
	return Client::EFFECT_ELEMENT_KIND::MESH == eKind
			   ? string(Client::EFFECT_MESH_SHAPE_SLOT_ID)
			   : string(Client::EFFECT_STANDARD_MATERIAL_INPUTS.front().strSlotId);
}

// 호출 위치 · EffectToolDetail::Slot_Allowed
// Element.ResourceBindings에서 strSlotId 값이 strSlotId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::EFFECT_RESOURCE_BINDING_DESC* Find_Binding(
	const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId)
{
	const auto Iterator =
		ranges::find(Element.ResourceBindings, strSlotId, &Client::EFFECT_RESOURCE_BINDING_DESC::strSlotId);

	return Iterator == Element.ResourceBindings.end() ? nullptr : &*Iterator;
}

// 입력 strSlotId와 Element.Material.strTemplateId를 Client::Find_EffectMaterialInput에 전달한다.
bool Slot_Allowed(const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId)
{
	if (Client::EFFECT_ELEMENT_KIND::LIGHT == Element.eKind ||
		Client::EFFECT_ELEMENT_KIND::SCREEN_POST == Element.eKind)
	{
		return false;
	}

	// 판단 1. 메시 모양 슬롯은 해당 요소에서 사용하는 모델을 가리킨다. 나머지는 실제 리소스 바인딩 또는 재질 입력에 선언된 슬롯만 열어 준다.
	if (strSlotId == Client::EFFECT_MESH_SHAPE_SLOT_ID)
	{
		return Client::EFFECT_ELEMENT_KIND::MESH == Element.eKind ||
			   Client::EFFECT_ELEMENT_KIND::PARTICLE == Element.eKind;
	}

	if (nullptr != Find_Binding(Element, strSlotId))
	{
		return true;
	}

	return nullptr != Client::Find_EffectMaterialInput(Element.Material.strTemplateId, strSlotId);
}

// Element.strSourceNode의 접두사를 "authored-copy:"와 비교해 문자열을 분류한다.
bool Is_DirectHandAuthoredElement(const Client::EFFECT_ELEMENT_DESC& Element)
{
	const bool_t bDirectHandAuthored =
		Element.strSourceNode.empty() || Element.strSourceNode.starts_with("authored-copy:");

	return bDirectHandAuthored && !Element.SourceRecipe.bEnabled && !Element.SourcePresentation.bEnabled &&
		   !Element.Material.SourceMaterial.bEnabled && Element.Material.strSourceMaterialPath.empty() &&
		   !Element.Material.Execution.bEnabled;
}

// eType, strTemplateId 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool Is_GenericLinearRevealCarrier(const Client::EFFECT_ELEMENT_DESC& Element)
{
	const bool_t bSpriteCarrier = Element.eKind == Client::EFFECT_ELEMENT_KIND::SPRITE ||
								  (Element.eKind == Client::EFFECT_ELEMENT_KIND::PARTICLE &&
								   nullptr == Find_Binding(Element, Client::EFFECT_MESH_SHAPE_SLOT_ID));

	return bSpriteCarrier && Is_DirectHandAuthoredElement(Element) &&
		   Element.Renderer.eType == Client::EFFECT_RENDERER_TYPE::END &&
		   Element.Material.strTemplateId == Client::EFFECT_STANDARD_MATERIAL_TEMPLATE_ID &&
		   !Element.Material.Execution.bFailClosed && !Element.Material.Execution.bAuthoringApproximate &&
		   Element.Material.eRenderProfile != Client::EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE;
}

bool Is_OptionalHandAuthoredResourceSlot(const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId)
{
	// 수동 source 모듈을 가진 입자도 표준 표면의 선택 texture는 제거할 수 있다.
	// 원본/typed 재질의 선언 lane과 필수 base·mesh는 기존 보호 경계를 유지한다.
	const bool_t bManualStandardSurface =
		Client::Is_ManualParticleElement(Element) &&
		Element.Material.strTemplateId == Client::EFFECT_STANDARD_MATERIAL_TEMPLATE_ID &&
		!Element.Material.SourceMaterial.bEnabled && !Element.Material.Execution.bEnabled;

	if (strSlotId == Client::EFFECT_MESH_SHAPE_SLOT_ID || strSlotId == "base" ||
		(!Is_DirectHandAuthoredElement(Element) && !bManualStandardSurface))
	{
		return false;
	}

	return nullptr != Client::Find_EffectMaterialInput(Element.Material.strTemplateId, strSlotId);
}

// pInput가 null인 경우 Client::EFFECT_RESOURCE_FILE_KIND::END를 반환한다. 그 밖에는 pInput->eAllowedResourceKind를 반환한다.
Client::EFFECT_RESOURCE_FILE_KIND Slot_FileKind(const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId)
{
	if (strSlotId == Client::EFFECT_MESH_SHAPE_SLOT_ID)
	{
		return Client::EFFECT_RESOURCE_FILE_KIND::MODEL;
	}

	if (const Client::EFFECT_RESOURCE_BINDING_DESC* pBinding = Find_Binding(Element, strSlotId))
	{
		return Resource_FileKind(*pBinding);
	}

	const Client::EFFECT_MATERIAL_INPUT_SLOT_DESC* pInput =
		Client::Find_EffectMaterialInput(Element.Material.strTemplateId, strSlotId);

	return nullptr == pInput ? Client::EFFECT_RESOURCE_FILE_KIND::END : pInput->eAllowedResourceKind;
}

// pInput가 null인 경우 string(strSlotId) : std:를 반환한다. 그 밖에는 string(pInput->strDisplayName)를 반환한다.
string Slot_Label(const Client::EFFECT_ELEMENT_DESC& Element, const string_view strSlotId)
{
	if (strSlotId == Client::EFFECT_MESH_SHAPE_SLOT_ID)
	{
		return "Mesh Shape";
	}

	const Client::EFFECT_MATERIAL_INPUT_SLOT_DESC* pInput =
		Client::Find_EffectMaterialInput(Element.Material.strTemplateId, strSlotId);

	return nullptr == pInput ? string(strSlotId) : string(pInput->strDisplayName);
}

// pDestination가 null인 경우 또는 0u 값이 iCapacity와 같은 경우 이 단계에서 반환한다.
void Copy_Buffer(char* pDestination, const size_t iCapacity, const string& Source)
{
	if (nullptr == pDestination || 0u == iCapacity)
	{
		return;
	}

	const size_t Count = (std::min)(iCapacity - 1u, Source.size());
	std::memcpy(pDestination, Source.data(), Count);
	pDestination[Count] = '\0';
}

NS_END
