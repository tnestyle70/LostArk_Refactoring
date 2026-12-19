// Animation 자원의 선택과 clip 교체·이동·되돌림 후보를 발탄 저작 문서의 typed 편집 명령에 연결한다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "ValtanActionWorkbench.h"
#include "ValtanActionWorkbench_EditSupport.h"
#include "AnimationTargetService.h"
#include "Model.h"
#include "ClientDeveloperTools.h"
#include "Profiler.h"
#include "GameInstance.h"
#include "ValtanBossTool.h"
#include <cctype>
#include <numeric>

using namespace Client::ValtanWorkbenchDetail;

NS_BEGIN(Client::ValtanWorkbenchDetail)
string ClipReplacementRole(const string& clip)
{
	const string normalized = Lower(clip);

	// 판단 1. 클립 이름의 시작·반복·끝 표기는 교체 시 지켜야 할 재생 역할이다. 같은 모델의 클립이라도 유지 구간을
	// 시작 구간으로 해석하지 않게 구분한다.
	if (string::npos != normalized.find("_start"))
	{
		return "start";
	}

	if (string::npos != normalized.find("_loop"))
	{
		return "loop";
	}

	if (string::npos != normalized.find("_end"))
	{
		return "end";
	}

	return {};
}

bool_t IsRoleAwareHoldReplacementChain(const vector<string>& Roles)
{
	// 판단 1. 시작·유지·후속 역할의 순서가 유지 구간 대체를 허용하는 시퀀스인지 확인한다.
	if (Roles.size() < 3u || "start" != Roles.front())
	{
		return false;
	}

	size_t iRole = 1u;
	const size_t iLoopBegin = iRole;

	while (iRole < Roles.size() && "loop" == Roles[iRole])
	{
		++iRole;
	}

	if (iRole == iLoopBegin || iRole >= Roles.size() || "end" != Roles[iRole])
	{
		return false;
	}

	++iRole;

	return std::all_of(
		Roles.begin() + static_cast<ptrdiff_t>(iRole),
		Roles.end(),
		[](const string& Role)
		{
			return Role.empty();
		});
}

bool_t FitCompositionSequenceCutsToStage(
	const vector<uint32_t>& RequestedCutsMs,
	const vector<string>& Roles,
	const uint32_t iStageDurationMs,
	vector<uint32_t>& OutFittedCutsMs,
	string& Status)
{
	// 판단 1. 여러 원본 애니메이션 구간이 대상 단계 길이에 들어오도록 각 컷 시간을 맞춘다.
	OutFittedCutsMs = RequestedCutsMs;

	const uint64_t iRequestedTotalMs = std::accumulate(RequestedCutsMs.begin(), RequestedCutsMs.end(), uint64_t{0u});

	if (iRequestedTotalMs <= iStageDurationMs)
	{
		return true;
	}

	if (RequestedCutsMs.size() != Roles.size() || !IsRoleAwareHoldReplacementChain(Roles))
	{
		Status =
			"Replace rejected: this Sequence requires " + std::to_string(iRequestedTotalMs) +
			" ms, but the selected Server Stage is " + std::to_string(iStageDurationMs) +
			" ms. Only start / one-or-more loop / end / optional untagged tail HOLD chains have a deterministic fit policy.";
		return false;
	}

	vector<size_t> LoopIndices;
	uint64_t iFixedEdgeMs = 0u;
	uint64_t iRequestedLoopMs = 0u;

	for (size_t iClip = 0u; iClip < Roles.size(); ++iClip)
	{
		if ("loop" == Roles[iClip])
		{
			LoopIndices.push_back(iClip);
			iRequestedLoopMs += RequestedCutsMs[iClip];
		}
		else
		{
			iFixedEdgeMs += RequestedCutsMs[iClip];
		}
	}

	if (iFixedEdgeMs + LoopIndices.size() > iStageDurationMs)
	{
		Status = "Replace rejected: fixed start/end/tail clips require " + std::to_string(iFixedEdgeMs) + " ms plus " +
				 std::to_string(LoopIndices.size()) +
				 " positive loop occurrence(s), but the selected Server Stage is " + std::to_string(iStageDurationMs) +
				 " ms.";
		return false;
	}

	uint64_t iRemainingBudgetMs = iStageDurationMs - iFixedEdgeMs;
	uint64_t iRemainingRequestedMs = iRequestedLoopMs;

	for (size_t iLoop = 0u; iLoop < LoopIndices.size(); ++iLoop)
	{
		const size_t iClip = LoopIndices[iLoop];
		const size_t iRemainingClipCount = LoopIndices.size() - iLoop - 1u;
		uint64_t iAllocationMs = iRemainingBudgetMs;

		if (0u != iRemainingClipCount)
		{
			const uint64_t iProportionalMs =
				0u == iRemainingRequestedMs ? 1u
											: (iRemainingBudgetMs * RequestedCutsMs[iClip]) / iRemainingRequestedMs;

			iAllocationMs = (std::clamp)(iProportionalMs, uint64_t{1u}, iRemainingBudgetMs - iRemainingClipCount);
		}

		OutFittedCutsMs[iClip] = static_cast<uint32_t>(iAllocationMs);
		iRemainingBudgetMs -= iAllocationMs;
		iRemainingRequestedMs -= (std::min)(iRemainingRequestedMs, static_cast<uint64_t>(RequestedCutsMs[iClip]));
	}

	Status = "Fitted only the loop clip window of the extracted HOLD chain from " + std::to_string(iRequestedTotalMs) +
			 " ms to the existing " + std::to_string(iStageDurationMs) +
			 " ms Server Stage clock; start/end/tail cuts were preserved.";

	return true;
}
// 애니메이션 역할·이름 비교를 위해 입력 문자열의 대소문자를 정규화한다.
string Lower(string value)
{
	std::transform(
		value.begin(),
		value.end(),
		value.begin(),
		[](const unsigned char character)
		{
			return static_cast<char>(std::tolower(character));
		});
	return value;
}
// 애니메이션 슬롯 초안의 재생 시각을 유효한 범위와 기준 단위에 맞춘다.
bool_t NormalizeAnimationSlotDraftClock(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft, const bool_t bGrowStageToFit, string& Status)
{
	// 판단 1. Draft.animationSlots에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Draft.animationSlots.empty())
	{
		Draft.animationEndPolicy = "NONE";
		Draft.animationRepeatCount = 0u;
		return true;
	}

	uint32_t iAnimationWallMs = 0u;

	if (!ComputeExactAnimationWallMs(Draft, iAnimationWallMs))
	{
		Status = "Animation transfer requires finite, non-loop occurrence clocks on both Stages.";
		return false;
	}

	if (iAnimationWallMs > Draft.durationMs)
	{
		if (!bGrowStageToFit)
		{
			Status = "Animation transfer would exceed the preserved source Stage clock.";
			return false;
		}

		Draft.durationMs = iAnimationWallMs;
	}

	Draft.animationEndPolicy = iAnimationWallMs == Draft.durationMs ? "EXACT" : "HOLD_LAST_POSE";

	const bool_t bOneRepeatedClip =
		Draft.animationSlots.size() > 1u && std::all_of(
												Draft.animationSlots.begin() + 1u,
												Draft.animationSlots.end(),
												[&Draft](const Client::CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
												{
													return Slot.clip == Draft.animationSlots.front().clip;
												});

	Draft.animationRepeatCount = bOneRepeatedClip ? static_cast<uint32_t>(Draft.animationSlots.size()) : 1u;

	return true;
}
NS_END

NS_BEGIN(Client)
// 현재 대기 중인 애니메이션 도구 열기 요청을 한 번 꺼낸다.
bool_t CValtanActionWorkbench::Consume_AnimationToolOpenRequest()
{
	const bool_t bRequested = m_bOpenAnimationToolRequested;

	m_bOpenAnimationToolRequested = false;

	return bRequested;
}

// 직접 호출 · CValtanActionWorkbench::Render_ResourcesPane(ValtanActionWorkbench.cpp)
void CValtanActionWorkbench::Render_SequenceBrowser(
	const VALTAN_PATTERN_VIEW* const pPattern, const VALTAN_STAGE_VIEW* const pStage, const bool_t bMutationAdmitted)
{
	if (!m_AnimationPanel.loadAttempted)
	{
		(void)Reload_AnimationSequences();
	}

	const bool refreshNativeResources = ImGui::Button("Reload Animation Sequences");

	if (refreshNativeResources)
	{
		(void)Reload_AnimationSequences();
	}

	ImGui::SameLine();

	// 판단 1. ‘Resource status’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::TreeNode("Resource status##ValtanAnimation"))
	{
		ImGui::TextWrapped("%s", m_AnimationPanel.status.c_str());
		ImGui::TreePop();
	}

	ImGui::SetNextItemWidth(-1.f);

	if (ImGui::InputTextWithHint(
			"##CompositionSequenceSearch",
			"Search action, mode or clip...",
			m_ResourceSearch.data(),
			m_ResourceSearch.size()))
	{
		m_AnimationPanel.filterDirty = true;
	}

	const string Query = m_ResourceSearch.data();

	if (m_AnimationPanel.filterDirty || m_AnimationPanel.filterQuery != Query)
	{
		m_AnimationPanel.filteredIndices.clear();
		m_AnimationPanel.filteredIndices.reserve(m_AnimationPanel.sequences.size());

		for (size_t iSequence = 0u; iSequence < m_AnimationPanel.sequences.size(); ++iSequence)
		{
			const CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW& Sequence = m_AnimationPanel.sequences[iSequence];
			const bool_t bMatches = ContainsInsensitive(Sequence.strDisplayName, Query) ||
									ContainsInsensitive(Sequence.strMode, Query) ||
									ContainsInsensitive(Sequence.strProfileId, Query) ||
									std::any_of(
										Sequence.Clips.begin(),
										Sequence.Clips.end(),
										[&Query](const CAnimation_Tool::COMPOSITION_SEQUENCE_CLIP_VIEW& Clip)
										{
											return ContainsInsensitive(Clip.strClipName, Query);
										});

			if (bMatches)
			{
				m_AnimationPanel.filteredIndices.push_back(iSequence);
			}
		}

		m_AnimationPanel.resourceTree = {};
		m_AnimationPanel.displayLabels.resize(m_AnimationPanel.sequences.size());

		for (const size_t iSequence : m_AnimationPanel.filteredIndices)
		{
			const CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW& Sequence = m_AnimationPanel.sequences[iSequence];

			InsertResourceTree(
				m_AnimationPanel.resourceTree,
				{Sequence.strCategory.empty() ? "UNCATEGORIZED" : Sequence.strCategory,
				 Sequence.strProfileId.empty() ? "UNKNOWN PROFILE" : Sequence.strProfileId,
				 Sequence.strMode.empty() ? "UNCLASSIFIED" : Sequence.strMode},
				iSequence,
				Sequence.strDisplayName.find('\n') == string::npos);
			m_AnimationPanel.displayLabels[iSequence] =
				Sequence.strDisplayName + " | " + std::to_string(Sequence.Clips.size()) + " clips";
		}

		(void)FinalizeResourceTree(m_AnimationPanel.resourceTree);
		m_AnimationPanel.filterQuery = Query;
		m_AnimationPanel.filterDirty = false;

		const auto VisibleSelection = std::find_if(
			m_AnimationPanel.filteredIndices.begin(),
			m_AnimationPanel.filteredIndices.end(),
			[this](const size_t iSequence)
			{
				return m_AnimationPanel.sequences[iSequence].strStableId == m_AnimationPanel.selectedStableId;
			});

		if (VisibleSelection == m_AnimationPanel.filteredIndices.end() && !m_AnimationPanel.filteredIndices.empty())
		{
			const CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW& First =
				m_AnimationPanel.sequences[m_AnimationPanel.filteredIndices.front()];

			m_AnimationPanel.selectedStableId = First.strStableId;
			m_AnimationPanel.selectedSkillId = First.iSkillId;
			m_AnimationPanel.selectedIndex = First.iSequenceIndex;
		}
	}

	ImGui::TextDisabled("%zu matching source Sequences", m_AnimationPanel.filteredIndices.size());

	const auto Selected = std::find_if(
		m_AnimationPanel.sequences.begin(),
		m_AnimationPanel.sequences.end(),
		[this](const CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW& Sequence)
		{
			return Sequence.strStableId == m_AnimationPanel.selectedStableId;
		});
	const CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW* pSelected =
		m_AnimationPanel.sequences.end() == Selected ? nullptr : &*Selected;

	// 판단 2. pSelected의 참조를 얻은 경우에만 멤버 strDisplayName에 접근한다.
	if (nullptr != pSelected)
	{
		ImGui::SeparatorText("Selected Sequence");
		ImGui::TextWrapped("%s", pSelected->strDisplayName.c_str());
		ImGui::TextDisabled(
			"Action %d | Sequence %d | %s",
			pSelected->iSkillId,
			pSelected->iSequenceIndex,
			pSelected->strMode.c_str());
		ImGui::TextDisabled(
			"Category: %s | Profile: %s",
			pSelected->strCategory.c_str(),
			pSelected->strProfileId.c_str());

		for (size_t iClip = 0u; iClip < pSelected->Clips.size(); ++iClip)
		{
			const CAnimation_Tool::COMPOSITION_SEQUENCE_CLIP_VIEW& Clip = pSelected->Clips[iClip];
			ImGui::BulletText(
				"%02zu  %s  | %u ms%s",
				iClip + 1u,
				Clip.strClipName.c_str(),
				Clip.iDurationMs,
				Clip.bUsesNativeDuration ? " native" : " cut");
		}

		const CAnimation_Tool::COMPOSITION_PREVIEW_STATE SourcePreview =
			nullptr == m_pAnimationTool ? CAnimation_Tool::COMPOSITION_PREVIEW_STATE{}
										: m_pAnimationTool->Get_ValtanCompositionPreviewState();

		ImGui::TextColored(
			SourcePreview.bModelReady ? ImVec4(0.35f, 0.86f, 0.45f, 1.f) : ImVec4(1.f, 0.72f, 0.24f, 1.f),
			"Preview target: ARENA CLONE %s | Source: %s | Server Valtan: UNCHANGED",
			SourcePreview.bModelReady ? "READY" : "WILL STAGE ON CLICK",
			SourcePreview.bSourceSequencePlaying ? "PLAYING" : "IDLE");

		if (!SourcePreview.strSourceSequenceStatus.empty())
		{
			ImGui::TextWrapped("%s", SourcePreview.strSourceSequenceStatus.c_str());
		}

		ImGui::TextDisabled(
			"Raw Sequence preview needs only its admitted source catalog and Valtan CModel; it does not require a canonical Pattern revision.");
		ImGui::BeginDisabled(nullptr == m_pAnimationTool);

		// 판단 2-1. ‘Preview Sequence on Arena Clone’에 선택 입력이 들어온 프레임에만 m_strStatus에 std::move(Status) 값을
		// 저장한다.
		if (ImGui::Button("Preview Sequence on Arena Clone"))
		{
			string Status;

			/* Arena·모델·source 조회 실패만으로 다른 도구의 viewport 입력을 가져오지 않는다.
			   local clone transaction이 실제로 시작된 뒤에만 Composition의 입력 소유권을 요청한다. */
			if (m_pAnimationTool
					->Preview_ValtanCompositionSequence(pSelected->iSkillId, pSelected->iSequenceIndex, Status))
			{
				m_bPreviewOwnerClaimRequested = true;
			}

			m_strStatus = std::move(Status);
		}

		ImGui::EndDisabled();

		// 판단 2-2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"Spawns/uses the collision-free local Valtan Model View in the current Valtan Arena. This does not mutate the Server boss.");
		}

		ImGui::BeginDisabled(
			nullptr == pPattern || nullptr == pStage || !bMutationAdmitted || nullptr == m_pBalanceTool);

		if (ImGui::Button("Replace Stage Slots"))
		{
			(void)Apply_SelectedSequenceToStage(*pPattern, *pStage, false);
		}

		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(nullptr == pPattern || !bMutationAdmitted || nullptr == m_pBalanceTool);

		if (ImGui::Button("Append to Pattern End"))
		{
			(void)Append_SelectedSequenceToPattern(*pPattern);
			ImGui::EndDisabled();
			return;
		}

		ImGui::EndDisabled();
		ImGui::BeginDisabled(nullptr == m_pAnimationTool || !bMutationAdmitted);

		if (ImGui::Button("Use for Create New Pattern"))
		{
			string Status;

			if (m_pAnimationTool->Stage_ValtanCompositionIntakeSequence(
					pSelected->iSkillId,
					pSelected->iSequenceIndex,
					nullptr == pPattern ? string{} : pPattern->strPatternId,
					nullptr == pStage ? string{} : pStage->strStageId,
					Status))
			{
				m_bPatternsWindowVisible = true;
				m_iRequestedPatternTab = 1;
			}

			m_strStatus = std::move(Status);
		}

		ImGui::EndDisabled();

		const SOURCE_SEQUENCE_OWNER_INDEX_ENTRY* pSourceOwnerEntry = nullptr;

		if (pSelected->iSkillId >= 0 && pSelected->iSequenceIndex >= 0)
		{
			Ensure_SourceSequenceOwnerIndex();
			pSourceOwnerEntry = Find_SourceSequenceOwners(
				static_cast<uint32_t>(pSelected->iSkillId),
				static_cast<uint32_t>(pSelected->iSequenceIndex));
		}

		static const vector<const VALTAN_PATTERN_VIEW*> NoSourceOwners;
		const vector<const VALTAN_PATTERN_VIEW*>& SourceOwners =
			nullptr == pSourceOwnerEntry ? NoSourceOwners : pSourceOwnerEntry->Owners;
		const auto SelectedSourceOwner = std::find_if(
			SourceOwners.begin(),
			SourceOwners.end(),
			[this](const VALTAN_PATTERN_VIEW* const pCandidate)
			{
				return nullptr != pCandidate && pCandidate->strPatternId == m_AnimationPanel.sourceServerPatternId;
			});

		if (!SourceOwners.empty() && SelectedSourceOwner == SourceOwners.end())
		{
			const auto CurrentPatternOwner = std::find_if(
				SourceOwners.begin(),
				SourceOwners.end(),
				[pPattern](const VALTAN_PATTERN_VIEW* const pCandidate)
				{
					return nullptr != pPattern && nullptr != pCandidate &&
						   pCandidate->strPatternId == pPattern->strPatternId;
				});

			m_AnimationPanel.sourceServerPatternId =
				(CurrentPatternOwner == SourceOwners.end() ? SourceOwners.front() : *CurrentPatternOwner)->strPatternId;
		}

		const VALTAN_PATTERN_VIEW* pServerPattern = nullptr;

		for (const VALTAN_PATTERN_VIEW* const pCandidate : SourceOwners)
		{
			if (nullptr != pCandidate && pCandidate->strPatternId == m_AnimationPanel.sourceServerPatternId)
			{
				pServerPattern = pCandidate;
				break;
			}
		}

		if (SourceOwners.size() > 1u)
		{
			const char_t* const pPreview =
				nullptr == pServerPattern ? "Select owning Pattern" : pServerPattern->strDisplayName.c_str();

			ImGui::SetNextItemWidth(-1.f);

			if (ImGui::BeginCombo("Server Pattern##SourceSequenceOwner", pPreview))
			{
				for (const VALTAN_PATTERN_VIEW* const pCandidate : SourceOwners)
				{
					// 판단 2-3. pCandidate의 멤버 strDisplayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
					if (nullptr == pCandidate)
					{
						continue;
					}

					const bool_t bSelectedOwner = pCandidate == pServerPattern;
					const string Label = pCandidate->strDisplayName + " | " + pCandidate->strPatternId;

					if (ImGui::Selectable(Label.c_str(), bSelectedOwner))
					{
						m_AnimationPanel.sourceServerPatternId = pCandidate->strPatternId;
					}

					if (bSelectedOwner)
					{
						ImGui::SetItemDefaultFocus();
					}
				}

				ImGui::EndCombo();
			}
		}
		// 판단 2-4. pServerPattern의 참조를 얻은 경우에만 멤버 strDisplayName에 접근한다.
		else if (nullptr != pServerPattern)
		{
			ImGui::TextDisabled(
				"Owning saved Pattern: %s | %s",
				pServerPattern->strDisplayName.c_str(),
				pServerPattern->strPatternId.c_str());
		}

		ImGui::BeginDisabled(nullptr == pServerPattern || VALTAN_VIEW_ADMISSION::ADMITTED != m_eAdmission);

		if (ImGui::Button("Open Owning Pattern in Sequencer"))
		{
			Request_PatternSelection(*pServerPattern, {}, DETAIL_OWNER::PATTERN, {}, true);
		}

		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"Open this animation's complete Pattern, including its saved V1/V2 effects, timing and preview. Unsaved edits are preserved by the Pattern switch dialog.");
		}

		ImGui::EndDisabled();
		string ServerPlayStatus;
		string SoundRuntimeStatus;
		LostArk::Shared::GameplayDataRevision ExpectedServerRevision{};
		const bool_t bServerRevisionAdmitted =
			nullptr != m_pValtanBossTool &&
			m_pValtanBossTool->Observe_ServerActivePatternRevision(ExpectedServerRevision, ServerPlayStatus);
		const bool_t bSoundRuntimeReady =
			nullptr != m_pAnimationTool && bServerRevisionAdmitted &&
			m_pAnimationTool->Is_ValtanCompositionPatternSoundRuntimeReady(ExpectedServerRevision, SoundRuntimeStatus);
		const bool_t bCanPlayServerPattern = nullptr != pServerPattern && bServerRevisionAdmitted && bSoundRuntimeReady;
		ImGui::BeginDisabled(!bCanPlayServerPattern);

		if (ImGui::Button("Play Owning Saved Active Revision on Server Valtan"))
		{
			string Status;

			if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands();
				nullptr != pApp && pApp->Debug_SelectCompletePlayPattern(pServerPattern->strPatternId))
			{
				(void)pApp->Debug_CompletePlaySelected(Status);
			}
			else
			{
				Status = "Server Pattern Play selection was rejected by the admitted inventory.";
			}

			m_strStatus = std::move(Status);
		}

		ImGui::EndDisabled();

		if (!SourceOwners.empty())
		{
			ImGui::TextDisabled("Server target: SAVED ACTIVE REVISION. Unsaved local Pattern drafts are not sent.");
		}

		if (SourceOwners.empty())
		{
			ImGui::TextDisabled(
				"No saved Pattern owns this raw source. Use Create New Pattern, Save, then Server Play.");
		}
		else if (!bServerRevisionAdmitted && !ServerPlayStatus.empty())
		{
			ImGui::TextDisabled("Server Play unavailable: %s", ServerPlayStatus.c_str());
		}
		else if (!bSoundRuntimeReady && !SoundRuntimeStatus.empty())
		{
			ImGui::TextDisabled("Server Play unavailable: %s", SoundRuntimeStatus.c_str());
		}
	}

	ImGui::SeparatorText("Animation Sequence Tree");
	/* 선택 Sequence의 동작 버튼을 이 높이가 제한된 스크롤 영역 위에 둔다.
	   420617/1처럼 아래쪽 항목을 선택해도 Preview·Replace·Append 버튼이 Resources 창 밖으로 밀리지 않게 한다. */
	ImGui::BeginChild("##AnimationSequenceTree", ImVec2(0.f, 0.f), true);
	RenderResourceTree(
		m_AnimationPanel.resourceTree,
		[this, &pSelected](const size_t iSequence)
		{
			const CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW& Sequence = m_AnimationPanel.sequences[iSequence];
			ImGui::PushID(Sequence.strStableId.c_str());

			const bool_t bSelected = Sequence.strStableId == m_AnimationPanel.selectedStableId;
			const string& Label = m_AnimationPanel.displayLabels[iSequence];

			if (ImGui::Selectable(Label.c_str(), bSelected))
			{
				m_AnimationPanel.selectedStableId = Sequence.strStableId;
				m_AnimationPanel.selectedSkillId = Sequence.iSkillId;
				m_AnimationPanel.selectedIndex = Sequence.iSequenceIndex;
				pSelected = &Sequence;
			}

			// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"%s | source action %d / sequence %d",
					Sequence.strProfileId.c_str(),
					Sequence.iSkillId,
					Sequence.iSequenceIndex);
			}

			ImGui::PopID();
		});
	Render_WorkbenchAnimationResources(m_ResourceSearch.data(), refreshNativeResources);
	ImGui::EndChild();
}

// 현재 발탄 저작본에서 애니메이션 시퀀스 정의를 다시 읽어 편집 목록을 갱신한다.
bool_t CValtanActionWorkbench::Reload_AnimationSequences()
{
	m_AnimationPanel.loadAttempted = true;
	m_AnimationPanel.filteredIndices.clear();
	m_AnimationPanel.filterDirty = true;

	// 판단 1. m_pAnimationTool의 멤버 Get_ValtanCompositionSequences에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pAnimationTool)
	{
		m_AnimationPanel.sequences.clear();
		m_AnimationPanel.status = "Animation preview owner is unavailable.";
		return false;
	}

	vector<CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW> Staged;

	if (!m_pAnimationTool->Get_ValtanCompositionSequences(Staged, m_AnimationPanel.status))
	{
		m_AnimationPanel.sequences.clear();
		return false;
	}

	m_AnimationPanel.sequences = std::move(Staged);

	// 판단 2. m_AnimationPanel.sequences에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_AnimationPanel.sequences.empty())
	{
		m_AnimationPanel.selectedStableId.clear();
		m_AnimationPanel.selectedSkillId = -1;
		m_AnimationPanel.selectedIndex = -1;
		return false;
	}

	const auto Selected = std::find_if(
		m_AnimationPanel.sequences.begin(),
		m_AnimationPanel.sequences.end(),
		[this](const CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW& Sequence)
		{
			return !m_AnimationPanel.selectedStableId.empty() &&
				   Sequence.strStableId == m_AnimationPanel.selectedStableId;
		});

	// 판단 3. m_AnimationPanel.sequences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 m_AnimationPanel.selectedStableId에
	// m_AnimationPanel.sequences.front().strStableId 값을 저장한다.
	if (Selected == m_AnimationPanel.sequences.end())
	{
		m_AnimationPanel.selectedStableId = m_AnimationPanel.sequences.front().strStableId;
		m_AnimationPanel.selectedSkillId = m_AnimationPanel.sequences.front().iSkillId;
		m_AnimationPanel.selectedIndex = m_AnimationPanel.sequences.front().iSequenceIndex;
	}

	return true;
}

bool_t CValtanActionWorkbench::Append_SelectedSequenceToPattern(const VALTAN_PATTERN_VIEW& Pattern)
{
	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanPatternDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pBalanceTool || !m_pAnimationTool || !Can_MutateValtanView(m_eAdmission) ||
		m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning() ||
		m_pAnimationTool->Is_ValtanCompositionPatternTransactionActive())
	{
		m_strStatus = "Append to Pattern End requires an admitted, idle authoring draft.";
		return false;
	}

	VALTAN_PATTERN_VIEW current;

	// 판단 2. current.Stages에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (!m_pBalanceTool->Get_ValtanPatternDraft(Pattern.strPatternId, current, m_strStatus) || current.Stages.empty())
	{
		return false;
	}

	const auto selected = std::find_if(
		m_AnimationPanel.sequences.begin(),
		m_AnimationPanel.sequences.end(),
		[this](const auto& row)
		{
			return row.strStableId == m_AnimationPanel.selectedStableId;
		});

	if (selected == m_AnimationPanel.sequences.end() || selected->Clips.empty())
	{
		m_strStatus = "Select one non-empty Animation Sequence before appending.";
		return false;
	}

	if (!current.bManualServerTest)
	{
		// canonical gameplay가 Stage graph를 소유한다. 최종 presentation playlist의 정확한 clip 편집만 바꾸며
		// World/Motion/Counter의 소유 도구는 옮기지 않는다.
		const auto target = current.Stages.back();
		const auto savedStage = m_strSelectedStageId, savedStable = m_strSelectedStableId;
		const auto savedOwner = m_eDetailOwner;
		const auto savedSelection = m_TimelineSelection;
		VALTAN_PATTERN_VIEW candidate;
		string status;
		const bool applied = m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
			[&](string& diagnostic)
			{
				if (!Apply_SelectedSequenceToStage(current, target, true))
				{
					diagnostic = m_strStatus;
					return false;
				}

				diagnostic = m_strStatus;
				return m_pBalanceTool->Get_ValtanPatternDraft(current.strPatternId, candidate, diagnostic);
			},
			status);

		if (!applied)
		{
			m_strSelectedStageId = savedStage;
			m_strSelectedStableId = savedStable;
			m_eDetailOwner = savedOwner;
			m_TimelineSelection = savedSelection;
			m_strStatus = "Append to Pattern End rejected; draft and selection preserved. " + status;
			return false;
		}

		m_strSelectedPatternId = current.strPatternId;
		m_strSelectedStageId = target.strStageId;
		m_TimelineSelection.clear();

		// 판단 3. m_TimelineSelection에 넣을 값은 candidate.Stages.back().ClipOccurrences의 각 항목에서 가져온다.
		for (const auto& clip : candidate.Stages.back().ClipOccurrences)
		{
			if (std::none_of(
					target.ClipOccurrences.begin(),
					target.ClipOccurrences.end(),
					[&](const auto& old)
					{
						return old.strClipOccurrenceId == clip.strClipOccurrenceId;
					}))
			{
				m_TimelineSelection.push_back(
					{current.strPatternId, target.strStageId, clip.strClipOccurrenceId, DETAIL_OWNER::ANIMATION});
			}
		}

		m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
		m_strEffectEditIdentity.clear();
		Invalidate_EffectivePatternCache();
		Invalidate_TimelineCache();
		m_strStatus = "Appended the Sequence after the final Animation in " + target.strStageId +
					  ". Existing gameplay Stages and their resources are preserved. Save when ready. " + status;
		Refresh_PatternLocalPreviewAfterMutation(&candidate, m_strStatus);
		return true;
	}

	if (!m_pBalanceTool->Can_Edit_ValtanManualStageTopology(current.strPatternId, m_strStatus))
	{
		return false;
	}

	uint64_t hash = 1469598103934665603ull;

	for (const unsigned char ch : current.strPatternId)
	{
		hash ^= ch;
		hash *= 1099511628211ull;
	}

	string stageId, actionId;

	for (uint32_t ordinal = 1u; ordinal <= 9999u; ++ordinal)
	{
		const auto id = "SEQUENCE_APPEND_" + std::to_string(ordinal);

		// 판단 4. current.Stages의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (std::none_of(
				current.Stages.begin(),
				current.Stages.end(),
				[&](const auto& row)
				{
					return row.strStageId == id;
				}))
		{
			stageId = id;
			actionId = "valtan.sequence.append." + std::to_string(hash) + ".stage." + std::to_string(ordinal);
			break;
		}
	}

	// 판단 5. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (stageId.empty())
	{
		m_strStatus = "No free end Stage identity remains; draft preserved.";
		return false;
	}

	const auto savedStage = m_strSelectedStageId, savedStable = m_strSelectedStableId;
	const auto savedOwner = m_eDetailOwner;
	const auto savedSelection = m_TimelineSelection;
	VALTAN_PATTERN_VIEW candidate;
	string status;
	const bool applied = m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
		[&](string& diagnostic)
		{
			if (!m_pBalanceTool->Insert_ValtanManualStageAfter(
					current.strPatternId,
					current.Stages.back().strStageId,
					stageId,
					actionId,
					"ACTIVE",
					1u,
					diagnostic) ||
				!m_pBalanceTool->Get_ValtanPatternDraft(current.strPatternId, candidate, diagnostic))
			{
				return false;
			}

			const auto added = std::find_if(
				candidate.Stages.begin(),
				candidate.Stages.end(),
				[&](const auto& row)
				{
					return row.strStageId == stageId;
				});

			// 판단 6. candidate.Stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (added == candidate.Stages.end())
			{
				diagnostic = "New end Stage did not resolve.";
				return false;
			}

			if (!Apply_SelectedSequenceToStage(candidate, *added, true))
			{
				diagnostic = m_strStatus;
				return false;
			}

			diagnostic = m_strStatus;
			return m_pBalanceTool->Get_ValtanPatternDraft(current.strPatternId, candidate, diagnostic);
		},
		status);

	if (!applied)
	{
		m_strSelectedStageId = savedStage;
		m_strSelectedStableId = savedStable;
		m_eDetailOwner = savedOwner;
		m_TimelineSelection = savedSelection;
		m_strStatus = "Append to Pattern End rejected; draft and selection preserved. " + status;
		return false;
	}

	m_strSelectedPatternId = current.strPatternId;
	m_strSelectedStageId = stageId;
	m_TimelineSelection.clear();
	m_TimelineSelection.push_back({current.strPatternId, stageId, stageId, DETAIL_OWNER::GAMEPLAY_STAGE});

	const auto added = std::find_if(
		candidate.Stages.begin(),
		candidate.Stages.end(),
		[&](const auto& row)
		{
			return row.strStageId == stageId;
		});

	for (const auto& clip : added->ClipOccurrences)
	{
		m_TimelineSelection.push_back(
			{current.strPatternId, stageId, clip.strClipOccurrenceId, DETAIL_OWNER::ANIMATION});
	}

	m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
	m_BossPatternOutcomeOverrides.clear();
	++m_iBossPatternRouteGeneration;
	m_strEffectEditIdentity.clear();
	Invalidate_EffectivePatternCache();
	Invalidate_TimelineCache();
	m_strStatus =
		"Appended the Sequence in a new Stage at the Pattern end. Earlier/Later moves the selected Stage and clips together. Save when ready. " +
		status;
	Refresh_PatternLocalPreviewAfterMutation(&candidate, m_strStatus);

	return true;
}

// 호출 위치 · CValtanActionWorkbench::Append_SelectedSequenceToPattern
bool_t CValtanActionWorkbench::Apply_SelectedSequenceToStage(
	const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, const bool_t bAppend)
{
	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanStageDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (VALTAN_VIEW_ADMISSION::ADMITTED != m_eAdmission || nullptr == m_pBalanceTool || nullptr == m_pAnimationTool)
	{
		m_strStatus =
			"Sequence slot edit blocked until canonical admission and the typed authoring/native model owners are available.";
		return false;
	}

	if ("WAIT" == Stage.strSequenceRole)
	{
		m_strStatus =
			"Sequence slot edit rejected: WAIT is an explicit blank Stage and must remain Animation NONE. Insert or select an ACTIVE Stage before assigning a Sequence.";
		return false;
	}

	const auto Selected = std::find_if(
		m_AnimationPanel.sequences.begin(),
		m_AnimationPanel.sequences.end(),
		[this](const CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW& Sequence)
		{
			return Sequence.strStableId == m_AnimationPanel.selectedStableId;
		});

	if (Selected == m_AnimationPanel.sequences.end() || Selected->Clips.empty())
	{
		m_strStatus = "Select one non-empty extracted Animation Sequence first.";
		return false;
	}

	CBalanceTool::PATTERN_STAGE_EDIT Draft;
	string Status;

	if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, Draft, Status) ||
		!Draft.animationEditable)
	{
		m_strStatus = Status.empty() ? "This Stage does not admit Animation slot edits." : std::move(Status);
		return false;
	}

	vector<uint32_t> NativeDurationsMs;
	NativeDurationsMs.reserve(Selected->Clips.size());
	vector<uint32_t> RequestedCutsMs;
	RequestedCutsMs.reserve(Selected->Clips.size());
	vector<string> ReplacementRoles;
	ReplacementRoles.reserve(Selected->Clips.size());
	size_t iNativeBoundedCutCount = 0u;
	string NativeBoundedCutExample;

	for (size_t iClip = 0u; iClip < Selected->Clips.size(); ++iClip)
	{
		const CAnimation_Tool::COMPOSITION_SEQUENCE_CLIP_VIEW& Clip = Selected->Clips[iClip];

		if (0u == Clip.iDurationMs)
		{
			m_strStatus = "Sequence slot edit rejected: source duration is unresolved for " + Clip.strClipName +
						  ". Open Animation Clips and review its native timing.";
			return false;
		}

		uint32_t iNativeDurationMs = 0u;

		if (!m_pAnimationTool
				 ->Resolve_ValtanCompositionNativeClipDurationMs(Clip.strClipName, iNativeDurationMs, Status))
		{
			m_strStatus = "Sequence slot edit rejected before the typed draft changed: " + Status;
			return false;
		}

		const string Role = ClipReplacementRole(Clip.strClipName);
		uint32_t iPlayableCutMs = Clip.iDurationMs;

		/* 원본 cut은 package 시각, CModel은 변환된 모델의 시각을 사용한다. 반복이 아닌 source entry마다 유한한 native 구간 하나를 가져온다.
		   package cut이 더 길다는 이유로 Sequence 전체를 거절하거나 일회 재생 횟수를 임의로 늘리지 않는다.
		   명시적 _loop clip은 기존의 유한 반복 전개를 유지한다. */
		if (iPlayableCutMs > iNativeDurationMs && "loop" != Role)
		{
			iPlayableCutMs = iNativeDurationMs;
			++iNativeBoundedCutCount;

			if (NativeBoundedCutExample.empty())
			{
				NativeBoundedCutExample = Clip.strClipName + " " + std::to_string(Clip.iDurationMs) + " -> " +
										  std::to_string(iPlayableCutMs) + " ms";
			}
		}

		NativeDurationsMs.push_back(iNativeDurationMs);
		RequestedCutsMs.push_back(iPlayableCutMs);
		ReplacementRoles.push_back(Role);
	}

	vector<uint32_t> FittedCutsMs = RequestedCutsMs;
	string FitStatus;
	const uint64_t iRequestedSequenceMs = std::accumulate(RequestedCutsMs.begin(), RequestedCutsMs.end(), uint64_t{0u});

	/* 추가 가능 여부는 마지막 slot이 결정한다. Stage 끝까지 반복하거나 native 길이를 사용하는 마지막 slot은
	   그 뒤에 붙일 고정 종료 시각이 없다. 앞쪽의 EXACT slot은 끝에 Sequence를 추가하는 것을 막지 않는다. */
	if (bAppend && !Draft.animationSlots.empty() &&
		(0u == Draft.animationSlots.back().playMs || Draft.animationSlots.back().repeatUntilStageEnd))
	{
		m_strStatus =
			"Append rejected: the last slot loops to the Stage end or uses its native duration, so nothing can follow it. Replace that slot, or turn off Loop to Stage End and give it an exact Play Duration, then append.";
		return false;
	}

	if (!bAppend && iRequestedSequenceMs > Draft.durationMs)
	{
		const bool_t bDeterministicHoldChain = IsRoleAwareHoldReplacementChain(ReplacementRoles);

		if ("HOLD" != Selected->strMode || !bDeterministicHoldChain ||
			!FitCompositionSequenceCutsToStage(
				RequestedCutsMs,
				ReplacementRoles,
				Draft.durationMs,
				FittedCutsMs,
				FitStatus))
		{
			m_strStatus = FitStatus.empty()
							  ? "Replace rejected: the selected Sequence requires " +
									std::to_string(iRequestedSequenceMs) + " ms, but the selected Server Stage is " +
									std::to_string(Draft.durationMs) +
									" ms and has no deterministic role-aware HOLD-chain fit policy."
							  : std::move(FitStatus);
			return false;
		}
	}

	// CValtanActionWorkbench::Apply_SelectedSequenceToStage의 ExpandedClips에서 strClip, iPlayMs를 함께 보관한다.
	struct EXPANDED_SEQUENCE_CLIP final
	{
		string strClip;
		uint32_t iPlayMs = 0u;
	};
	vector<EXPANDED_SEQUENCE_CLIP> ExpandedClips;

	for (size_t iClip = 0u; iClip < Selected->Clips.size(); ++iClip)
	{
		uint32_t iRemainingMs = FittedCutsMs[iClip];

		if (iRemainingMs > NativeDurationsMs[iClip] &&
			"loop" != ClipReplacementRole(Selected->Clips[iClip].strClipName))
		{
			m_strStatus = "Sequence slot edit rejected: fitted non-loop cut " + Selected->Clips[iClip].strClipName +
						  " requests " + std::to_string(iRemainingMs) + " ms but its native window is " +
						  std::to_string(NativeDurationsMs[iClip]) +
						  " ms; start/end/one-shot clips are never repeated by inference.";
			return false;
		}

		while (iRemainingMs > NativeDurationsMs[iClip])
		{
			ExpandedClips.push_back({Selected->Clips[iClip].strClipName, NativeDurationsMs[iClip]});
			iRemainingMs -= NativeDurationsMs[iClip];

			if (ExpandedClips.size() > MAX_BOSS_PATTERN_ANIMATION_CLIPS)
			{
				m_strStatus = "Sequence slot edit rejected: native-loop materialization exceeds 256 exact occurrences.";
				return false;
			}
		}

		if (0u != iRemainingMs)
		{
			ExpandedClips.push_back({Selected->Clips[iClip].strClipName, iRemainingMs});
		}
	}

	if (ExpandedClips.size() + (bAppend ? Draft.animationSlots.size() : 0u) > MAX_BOSS_PATTERN_ANIMATION_CLIPS)
	{
		m_strStatus =
			"Sequence slot edit rejected: a Stage supports at most 256 Animation slots. Add a Stage for the remaining clips.";
		return false;
	}

	// 판단 2. ExpandedClips에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (ExpandedClips.empty())
	{
		m_strStatus = "Sequence slot edit rejected: fitted Sequence is empty.";
		return false;
	}

	vector<CBalanceTool::ANIMATION_SLOT_EDIT> Slots =
		bAppend ? Draft.animationSlots : vector<CBalanceTool::ANIMATION_SLOT_EDIT>{};
	const size_t iExistingCount = Draft.animationSlots.size();

	/* Replace는 occurrence ID를 논리적인 timeline slot의 안정적인 식별자로 취급한다.
	   정확히 같은 clip을 우선 보존하고 다음으로 start/loop/end 역할이 유일할 때 연결한다.
	   역할이 반복되어 모호하면 새 ID를 부여해 Effect/Sound/Shake가 임의의 반복을 따라가지 않고 검증에서 거절되게 한다.
	   내용이 바뀐 유일 역할은 PROJECT_AUTHORED로 표시하며 draft를 바꾸기 전에 연결된 원본 구간을 모두 다시 검증한다. */
	vector<CBalanceTool::ANIMATION_SLOT_EDIT> ReservedSlots = Draft.animationSlots;
	vector<bool_t> ReusedExistingSlots(iExistingCount, false);
	vector<size_t> ReusableSlots(ExpandedClips.size(), iExistingCount);

	if (!bAppend)
	{
		for (size_t iClip = 0u; iClip < ExpandedClips.size(); ++iClip)
		{
			for (size_t iExisting = 0u; iExisting < iExistingCount; ++iExisting)
			{
				if (!ReusedExistingSlots[iExisting] &&
					Draft.animationSlots[iExisting].clip == ExpandedClips[iClip].strClip)
				{
					ReusableSlots[iClip] = iExisting;
					ReusedExistingSlots[iExisting] = true;
					break;
				}
			}
		}

		for (size_t iClip = 0u; iClip < ExpandedClips.size(); ++iClip)
		{
			if (ReusableSlots[iClip] < iExistingCount)
			{
				continue;
			}

			const string Role = ClipReplacementRole(ExpandedClips[iClip].strClip);

			if (Role.empty())
			{
				continue;
			}

			const size_t iUnassignedNewRoleCount = static_cast<size_t>(std::count_if(
				ExpandedClips.begin(),
				ExpandedClips.end(),
				[&ExpandedClips, &ReusableSlots, iExistingCount, &Role](const EXPANDED_SEQUENCE_CLIP& Candidate)
				{
					const size_t iCandidate = static_cast<size_t>(&Candidate - ExpandedClips.data());

					return ReusableSlots[iCandidate] == iExistingCount &&
						   Role == ClipReplacementRole(Candidate.strClip);
				}));
			size_t iUniqueExisting = iExistingCount;
			size_t iUnassignedExistingRoleCount = 0u;

			for (size_t iExisting = 0u; iExisting < iExistingCount; ++iExisting)
			{
				if (!ReusedExistingSlots[iExisting] &&
					Role == ClipReplacementRole(Draft.animationSlots[iExisting].clip))
				{
					iUniqueExisting = iExisting;
					++iUnassignedExistingRoleCount;
				}
			}

			if (1u == iUnassignedNewRoleCount && 1u == iUnassignedExistingRoleCount)
			{
				ReusableSlots[iClip] = iUniqueExisting;
				ReusedExistingSlots[iUniqueExisting] = true;
			}
		}
	}

	uint64_t iDurationMs = 0u;

	for (const CBalanceTool::ANIMATION_SLOT_EDIT& Slot : Slots)
	{
		iDurationMs += static_cast<uint64_t>(std::llround(static_cast<double>(Slot.playMs) / Slot.playRate));
	}

	for (size_t iClip = 0u; iClip < ExpandedClips.size(); ++iClip)
	{
		CBalanceTool::ANIMATION_SLOT_EDIT Slot;
		bool_t bReusedIdentity = false;
		const size_t iReusableSlot = ReusableSlots[iClip];

		if (iReusableSlot < iExistingCount)
		{
			Slot.clipOccurrenceId = Draft.animationSlots[iReusableSlot].clipOccurrenceId;
			Slot.mappingBasis = Draft.animationSlots[iReusableSlot].clip == ExpandedClips[iClip].strClip
									? Draft.animationSlots[iReusableSlot].mappingBasis
									: "PROJECT_AUTHORED";
			bReusedIdentity = true;
		}
		else
		{
			Slot.clipOccurrenceId = BuildNextCompositionSlotId(Pattern.strPatternId, Stage.strStageId, ReservedSlots);

			if (Slot.clipOccurrenceId.empty())
			{
				m_strStatus = "Sequence slot edit rejected: no free stable occurrence ID is available.";
				return false;
			}

			Slot.mappingBasis = "PROJECT_AUTHORED";
		}

		Slot.clip = ExpandedClips[iClip].strClip;
		Slot.sourceStartMs = 0u;
		Slot.playRate = 1.0;
		Slot.playMs = ExpandedClips[iClip].iPlayMs;
		Slot.repeatUntilStageEnd = false;

		if (!bReusedIdentity)
		{
			ReservedSlots.push_back(Slot);
		}

		Slots.push_back(std::move(Slot));
		iDurationMs += ExpandedClips[iClip].iPlayMs;
	}

	if (iDurationMs < 1u || iDurationMs > 600000u)
	{
		m_strStatus = "Sequence slot edit rejected: combined wall clock is outside 1..600000 ms.";
		return false;
	}

	Draft.animationSlots = std::move(Slots);

	if (bAppend)
	{
		Draft.durationMs = (std::max)(Draft.durationMs, static_cast<uint32_t>(iDurationMs));
	}

	Draft.animationEndPolicy = iDurationMs == Draft.durationMs ? "EXACT" : "HOLD_LAST_POSE";
	Draft.animationRepeatCount = 1u;

	if (!SetValtanStageDraftWithSoundDependencyAdmission(
			m_pAnimationTool,
			m_pBalanceTool,
			m_bPatternShakesReady ? &m_PatternShakes : nullptr,
			Pattern,
			Stage,
			Draft,
			Status,
			static_cast<uint32_t>(Selected->iSkillId),
			static_cast<uint32_t>(Selected->iSequenceIndex)))
	{
		m_strStatus = std::move(Status);
		return false;
	}

	if (!Draft.animationSlots.empty())
	{
		const size_t iSelectedSlot = bAppend ? (std::min)(iExistingCount, Draft.animationSlots.size() - 1u) : 0u;

		m_strSelectedStableId = Draft.animationSlots[iSelectedSlot].clipOccurrenceId;
		m_eDetailOwner = DETAIL_OWNER::ANIMATION;
	}

	m_strStatus = string(bAppend ? "Appended " : "Replaced with ") + std::to_string(ExpandedClips.size()) +
				  " exact Sequence slots in the shared authoring draft; Server Stage clock " +
				  std::to_string(Draft.durationMs) + " ms was " + (bAppend ? "extended" : "preserved") +
				  (FitStatus.empty() ? ". " : ". " + FitStatus + " ");

	if (0u != iNativeBoundedCutCount)
	{
		m_strStatus += "Imported " + std::to_string(iNativeBoundedCutCount) +
					   " non-loop source cut(s) within their native playback window (" + NativeBoundedCutExample +
					   "). ";
	}

	m_strStatus += "Press Save.";
	Invalidate_TimelineCache();

	return true;
}

bool_t CValtanActionWorkbench::Remove_AnimationOccurrence(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const string& strClipOccurrenceId,
	string& strOutStatus)
{
	// 판단 1. m_pAnimationTool의 멤버 Apply_ValtanCompositionPatternSoundDraftTransaction에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pAnimationTool || nullptr == m_pBalanceTool || strClipOccurrenceId.empty())
	{
		strOutStatus = "Delete requires one selected Animation box and both typed owners.";
		return false;
	}

	// 값 복사본을 사용해 중첩 소유 도구 transaction과 cache 갱신 뒤에도 입력 값을 유지한다.
	const VALTAN_PATTERN_VIEW original = Pattern;
	const VALTAN_STAGE_VIEW source = Stage;
	const string clipId = strClipOccurrenceId;
	CBalanceTool::PATTERN_STAGE_EDIT Draft;

	if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, Draft, strOutStatus))
	{
		return false;
	}

	const auto Found = std::find_if(
		Draft.animationSlots.begin(),
		Draft.animationSlots.end(),
		[&strClipOccurrenceId](const CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
		{
			return Slot.clipOccurrenceId == strClipOccurrenceId;
		});

	if (Draft.animationSlots.end() == Found)
	{
		strOutStatus = "Delete rejected: the selected Animation box is not in the current Stage draft.";
		return false;
	}

	const auto effectV2Snapshot = CEffectV2Catalog::Get().Get_Snapshot();

	if (!effectV2Snapshot || !effectV2Snapshot->Is_Ready() || !effectV2Snapshot->Can_MutateBossValtanBindings())
	{
		strOutStatus = "Delete requires the complete Effect V2 binding view; all drafts were preserved.";
		return false;
	}

	vector<EFFECT_V2_STAGE_BINDING_KEY> effectRows;

	for (const auto& binding : effectV2Snapshot->Get_BossValtanBindings())
	{
		if (binding.strPatternId == original.strPatternId && binding.strStageId == source.strStageId &&
			binding.eClockBasis == EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE && binding.strClipOccurrenceId == clipId)
		{
			if (binding.strActionId != source.strActionId)
			{
				strOutStatus = "Animation Delete found a stale Effect owner; all drafts were preserved.";
				return false;
			}

			effectRows.push_back(EFFECT_V2_STAGE_BINDING_KEY::From_Binding(binding));
		}
	}

	Draft.animationSlots.erase(Found);

	if (Draft.animationSlots.empty())
	{
		Draft.animationEndPolicy = "NONE";
		Draft.animationRepeatCount = 0u;
	}
	else
	{
		uint32_t iWallMs = 0u;

		if (ComputeExactAnimationWallMs(Draft, iWallMs))
		{
			if (iWallMs > Draft.durationMs)
			{
				strOutStatus = "Delete rejected: remaining Animation boxes exceed the preserved Server Stage clock.";
				return false;
			}

			Draft.animationEndPolicy = iWallMs == Draft.durationMs ? "EXACT" : "HOLD_LAST_POSE";
		}

		Draft.animationRepeatCount = 1u;
	}

	if (!m_bPatternShakesReady)
	{
		strOutStatus = "Animation Delete requires the Camera Shake source; draft preserved. " + m_strShakeStatus;
		return false;
	}

	auto candidateShakes = m_PatternShakes;

	if (!CValtanPatternShakeCueDocument::Remove_ClipDraft(
			candidateShakes,
			Pattern.strPatternId,
			Stage.strStageId,
			strClipOccurrenceId,
			strOutStatus))
	{
		return false;
	}

	size_t iRemovedSoundRows = 0u;
	size_t iRemovedEffectRows = 0u;
	const bool applied = CEffectV2Catalog::Get().Apply_BossValtanBindingDraftTransaction(
		[&](string& effectStatus)
		{
			return m_pAnimationTool->Apply_ValtanCompositionPatternSoundDraftTransaction(
				[&](string& soundStatus)
				{
					return m_pBalanceTool->Apply_ValtanCompositionDraftTransaction(
						[&](string& status)
						{
							// 판단 2. clip이 소유한 cue는 Animation 삭제와 함께 제거한다. 독립 Stage 시각을 사용하는 cue는 그대로 둔다.
							for (const auto& cue : source.ProductCues)
							{
								if (!cue.bUsesStageClock && cue.strClipOccurrenceId == clipId)
								{
									if (!m_pBalanceTool->Remove_ValtanStageEffectCue(
											original.strPatternId,
											source.strStageId,
											source.strActionId,
											cue.strBindingId,
											cue.strOccurrenceId,
											cue.strEffectAssetId,
											cue.strClipOccurrenceId,
											status))
									{
										return false;
									}

									++iRemovedEffectRows;
								}
							}

							if (!CEffectV2Catalog::Get().Stage_RemoveBossValtanBindings(effectRows, status))
							{
								return false;
							}

							VALTAN_PATTERN_SOUND_CUE_DOCUMENT previousSounds;
							bool_t previousSoundDirty = false;
							uint64_t soundGeneration = 0u;

							if (!m_pAnimationTool->Stage_ValtanCompositionPatternSoundCascadeForAnimationDelete(
									original,
									source,
									clipId,
									previousSounds,
									previousSoundDirty,
									soundGeneration,
									iRemovedSoundRows,
									status))
							{
								return false;
							}

							VALTAN_PATTERN_VIEW candidate;

							if (!m_pBalanceTool->Get_ValtanPatternDraft(original.strPatternId, candidate, status))
							{
								return false;
							}

							const auto stage = std::find_if(
								candidate.Stages.begin(),
								candidate.Stages.end(),
								[&](const auto& row)
								{
									return row.strStageId == source.strStageId;
								});

							// 판단 3. candidate.Stages의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
							if (stage == candidate.Stages.end() || stage->strActionId != source.strActionId)
							{
								status = "Animation Delete lost its exact Stage owner; all drafts were preserved.";
								return false;
							}

							// 타입별 Stage setter는 읽기 전용으로 결합된 목록도 비교한다.
							Draft.productCues = stage->ProductCues;
							return SetValtanStageDraftWithSoundDependencyAdmission(
								m_pAnimationTool,
								m_pBalanceTool,
								&candidateShakes,
								candidate,
								*stage,
								Draft,
								status);
						},
						soundStatus);
				},
				effectStatus);
		},
		strOutStatus);

	if (!applied)
	{
		return false;
	}

	m_PatternShakes = std::move(candidateShakes);
	m_strSelectedStableId =
		Draft.animationSlots.empty() ? source.strStageId : Draft.animationSlots.front().clipOccurrenceId;
	m_eDetailOwner = Draft.animationSlots.empty() ? DETAIL_OWNER::GAMEPLAY_STAGE : DETAIL_OWNER::ANIMATION;
	m_iEffectV2CatalogRevision = CEffectV2Catalog::Get().Get_Revision();
	m_bAuthoringDraftDirty = m_pBalanceTool->Is_ValtanDraftDirty();
	Invalidate_TimelineCache();
	strOutStatus = "Deleted the selected Animation box and its linked resources (" +
				   std::to_string(iRemovedEffectRows + effectRows.size()) + " Effect, " +
				   std::to_string(iRemovedSoundRows) +
				   " Sound). Independent Stage resources and the Server Stage clock were preserved. Save when ready.";

	return true;
}

// 선택한 애니메이션 occurrence를 복제해 독립적으로 편집할 타임라인 항목을 만든다.
bool_t CValtanActionWorkbench::Duplicate_AnimationOccurrence(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const string& strClipOccurrenceId,
	string& strOutStatus)
{
	if (nullptr == m_pAnimationTool || nullptr == m_pBalanceTool || strClipOccurrenceId.empty())
	{
		strOutStatus = "Duplicate requires one selected Animation box and both typed owners.";
		return false;
	}

	CBalanceTool::PATTERN_STAGE_EDIT Draft;

	if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, Draft, strOutStatus))
	{
		return false;
	}

	const auto Found = std::find_if(
		Draft.animationSlots.begin(),
		Draft.animationSlots.end(),
		[&strClipOccurrenceId](const CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
		{
			return Slot.clipOccurrenceId == strClipOccurrenceId;
		});

	// 판단 1. Draft.animationSlots의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Draft.animationSlots.end() == Found || Found->repeatUntilStageEnd || 0u == Found->playMs)
	{
		strOutStatus =
			"Duplicate rejected: select one finite Animation box; an open-ended loop must be converted to exact occurrences first.";
		return false;
	}

	CBalanceTool::ANIMATION_SLOT_EDIT Duplicate = *Found;
	Duplicate.clipOccurrenceId =
		BuildNextCompositionSlotId(Pattern.strPatternId, Stage.strStageId, Draft.animationSlots);
	Duplicate.mappingBasis = "PROJECT_AUTHORED";

	// 판단 2. 빈 배치 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (Duplicate.clipOccurrenceId.empty())
	{
		strOutStatus = "Duplicate rejected: no free stable Animation occurrence ID is available.";
		return false;
	}

	const size_t iInsertIndex = static_cast<size_t>(Found - Draft.animationSlots.begin()) + 1u;
	Draft.animationSlots.insert(Draft.animationSlots.begin() + static_cast<ptrdiff_t>(iInsertIndex), Duplicate);
	uint32_t iAnimationWallMs = 0u;

	if (!ComputeExactAnimationWallMs(Draft, iAnimationWallMs))
	{
		strOutStatus = "Duplicate rejected: the resulting Animation boxes do not have one finite exact clock.";
		return false;
	}

	if (iAnimationWallMs > Draft.durationMs)
	{
		Draft.durationMs = iAnimationWallMs;
	}

	Draft.animationEndPolicy = iAnimationWallMs == Draft.durationMs ? "EXACT" : "HOLD_LAST_POSE";

	const bool_t bOneRepeatedClip =
		Draft.animationSlots.size() > 1u && std::all_of(
												Draft.animationSlots.begin() + 1u,
												Draft.animationSlots.end(),
												[&Draft](const CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
												{
													return Slot.clip == Draft.animationSlots.front().clip;
												});

	Draft.animationRepeatCount = bOneRepeatedClip ? static_cast<uint32_t>(Draft.animationSlots.size()) : 1u;

	if (!SetValtanStageDraftWithSoundDependencyAdmission(
			m_pAnimationTool,
			m_pBalanceTool,
			m_bPatternShakesReady ? &m_PatternShakes : nullptr,
			Pattern,
			Stage,
			Draft,
			strOutStatus))
	{
		return false;
	}

	m_eDetailOwner = DETAIL_OWNER::ANIMATION;
	m_strSelectedStableId = Duplicate.clipOccurrenceId;
	Invalidate_TimelineCache();
	strOutStatus =
		"Duplicated the selected Animation box immediately after its source; the Server Stage clock now matches the exact boxes. Use Save when ready.";

	return true;
}

// 호출 위치 · CValtanActionWorkbench::Transfer_AnimationOccurrence
// 같은 단계의 애니메이션 occurrence 순서를 조정한다.
bool_t CValtanActionWorkbench::Reorder_AnimationOccurrence(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const string& strClipOccurrenceId,
	const size_t iTargetIndex,
	string& strOutStatus)
{
	if (nullptr == m_pAnimationTool || nullptr == m_pBalanceTool || strClipOccurrenceId.empty())
	{
		strOutStatus = "Animation drag requires one selected box and both typed owners.";
		return false;
	}

	CBalanceTool::PATTERN_STAGE_EDIT Draft;

	if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, Draft, strOutStatus))
	{
		return false;
	}

	const auto Found = std::find_if(
		Draft.animationSlots.begin(),
		Draft.animationSlots.end(),
		[&strClipOccurrenceId](const CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
		{
			return Slot.clipOccurrenceId == strClipOccurrenceId;
		});

	// 판단 1. Draft.animationSlots의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Draft.animationSlots.end() == Found)
	{
		strOutStatus = "Animation drag rejected: the selected box is not in the current Stage draft.";
		return false;
	}

	const size_t iSourceIndex = static_cast<size_t>(Found - Draft.animationSlots.begin());
	const size_t iClampedTarget = (std::min)(iTargetIndex, Draft.animationSlots.size() - 1u);

	if (iSourceIndex == iClampedTarget)
	{
		strOutStatus = "Animation box order is unchanged.";
		return true;
	}

	CBalanceTool::ANIMATION_SLOT_EDIT Moving = std::move(*Found);
	Draft.animationSlots.erase(Draft.animationSlots.begin() + static_cast<ptrdiff_t>(iSourceIndex));
	Draft.animationSlots.insert(
		Draft.animationSlots.begin() + static_cast<ptrdiff_t>((std::min)(iClampedTarget, Draft.animationSlots.size())),
		std::move(Moving));

	if (!SetValtanStageDraftWithSoundDependencyAdmission(
			m_pAnimationTool,
			m_pBalanceTool,
			m_bPatternShakesReady ? &m_PatternShakes : nullptr,
			Pattern,
			Stage,
			Draft,
			strOutStatus))
	{
		return false;
	}

	Invalidate_TimelineCache();
	strOutStatus =
		"Reordered the selected Animation box; linked Effect/Sound/Shake rows kept the same stable occurrence. Use Save when ready.";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Stage_TimelineGroupEdit(ValtanActionWorkbench.cpp)
// 애니메이션 occurrence를 대상 슬롯·단계로 전송하고 선택 상태를 갱신한다.
bool_t CValtanActionWorkbench::Transfer_AnimationOccurrence(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& SourceStage,
	const VALTAN_STAGE_VIEW& TargetStage,
	const string& strClipOccurrenceId,
	const size_t iTargetIndex,
	string& strOutStatus)
{
	if (SourceStage.strStageId == TargetStage.strStageId)
	{
		return Reorder_AnimationOccurrence(Pattern, SourceStage, strClipOccurrenceId, iTargetIndex, strOutStatus);
	}

	// 판단 1. m_pAnimationTool의 멤버 Get_ValtanCompositionPatternSoundDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pAnimationTool || nullptr == m_pBalanceTool || strClipOccurrenceId.empty())
	{
		strOutStatus = "Cross-Stage Animation drag requires one stable box and both typed owners.";
		return false;
	}

	CBalanceTool::PATTERN_STAGE_EDIT SourceDraft;
	CBalanceTool::PATTERN_STAGE_EDIT TargetDraft;

	if (!m_pBalanceTool
			 ->Get_ValtanStageDraft(Pattern.strPatternId, SourceStage.strStageId, SourceDraft, strOutStatus) ||
		!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, TargetStage.strStageId, TargetDraft, strOutStatus))
	{
		return false;
	}

	if (!SourceDraft.animationEditable || !TargetDraft.animationEditable || "WAIT" == TargetStage.strSequenceRole)
	{
		strOutStatus = "Cross-Stage Animation drag requires two editable non-WAIT Stage owners.";
		return false;
	}

	const size_t iSourceMatchCount = static_cast<size_t>(std::count_if(
		SourceDraft.animationSlots.begin(),
		SourceDraft.animationSlots.end(),
		[&strClipOccurrenceId](const CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
		{
			return Slot.clipOccurrenceId == strClipOccurrenceId;
		}));
	const auto Found = std::find_if(
		SourceDraft.animationSlots.begin(),
		SourceDraft.animationSlots.end(),
		[&strClipOccurrenceId](const CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
		{
			return Slot.clipOccurrenceId == strClipOccurrenceId;
		});

	if (1u != iSourceMatchCount || SourceDraft.animationSlots.end() == Found)
	{
		strOutStatus =
			"Cross-Stage Animation drag lost the exact source clipOccurrenceId: " + strClipOccurrenceId + ".";
		return false;
	}

	if (Found->repeatUntilStageEnd || 0u == Found->playMs)
	{
		strOutStatus = "Cross-Stage Animation drag requires one finite non-loop box.";
		return false;
	}

	if (1u == SourceDraft.animationSlots.size() && "WAIT" == SourceStage.strSequenceRole)
	{
		strOutStatus = "A WAIT Stage retains its typed animation policy; its last slot cannot be moved.";
		return false;
	}

	const bool_t bLinkedEffect = std::any_of(
		SourceStage.ProductCues.begin(),
		SourceStage.ProductCues.end(),
		[&strClipOccurrenceId](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue)
		{
			return !Cue.bUsesStageClock && Cue.strClipOccurrenceId == strClipOccurrenceId;
		});
	bool_t bPatternSoundDirty = false;
	string SoundStatus;
	const VALTAN_PATTERN_SOUND_CUE_DOCUMENT* const pPatternSounds =
		m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(bPatternSoundDirty, SoundStatus);

	// 판단 2. pPatternSounds의 멤버 Cues에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPatternSounds)
	{
		strOutStatus = "Cross-Stage Animation drag could not admit the Pattern Sound dependency owner: " + SoundStatus;
		return false;
	}

	const bool_t bLinkedSound = std::any_of(
		pPatternSounds->Cues.begin(),
		pPatternSounds->Cues.end(),
		[&Pattern, &SourceStage, &strClipOccurrenceId](const VALTAN_PATTERN_SOUND_CUE& Cue)
		{
			return Cue.strPatternId == Pattern.strPatternId && Cue.strStageId == SourceStage.strStageId &&
				   Cue.strClipOccurrenceId == strClipOccurrenceId;
		});

	if (!m_bPatternShakesReady)
	{
		strOutStatus = "Cross-Stage Animation drag is blocked until the Pattern Shake dependency owner is admitted: " +
					   m_strShakeStatus;
		return false;
	}

	const bool_t bLinkedShake = std::any_of(
		m_PatternShakes.Cues.begin(),
		m_PatternShakes.Cues.end(),
		[&Pattern, &SourceStage, &strClipOccurrenceId](const VALTAN_PATTERN_SHAKE_CUE& Cue)
		{
			return Cue.strPatternId == Pattern.strPatternId && Cue.strStageId == SourceStage.strStageId &&
				   Cue.strClipOccurrenceId == strClipOccurrenceId;
		});
	const auto effectV2Snapshot = CEffectV2Catalog::Get().Get_Snapshot();

	const bool_t bLinkedEffectV2 =
		!effectV2Snapshot || std::any_of(
								 effectV2Snapshot->Get_BossValtanBindings().begin(),
								 effectV2Snapshot->Get_BossValtanBindings().end(),
								 [&](const EFFECT_V2_BINDING& Binding)
								 {
									 return Binding.strPatternId == Pattern.strPatternId &&
											Binding.strStageId == SourceStage.strStageId &&
											Binding.eClockBasis == EFFECT_V2_CLOCK_BASIS::CLIP_OCCURRENCE &&
											Binding.strClipOccurrenceId == strClipOccurrenceId;
								 });

	if (bLinkedEffect || bLinkedSound || bLinkedShake || bLinkedEffectV2)
	{
		strOutStatus = "Cross-Stage Animation drag was preserved because the box owns linked " +
					   string(bLinkedEffect ? "Effect " : "") + (bLinkedEffectV2 ? "Effect V2 " : "") +
					   (bLinkedSound ? "Sound " : "") + (bLinkedShake ? "Shake " : "") +
					   "row(s). Move a dependency-free appended box or remove/retarget those exact rows first.";
		return false;
	}

	CBalanceTool::ANIMATION_SLOT_EDIT Moving = *Found;
	SourceDraft.animationSlots.erase(Found);
	TargetDraft.animationSlots.insert(
		TargetDraft.animationSlots.begin() +
			static_cast<ptrdiff_t>((std::min)(iTargetIndex, TargetDraft.animationSlots.size())),
		std::move(Moving));

	if (!NormalizeAnimationSlotDraftClock(SourceDraft, false, strOutStatus) ||
		!NormalizeAnimationSlotDraftClock(TargetDraft, true, strOutStatus))
	{
		return false;
	}

	if (!SetValtanStageDraftWithSoundDependencyAdmission(
			m_pAnimationTool,
			m_pBalanceTool,
			&m_PatternShakes,
			Pattern,
			SourceStage,
			SourceDraft,
			strOutStatus,
			0u,
			0u,
			true) ||
		!SetValtanStageDraftWithSoundDependencyAdmission(
			m_pAnimationTool,
			m_pBalanceTool,
			&m_PatternShakes,
			Pattern,
			TargetStage,
			TargetDraft,
			strOutStatus,
			0u,
			0u,
			true))
	{
		return false;
	}

	if (!m_pBalanceTool->Set_ValtanAnimationTransferDrafts(
			Pattern.strPatternId,
			SourceStage.strStageId,
			SourceDraft,
			TargetStage.strStageId,
			TargetDraft,
			strOutStatus))
	{
		return false;
	}

	m_strSelectedStageId = TargetStage.strStageId;
	m_strSelectedStableId = strClipOccurrenceId;
	m_eDetailOwner = DETAIL_OWNER::ANIMATION;
	Invalidate_TimelineCache();
	strOutStatus = "Moved the selected Animation box from " + SourceStage.strStageId + " to " + TargetStage.strStageId +
				   " as one rollback-safe two-Stage draft. Use Save when ready.";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Render_SelectedAnimationTiming(ValtanActionWorkbench_Details.cpp)
bool_t CValtanActionWorkbench::Apply_AnimationOccurrenceTiming(
	const VALTAN_PATTERN_VIEW& Pattern,
	const VALTAN_STAGE_VIEW& Stage,
	const string& strClipOccurrenceId,
	const uint32_t iSourceStartMs,
	const uint32_t iPlayMs,
	string& strOutStatus)
{
	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanStageDraft에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pBalanceTool || nullptr == m_pAnimationTool)
	{
		strOutStatus = "Animation occurrence timing requires the typed Stage and native Animation owners.";
		return false;
	}

	if ("WAIT" == Stage.strSequenceRole)
	{
		strOutStatus = "WAIT Stage timing is read-only because WAIT must remain Animation NONE.";
		return false;
	}

	CBalanceTool::PATTERN_STAGE_EDIT Draft;

	if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, Stage.strStageId, Draft, strOutStatus))
	{
		return false;
	}

	if (!Draft.animationEditable)
	{
		strOutStatus = "This Stage does not admit typed Animation occurrence timing edits.";
		return false;
	}

	const size_t iMatchCount = static_cast<size_t>(std::count_if(
		Draft.animationSlots.begin(),
		Draft.animationSlots.end(),
		[&strClipOccurrenceId](const CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
		{
			return Slot.clipOccurrenceId == strClipOccurrenceId;
		}));
	const auto Found = std::find_if(
		Draft.animationSlots.begin(),
		Draft.animationSlots.end(),
		[&strClipOccurrenceId](const CBalanceTool::ANIMATION_SLOT_EDIT& Slot)
		{
			return Slot.clipOccurrenceId == strClipOccurrenceId;
		});

	if (1u != iMatchCount || Draft.animationSlots.end() == Found)
	{
		strOutStatus = "Animation timing edit requires one exact stable clipOccurrenceId: " + strClipOccurrenceId + ".";
		return false;
	}

	if (Found->repeatUntilStageEnd && 0u != iPlayMs)
	{
		strOutStatus =
			"A LOOP_TO_STAGE_END occurrence must keep playMs=0; change the typed end policy in Details before making it finite.";
		return false;
	}

	if (Found->sourceStartMs == iSourceStartMs && Found->playMs == iPlayMs)
	{
		strOutStatus = "Animation occurrence timing is unchanged.";
		return true;
	}

	/* stable occurrence ID·clip·mapping·순서·재생률·반복 정책은 유지한다.
	   native 원본 구간과 clip을 지정한 Effect/Sound/Shake 종속 항목을 모두 승인한 뒤 공용 Balance draft를 바꾼다.
	   Stage 길이는 고정하며 EXACT playlist가 짧아진 경우 아래에서 명시적으로 HOLD_LAST_POSE로 바꾼다. */
	Found->sourceStartMs = iSourceStartMs;
	Found->playMs = iPlayMs;

	// 유한 playlist를 줄여도 저작 Server 시각은 유지한다.
	// 끝의 빈 EXACT 구간을 남기는 대신 마지막 자세를 유지한다.
	bool holdTail = false;

	if (Draft.animationEndPolicy == "EXACT")
	{
		uint64_t wall = 0u;

		for (const auto& slot : Draft.animationSlots)
		{
			// 판단 2. slot.playRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (slot.repeatUntilStageEnd || !std::isfinite(slot.playRate) || slot.playRate <= 0.0)
			{
				strOutStatus = "Finite source trim lost its exact playlist clock.";
				return false;
			}

			uint32_t play = slot.playMs;

			if (!play)
			{
				uint32_t native = 0u;

				if (!m_pAnimationTool->Resolve_ValtanCompositionNativeClipDurationMs(slot.clip, native, strOutStatus) ||
					slot.sourceStartMs >= native)
				{
					return false;
				}

				play = native - slot.sourceStartMs;
			}

			wall += static_cast<uint64_t>(std::llround(static_cast<double>(play) / slot.playRate));
		}

		holdTail = wall < Draft.durationMs;

		if (holdTail)
		{
			Draft.animationEndPolicy = "HOLD_LAST_POSE";
		}
	}

	if (!SetValtanStageDraftWithSoundDependencyAdmission(
			m_pAnimationTool,
			m_pBalanceTool,
			m_bPatternShakesReady ? &m_PatternShakes : nullptr,
			Pattern,
			Stage,
			Draft,
			strOutStatus))
	{
		return false;
	}

	strOutStatus = "Staged Animation source trim for " + strClipOccurrenceId +
				   ". Following clips ripple inside the unchanged Server Stage clock. Use Save to commit.";

	if (holdTail)
	{
		strOutStatus += " End Policy changed to HOLD_LAST_POSE for the remaining Stage tail.";
	}

	Refresh_PatternLocalPreviewAfterMutation(&Pattern, strOutStatus);

	return true;
}
NS_END
