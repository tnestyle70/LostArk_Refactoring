#include "imgui.h"
#include "Client_StdDefines.h"
#include "ToolProcessRunner.h"
#include "Animation_Tool_Internal.h"
#include "BalanceTool.h"
#include "ValtanBossTool.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "DataJson.h"
#include "Effect_RuntimeAuthority.h"
#include "ClientDeveloperTools.h"
#include "Model.h"
#include "ProjectDataRoot.h"
#include "SoundCueCatalog.h"
#include <charconv>
#include <cerrno>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <io.h>

NS_BEGIN(Client)

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Adopt_AssetName
// m_strValtanPatternCreateValidatedRequestSha256에 보관한 항목을 비운다. m_bValtanPatternCreateExactSourceSelection를 false로 되돌린다.
void CAnimation_Tool::Invalidate_ValtanPatternCreateExactSourceSelection()
{
	m_bValtanPatternCreateExactSourceSelection = false;
	m_iValtanPatternCreateSourceActionId = -1;
	m_iValtanPatternCreateSourceSequenceIndex = -1;
	m_strValtanPatternCreateValidatedRequestSha256.clear();
}

// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
void CAnimation_Tool::Render_ValtanCustomChainWindow(const shared_ptr<Engine::CModel>& pModel)
{
	const CUSTOM_CHAIN_PROFILE* pProfile = Find_CustomChainProfile(m_AssetName);

	// 판단 1. pProfile의 멤버 pWindowTitle에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pProfile)
	{
		m_bShowValtanCustomChainWindow = false;
		return;
	}

	const bool_t bContentsVisible = ImGui::Begin(pProfile->pWindowTitle, &m_bShowValtanCustomChainWindow);

	// 독립 Chain 창도 같은 Animation 도구가 소유하므로 Play 전에 입력 소유권을 돌려받는다.
	Claim_AuthoringInteraction();

	if (!bContentsVisible)
	{
		ImGui::End();
		return;
	}

	ImGui::TextWrapped(
		"Assemble a chain by hand out of the model's own clips. Seconds carry "
		"the same meaning the source cuts do: 0 plays the clip's native length, "
		"a shorter value cuts it, a longer one loops it until the step is "
		"filled. Save Animation Intake writes the review source only; it does "
		"not silently replace Server gameplay or Product presentation.");

	const bool_t bBusy =
		m_bValtanPatternPreviewPlaying || m_bValtanPatternMasterPlaying || nullptr != m_hValtanPatternCreateProcess;

	ImGui::BeginDisabled(bBusy || m_CustomChainSteps.empty());

	if (ImGui::Button("Play Chain"))
	{
		/* The transport that owns step, progress, pause and speed already
		   lives in the source reference window, so playback opens it. */
		if (Start_ValtanCustomChainPreview(pModel))
		{
			m_bShowValtanSourceReferenceWindow = true;
		}
	}

	ImGui::SameLine();

	// 판단 2. ‘Clear Steps’에 선택 입력이 들어온 프레임에만 m_CustomChainSteps의 내용을 비운다.
	if (ImGui::Button("Clear Steps"))
	{
		m_CustomChainSteps.clear();
		Invalidate_ValtanPatternCreateExactSourceSelection();
	}

	ImGui::EndDisabled();

	ImGui::SetNextItemWidth(160.f);
	ImGui::SliderFloat("Blend##customchainblend", &m_fPreviewBlendSeconds, 0.f, 0.5f, "%.3f s");

	// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Preview-only cross-fade when a step changes clip. 0 matches the "
			"product Valtan, which does not blend yet; 0.12 matches the value "
			"CCharacter already uses.");
	}

	if (!m_bCustomChainLibraryLoadAttempted)
	{
		m_bCustomChainLibraryLoadAttempted = true;
		Load_CustomChainLibrary();
	}

	ImGui::SeparatorText("Saved Animation Intake");
	ImGui::TextDisabled("%s", pProfile->pFileLabel);
	ImGui::BeginDisabled(bBusy);
	ImGui::SetNextItemWidth(160.f);

	if (ImGui::InputTextWithHint("##chainid", "chain name", m_CustomChainId, sizeof(m_CustomChainId)))
	{
		Invalidate_ValtanPatternCreateExactSourceSelection();
	}

	ImGui::SameLine();
	ImGui::SetNextItemWidth(160.f);
	ImGui::InputTextWithHint(
		"##chaintargetpattern",
		"target patternId",
		m_CustomChainTargetPatternId,
		sizeof(m_CustomChainTargetPatternId));
	ImGui::SameLine();
	ImGui::SetNextItemWidth(120.f);
	ImGui::InputTextWithHint(
		"##chaintargetstage",
		"target stageId",
		m_CustomChainTargetStageId,
		sizeof(m_CustomChainTargetStageId));

	if (ImGui::Button("Save Animation Intake"))
	{
		if ('\0' == m_CustomChainId[0])
		{
			m_strCustomChainStatus = "Save rejected: name the chain first.";
		}
		else if (m_CustomChainSteps.empty())
		{
			m_strCustomChainStatus = "Save rejected: the chain owns no step.";
		}
		else
		{
			CUSTOM_CHAIN_ENTRY Entry;
			Entry.chainId = m_CustomChainId;
			Entry.targetPatternId = m_CustomChainTargetPatternId;
			Entry.targetStageId = m_CustomChainTargetStageId;
			Entry.steps = m_CustomChainSteps;

			/* Same name replaces in place so re-saving a chain being tuned
			   does not grow a pile of near-identical entries. */
			const vector<CUSTOM_CHAIN_ENTRY> Previous = m_CustomChainLibrary;
			bool_t bReplaced = false;

			for (CUSTOM_CHAIN_ENTRY& Existing : m_CustomChainLibrary)
			{
				// 판단 4. 이번 순회의 ID 기준은 Entry이다. Existing.chainId 값이 다르면 이 항목을 건너뛴다.
				if (Existing.chainId != Entry.chainId)
				{
					continue;
				}

				Existing = Entry;
				bReplaced = true;
				break;
			}

			if (!bReplaced)
			{
				m_CustomChainLibrary.push_back(std::move(Entry));
			}

			if (!Save_CustomChainLibrary())
			{
				m_CustomChainLibrary = Previous;
			}
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Reload File"))
	{
		Load_CustomChainLibrary();
	}

	ImGui::EndDisabled();

	if (!m_strCustomChainStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strCustomChainStatus.c_str());
	}

	if (!m_CustomChainLibrary.empty())
	{
		size_t iDeleteEntry = m_CustomChainLibrary.size();
		ImGui::BeginDisabled(bBusy);

		for (size_t iEntry = 0u; iEntry < m_CustomChainLibrary.size(); ++iEntry)
		{
			const CUSTOM_CHAIN_ENTRY& Entry = m_CustomChainLibrary[iEntry];
			ImGui::PushID(static_cast<int32_t>(iEntry) + 20000);

			if (ImGui::SmallButton("Load"))
			{
				m_CustomChainSteps = Entry.steps;
				Invalidate_ValtanPatternCreateExactSourceSelection();
				snprintf(m_CustomChainId, sizeof(m_CustomChainId), "%s", Entry.chainId.c_str());
				snprintf(
					m_CustomChainTargetPatternId,
					sizeof(m_CustomChainTargetPatternId),
					"%s",
					Entry.targetPatternId.c_str());
				snprintf(
					m_CustomChainTargetStageId,
					sizeof(m_CustomChainTargetStageId),
					"%s",
					Entry.targetStageId.c_str());
				m_strCustomChainStatus = "Loaded chain " + Entry.chainId + " into the steps.";
			}

			ImGui::SameLine();

			if (ImGui::SmallButton("Delete"))
			{
				iDeleteEntry = iEntry;
			}

			ImGui::SameLine();
			ImGui::Text(
				"%s  |  %s / %s  |  %zu steps",
				Entry.chainId.c_str(),
				Entry.targetPatternId.empty() ? "-" : Entry.targetPatternId.c_str(),
				Entry.targetStageId.empty() ? "-" : Entry.targetStageId.c_str(),
				Entry.steps.size());
			ImGui::PopID();
		}

		ImGui::EndDisabled();

		if (iDeleteEntry < m_CustomChainLibrary.size())
		{
			const vector<CUSTOM_CHAIN_ENTRY> Previous = m_CustomChainLibrary;

			m_CustomChainLibrary.erase(m_CustomChainLibrary.begin() + static_cast<ptrdiff_t>(iDeleteEntry));

			if (!Save_CustomChainLibrary())
			{
				m_CustomChainLibrary = Previous;
			}
		}
	}

	Render_ValtanPatternCreatePanel();

	ImGui::SeparatorText("Steps");

	if (m_CustomChainSteps.empty())
	{
		ImGui::TextDisabled("No step yet. Add clips from the list below.");
	}
	else
	{
		f32_t fTotalSeconds = 0.f;
		size_t iRemove = m_CustomChainSteps.size();
		size_t iMoveUp = m_CustomChainSteps.size();
		size_t iMoveDown = m_CustomChainSteps.size();
		ImGui::BeginDisabled(bBusy);

		for (size_t iStep = 0u; iStep < m_CustomChainSteps.size(); ++iStep)
		{
			CUSTOM_CHAIN_STEP& Step = m_CustomChainSteps[iStep];
			ImGui::PushID(static_cast<int32_t>(iStep));
			ImGui::Text("%2zu", iStep + 1u);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(80.f);

			if (ImGui::InputFloat("##seconds", &Step.fDurationSeconds, 0.f, 0.f, "%.3f"))
			{
				Invalidate_ValtanPatternCreateExactSourceSelection();
			}

			// 판단 5. Step.fDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(Step.fDurationSeconds) || Step.fDurationSeconds < 0.f)
			{
				Step.fDurationSeconds = 0.f;
			}

			ImGui::SameLine();

			if (ImGui::SmallButton("^"))
			{
				iMoveUp = iStep;
			}

			ImGui::SameLine();

			if (ImGui::SmallButton("v"))
			{
				iMoveDown = iStep;
			}

			ImGui::SameLine();

			if (ImGui::SmallButton("x"))
			{
				iRemove = iStep;
			}

			ImGui::SameLine();
			ImGui::TextUnformatted(Step.clipName.c_str());
			fTotalSeconds += Step.fDurationSeconds;
			ImGui::PopID();
		}

		ImGui::EndDisabled();
		ImGui::Text(
			"%zu steps, %.3f s of authored length (steps left at 0 add their "
			"native length on top).",
			m_CustomChainSteps.size(),
			fTotalSeconds);

		/* The list is edited after the row loop so the vector never moves while
		   ImGui is still drawing from it. */
		if (iRemove < m_CustomChainSteps.size())
		{
			m_CustomChainSteps.erase(m_CustomChainSteps.begin() + static_cast<ptrdiff_t>(iRemove));
			Invalidate_ValtanPatternCreateExactSourceSelection();
		}
		// 판단 6. iMoveUp를 m_CustomChainSteps의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		else if (iMoveUp > 0u && iMoveUp < m_CustomChainSteps.size())
		{
			std::swap(m_CustomChainSteps[iMoveUp - 1u], m_CustomChainSteps[iMoveUp]);
			Invalidate_ValtanPatternCreateExactSourceSelection();
		}
		// 판단 6-1. 1u를 m_CustomChainSteps의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		else if (iMoveDown + 1u < m_CustomChainSteps.size())
		{
			std::swap(m_CustomChainSteps[iMoveDown], m_CustomChainSteps[iMoveDown + 1u]);
			Invalidate_ValtanPatternCreateExactSourceSelection();
		}
	}

	ImGui::SeparatorText("Clips");
	ImGui::TextDisabled(
		"Only %s* clips are listed: both Valtan bodies share that vocabulary, "
		"so a chain authored here plays on either.",
		CUSTOM_CHAIN_CLIP_PREFIX);
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint(
		"##customchainfilter",
		"filter by clip name",
		m_CustomChainFilter,
		sizeof(m_CustomChainFilter));

	ImGui::BeginDisabled(bBusy);

	if (ImGui::BeginChild(
			"##customchainclips",
			ImVec2(0.f, 260.f),
			ImGuiChildFlags_Borders,
			ImGuiWindowFlags_NoScrollWithMouse))
	{
		for (uint32_t iAnimation = 0u; iAnimation < pModel->Get_NumAnimations(); ++iAnimation)
		{
			const char_t* pName = pModel->Get_AnimationName(iAnimation);

			if (nullptr == pName || !Contains_NoCase(pName, m_CustomChainFilter))
			{
				continue;
			}

			/* The ghost body carries its own rpbf_02.ao_* clips on top of the
			   shared vocabulary. They play, but the product body has no clip of
			   that name, so authoring one into this shared document would break
			   the promotion that pins the product model. */
			if (0 != std::strncmp(pName, CUSTOM_CHAIN_CLIP_PREFIX, std::strlen(CUSTOM_CHAIN_CLIP_PREFIX)))
			{
				continue;
			}

			ImGui::PushID(static_cast<int32_t>(iAnimation));

			if (ImGui::SmallButton("+"))
			{
				CUSTOM_CHAIN_STEP Step;
				Step.clipName = pName;
				m_CustomChainSteps.push_back(std::move(Step));
				Invalidate_ValtanPatternCreateExactSourceSelection();
			}

			ImGui::SameLine();
			ImGui::TextUnformatted(pName);
			ImGui::PopID();
		}
	}

	ImGui::EndChild();
	ImGui::EndDisabled();

	ImGui::End();
}

// 호출 위치 · CAnimation_Tool::Render_ValtanCustomChainWindow
// pModel가 null인 경우 또는 CAnimationTargetService::Resolve_Model() 값이 pModel와 다른 경우 false를 반환한다. staged의 내용을 m_ValtanPatternPreviewPlaylist로 이동해 보관한다. 0.f 값을 m_fValtanPatternPreviewElapsedSeconds에 대응시켜 기록한다.
bool_t CAnimation_Tool::Start_ValtanCustomChainPreview(const shared_ptr<Engine::CModel>& pModel)
{
	if (nullptr == pModel || CAnimationTargetService::Resolve_Model() != pModel)
	{
		m_strValtanPatternPreviewStatus = "Custom chain start rejected because the animation target changed.";
		return false;
	}

	// 판단 1. m_CustomChainSteps에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (m_CustomChainSteps.empty())
	{
		m_strValtanPatternPreviewStatus = "Custom chain start rejected because it owns no step.";
		return false;
	}

	vector<VALTAN_PATTERN_PREVIEW_PLAY_ITEM> staged;
	staged.reserve(m_CustomChainSteps.size());

	const uint32_t iStepCount = static_cast<uint32_t>(m_CustomChainSteps.size());

	for (uint32_t iStep = 0u; iStep < iStepCount; ++iStep)
	{
		const CUSTOM_CHAIN_STEP& Step = m_CustomChainSteps[iStep];
		VALTAN_PATTERN_PREVIEW_PLAY_ITEM item;
		item.strPatternLabel = "Custom chain";
		item.iSequenceIndex = -1;
		item.iSequenceRepeatNumber = 1u;
		item.iSequenceRepeatCount = 1u;
		item.iSourceStepNumber = iStep + 1u;
		item.iSourceStepCount = iStepCount;
		item.strSequenceName = "Custom chain";
		item.strSequenceMode = "CUSTOM";
		item.strClipName = Step.clipName;
		item.iStepNumber = iStep + 1u;
		item.iStepCount = iStepCount;
		/* A non-positive or non-finite entry means the animator has not chosen
		   a length yet, which the playlist already reads as the native one. */
		item.fAuthoredDurationSeconds =
			std::isfinite(Step.fDurationSeconds) && Step.fDurationSeconds > 0.f ? Step.fDurationSeconds : 0.f;
		staged.push_back(std::move(item));
	}

	if (m_bValtanPatternMasterPlaying)
	{
		Reset_ValtanPatternMasterPreviewState("Valtan Pattern Master yielded to the custom chain.");
	}

	m_ValtanPatternPreviewPlaylist = std::move(staged);
	m_iValtanPatternPreviewItem = 0u;
	m_bValtanPatternPreviewPlaying = true;
	m_bValtanPatternPreviewPaused = false;
	m_fValtanPatternPreviewElapsedSeconds = 0.f;
	m_ValtanPatternPreviewModel = pModel;
	m_iValtanPatternPreviewTargetGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	m_iValtanSequenceSelected = -1;
	m_fValtanPatternHitTimelineBaseSeconds = 0.f;
	m_strValtanPatternPreviewStatus = "Playing the custom chain: " + std::to_string(iStepCount) + " steps.";

	return Activate_ValtanPatternPreviewItem(pModel);
}

// 호출 위치 · CAnimation_Tool::Save_CustomChainLibrary
// CProjectDataRoot::Resolve( std::filesystem::path(L"Valtan") / pProfile->pFileName) 경로를 조합해 호출 측이 사용할 파일 위치를 반환한다.
std::filesystem::path CAnimation_Tool::Get_CustomChainFilePath() const
{
	const CUSTOM_CHAIN_PROFILE* pProfile = Find_CustomChainProfile(m_AssetName);

	// 판단 1. pProfile의 멤버 pFileName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pProfile)
	{
		return std::filesystem::path{};
	}

	return CProjectDataRoot::Resolve(std::filesystem::path(L"Valtan") / pProfile->pFileName);
}

// 호출 위치 · CAnimation_Tool::Read_CustomChainDocument
// text에서 schema, formatVersion, bossArchetypeId 등의 값을 staged에 준비한다. 검증에 성공했을 때 완성한 값을 Out로 옮긴다.
bool_t CAnimation_Tool::Parse_CustomChainDocument(
	const string& text, vector<CUSTOM_CHAIN_ENTRY>& Out, string& strOutError) const
{
	DATA_JSON_VALUE root;
	string error;

	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 root의 JSON 형식을 먼저 확인한다.
	if (!CDataJson::Parse(text, root, error) || !root.Is_Object())
	{
		strOutError = "document is unreadable: " + error;
		return false;
	}

	const DATA_JSON_VALUE* pSchema = root.Find("schema");
	const DATA_JSON_VALUE* pVersion = root.Find("formatVersion");
	const DATA_JSON_VALUE* pBoss = root.Find("bossArchetypeId");
	const DATA_JSON_VALUE* pEncounter = root.Find("encounterId");
	const DATA_JSON_VALUE* pChains = root.Find("chains");

	// 판단 2. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (5u != root.Get_Object().size() || nullptr == pSchema || !pSchema->Is_String() ||
		pSchema->Get_String() != "lostark.valtan-pattern-presentation-debug" || nullptr == pVersion ||
		!pVersion->Is_Number() || 1.0 != pVersion->Get_Number() || nullptr == pBoss || !pBoss->Is_String() ||
		pBoss->Get_String() != "BOSS_VALTAN" || nullptr == pEncounter || !pEncounter->Is_String() ||
		pEncounter->Get_String() != "ENCOUNTER_VALTAN" || nullptr == pChains || !pChains->Is_Array())
	{
		strOutError = "document header/version/owner or chain array is invalid";
		return false;
	}

	/* Every row is strict and the result is staged first.  Skipping one broken
	   chain/occurrence would turn a malformed owner into a valid-looking partial
	   library and a later Save would permanently erase the skipped data. */
	vector<CUSTOM_CHAIN_ENTRY> staged;
	unordered_set<string> chainIds;
	unordered_set<string> occurrenceIds;

	for (size_t iChain = 0u; iChain < pChains->Get_Array().size(); ++iChain)
	{
		const DATA_JSON_VALUE& Chain = pChains->Get_Array()[iChain];

		if (!Chain.Is_Object() || 4u != Chain.Get_Object().size())
		{
			strOutError = "chain[" + std::to_string(iChain) + "] is not an exact object";
			return false;
		}

		const DATA_JSON_VALUE* pId = Chain.Find("chainId");
		const DATA_JSON_VALUE* pPattern = Chain.Find("targetPatternId");
		const DATA_JSON_VALUE* pStage = Chain.Find("targetStageId");
		const DATA_JSON_VALUE* pAnimation = Chain.Find("animation");

		if (nullptr == pId || !pId->Is_String() || pId->Get_String().empty() ||
			!chainIds.insert(pId->Get_String()).second || nullptr == pPattern || !pPattern->Is_String() ||
			nullptr == pStage || !pStage->Is_String() || nullptr == pAnimation || !pAnimation->Is_Object() ||
			3u != pAnimation->Get_Object().size())
		{
			strOutError =
				"chain[" + std::to_string(iChain) + "] has an invalid/duplicate identity, target, or animation";
			return false;
		}

		const DATA_JSON_VALUE* pEndPolicy = pAnimation->Find("endPolicy");
		const DATA_JSON_VALUE* pRepeatCount = pAnimation->Find("repeatCount");
		const DATA_JSON_VALUE* pOccurrences = pAnimation->Find("occurrences");

		if (nullptr == pEndPolicy || !pEndPolicy->Is_String() ||
			(pEndPolicy->Get_String() != "EXACT" && pEndPolicy->Get_String() != "NATIVE_CLIP_LENGTHS" &&
			 pEndPolicy->Get_String() != "NONE") ||
			nullptr == pRepeatCount || !pRepeatCount->Is_Number() || !std::isfinite(pRepeatCount->Get_Number()) ||
			std::floor(pRepeatCount->Get_Number()) != pRepeatCount->Get_Number() || nullptr == pOccurrences ||
			!pOccurrences->Is_Array() || (pOccurrences->Get_Array().empty() != (pEndPolicy->Get_String() == "NONE")) ||
			pOccurrences->Get_Array().size() > 64u ||
			pRepeatCount->Get_Number() != static_cast<double>(pOccurrences->Get_Array().size()))
		{
			strOutError =
				"chain[" + std::to_string(iChain) + "] has an invalid end policy, repeat count, or occurrence array";
			return false;
		}

		CUSTOM_CHAIN_ENTRY Entry;
		Entry.chainId = pId->Get_String();
		Entry.targetPatternId = pPattern->Get_String();
		Entry.targetStageId = pStage->Get_String();

		for (size_t iOccurrence = 0u; iOccurrence < pOccurrences->Get_Array().size(); ++iOccurrence)
		{
			const DATA_JSON_VALUE& Occurrence = pOccurrences->Get_Array()[iOccurrence];

			if (!Occurrence.Is_Object() || 7u != Occurrence.Get_Object().size())
			{
				strOutError = "chain[" + std::to_string(iChain) + "].occurrence[" + std::to_string(iOccurrence) +
							  "] is not an exact object";
				return false;
			}

			const DATA_JSON_VALUE* pOccurrenceId = Occurrence.Find("clipOccurrenceId");
			const DATA_JSON_VALUE* pClip = Occurrence.Find("clip");
			const DATA_JSON_VALUE* pMappingBasis = Occurrence.Find("mappingBasis");
			const DATA_JSON_VALUE* pSourceStart = Occurrence.Find("sourceStartMs");
			const DATA_JSON_VALUE* pPlayMs = Occurrence.Find("playMs");
			const DATA_JSON_VALUE* pPlayRate = Occurrence.Find("playRate");
			const DATA_JSON_VALUE* pRepeatUntilStageEnd = Occurrence.Find("repeatUntilStageEnd");

			// 판단 3. occurrenceIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			// 실패 조건 1. 발생 ID·클립·매핑 기준을 먼저 읽고 중복을 검사한다.
			// 실패 조건 2. 원본 시작과 재생 시각은 유한한 정수 밀리초, 재생률은 양수이며 반복 옵션은 불리언이어야 한다.
			if (nullptr == pOccurrenceId || !pOccurrenceId->Is_String() || pOccurrenceId->Get_String().empty() ||
				!occurrenceIds.insert(pOccurrenceId->Get_String()).second || nullptr == pClip || !pClip->Is_String() ||
				pClip->Get_String().empty() || nullptr == pMappingBasis || !pMappingBasis->Is_String() ||
				pMappingBasis->Get_String() != "PROJECT_AUTHORED" || nullptr == pSourceStart ||
				!pSourceStart->Is_Number() || !std::isfinite(pSourceStart->Get_Number()) ||
				std::floor(pSourceStart->Get_Number()) != pSourceStart->Get_Number() ||
				pSourceStart->Get_Number() < 0.0 || nullptr == pPlayMs || !pPlayMs->Is_Number() ||
				!std::isfinite(pPlayMs->Get_Number()) || std::floor(pPlayMs->Get_Number()) != pPlayMs->Get_Number() ||
				pPlayMs->Get_Number() < 0.0 ||
				pPlayMs->Get_Number() > static_cast<double>((numeric_limits<int32_t>::max)()) || nullptr == pPlayRate ||
				!pPlayRate->Is_Number() || !std::isfinite(pPlayRate->Get_Number()) || pPlayRate->Get_Number() <= 0.0 ||
				nullptr == pRepeatUntilStageEnd || !pRepeatUntilStageEnd->Is_Boolean())
			{
				strOutError = "chain[" + std::to_string(iChain) + "].occurrence[" + std::to_string(iOccurrence) +
							  "] has invalid identity, clip, timing, rate, or loop fields";
				return false;
			}

			CUSTOM_CHAIN_STEP Step;
			Step.clipName = pClip->Get_String();
			Step.fDurationSeconds = static_cast<f32_t>(pPlayMs->Get_Number()) * 0.001f;
			Entry.steps.push_back(std::move(Step));
		}

		staged.push_back(std::move(Entry));
	}

	Out = std::move(staged);
	strOutError.clear();

	return true;
}

// 호출 위치 · CAnimation_Tool::Load_CustomChainLibrary
// source에서 사용자 체인 파일을 바이너리로 읽고 내용은 공통 체인 문서 파서로 넘긴다.
bool_t CAnimation_Tool::Read_CustomChainDocument(
	const std::filesystem::path& source, vector<CUSTOM_CHAIN_ENTRY>& Out, string& strOutError) const
{
	FILE* file = nullptr;

	// 판단 1. CAnimation_Tool::Load_CustomChainLibrary에서 이 반환값을 받으면 m_strCustomChainStatus 값을 갱신한다.
	if (0 != _wfopen_s(&file, source.c_str(), L"rb") || nullptr == file)
	{
		strOutError = "could not open " + source.filename().string();
		return false;
	}

	string text;
	char_t buffer[4096]{};
	size_t read = 0u;

	while (0u < (read = fread(buffer, 1u, sizeof(buffer), file)))
	{
		text.append(buffer, read);
	}

	fclose(file);

	return Parse_CustomChainDocument(text, Out, strOutError);
}

// 기본 사용자 체인 파일 경로를 구해 경로를 받는 로드 함수에 넘긴다.
// 직접 호출 위치 · CAnimation_Tool::Render_ValtanCustomChainWindow(Animation_Tool_PatternAuthoring.cpp).
bool_t CAnimation_Tool::Load_CustomChainLibrary()
{
	return Load_CustomChainLibrary(Get_CustomChainFilePath());
}

// 지정 경로에서 사용자 체인 목록을 읽는다. 경로가 비었을 때는 라이브러리를 비우고 사용할 수 없는 이유를 기록한다.
// 직접 호출 위치 · CAnimation_Tool::Load_ValtanCustomChainLibrary(Animation_Tool_PatternAuthoring.cpp).
bool_t CAnimation_Tool::Load_CustomChainLibrary(const std::filesystem::path& source)
{
	// 판단 1. source에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (source.empty())
	{
		m_CustomChainLibrary.clear();
		m_strCustomChainStatus = "Custom chains are not admitted for this target.";
		return false;
	}

	error_code existsError;

	if (!std::filesystem::exists(source, existsError) || existsError)
	{
		/* Nothing saved yet is the normal first state, not a failure. */
		m_CustomChainLibrary.clear();
		m_strCustomChainStatus.clear();
		return true;
	}

	vector<CUSTOM_CHAIN_ENTRY> staged;
	string error;

	if (!Read_CustomChainDocument(source, staged, error))
	{
		m_strCustomChainStatus = "Debug chain file rejected; saved chains preserved: " + error;
		return false;
	}

	m_CustomChainLibrary = std::move(staged);
	m_strCustomChainStatus = "Loaded " + std::to_string(m_CustomChainLibrary.size()) + " saved chains.";

	return true;
}

// 대표 호출 위치 · CAnimation_Tool::Poll_ValtanPatternCreateCommand
// Load_CustomChainLibrary의 처리 결과를 호출자가 받는 반환값으로 전달한다.
bool_t CAnimation_Tool::Load_ValtanCustomChainLibrary()
{
	// Composition owns a Valtan intake even before a preview model is selected.
	// Keep that source identity independent of Animation Tool's current asset.
	const CUSTOM_CHAIN_PROFILE* const pProfile = Find_CustomChainProfile("Valtan");

	return Load_CustomChainLibrary(
		nullptr == pProfile ? std::filesystem::path{}
							: CProjectDataRoot::Resolve(std::filesystem::path(L"Valtan") / pProfile->pFileName));
}

// 호출 위치 · CAnimation_Tool::Render_ValtanCustomChainWindow
// 변경 내용을 temporary 임시 파일에 쓴 뒤 destination 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t CAnimation_Tool::Save_CustomChainLibrary()
{
	const std::filesystem::path destination = Get_CustomChainFilePath();
	const CUSTOM_CHAIN_PROFILE* pProfile = Find_CustomChainProfile(m_AssetName);

	// 판단 1. pProfile의 멤버 pOccurrencePrefix에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (destination.empty() || nullptr == pProfile)
	{
		m_strCustomChainStatus = "Save rejected: custom chains are not admitted for this target.";
		return false;
	}

	SCOPED_VALTAN_PATTERN_TRANSACTION_LOCK TransactionLock;
	string strLockError;

	if (!TransactionLock.Try_Acquire(CProjectDataRoot::Get().parent_path(), strLockError))
	{
		m_strCustomChainStatus = "Save rejected before mutation: " + strLockError +
								 ". The in-memory chain and previous source bytes were preserved.";
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(destination.parent_path(), directoryError);

	if (directoryError)
	{
		m_strCustomChainStatus = "Save failed to create the Data directory: " + directoryError.message();
		return false;
	}

	std::filesystem::path temporary = destination;
	temporary += L".tmp";
	error_code removeError;
	std::filesystem::remove(temporary, removeError);

	FILE* file = nullptr;

	if (0 != _wfopen_s(&file, temporary.c_str(), L"wb") || nullptr == file)
	{
		m_strCustomChainStatus = "Save failed to open a temporary file; previous chains preserved.";
		return false;
	}

	bool_t bWritten = 0 <= fprintf(
							   file,
							   "{\n"
							   "  \"schema\": \"lostark.valtan-pattern-presentation-debug\",\n"
							   "  \"formatVersion\": 1,\n"
							   "  \"bossArchetypeId\": \"BOSS_VALTAN\",\n"
							   "  \"encounterId\": \"ENCOUNTER_VALTAN\",\n"
							   "  \"chains\": [\n");

	for (size_t iChain = 0u; iChain < m_CustomChainLibrary.size(); ++iChain)
	{
		const CUSTOM_CHAIN_ENTRY& Entry = m_CustomChainLibrary[iChain];

		/* A step left at zero has no authored wall, so the chain cannot claim
		   it fills a Server stage exactly. The distinction is recorded rather
		   than guessed away, because merging it is a decision, not a rename. */
		bool_t bEveryStepAuthored = true;

		for (const CUSTOM_CHAIN_STEP& Step : Entry.steps)
		{
			if (Step.fDurationSeconds <= 0.f)
			{
				bEveryStepAuthored = false;
			}
		}

		bWritten = bWritten && 0 <= fprintf(
										file,
										"    {\n"
										"      \"chainId\": \"%s\",\n"
										"      \"targetPatternId\": \"%s\",\n"
										"      \"targetStageId\": \"%s\",\n"
										"      \"animation\": {\n"
										"        \"endPolicy\": \"%s\",\n"
										"        \"repeatCount\": %zu,\n"
										"        \"occurrences\": [\n",
										CDataJson::Escape(Entry.chainId).c_str(),
										CDataJson::Escape(Entry.targetPatternId).c_str(),
										CDataJson::Escape(Entry.targetStageId).c_str(),
										Entry.steps.empty()  ? "NONE"
										: bEveryStepAuthored ? "EXACT"
															 : "NATIVE_CLIP_LENGTHS",
										Entry.steps.size());

		for (size_t iStep = 0u; iStep < Entry.steps.size(); ++iStep)
		{
			const CUSTOM_CHAIN_STEP& Step = Entry.steps[iStep];
			const int32_t iPlayMs = static_cast<int32_t>(std::lround(Step.fDurationSeconds * 1000.f));
			bWritten = bWritten && 0 <= fprintf(
											file,
											"          {\n"
											"            \"clipOccurrenceId\": \"%s.%s.clip.%02zu\",\n"
											"            \"clip\": \"%s\",\n"
											"            \"mappingBasis\": \"PROJECT_AUTHORED\",\n"
											"            \"sourceStartMs\": 0,\n"
											"            \"playMs\": %d,\n"
											"            \"playRate\": 1.0,\n"
											"            \"repeatUntilStageEnd\": false\n"
											"          }%s\n",
											pProfile->pOccurrencePrefix,
											CDataJson::Escape(Entry.chainId).c_str(),
											iStep + 1u,
											CDataJson::Escape(Step.clipName).c_str(),
											iPlayMs < 0 ? 0 : iPlayMs,
											iStep + 1u == Entry.steps.size() ? "" : ",");
		}

		bWritten = bWritten && 0 <= fprintf(
										file,
										"        ]\n"
										"      }\n"
										"    }%s\n",
										iChain + 1u == m_CustomChainLibrary.size() ? "" : ",");
	}

	bWritten = bWritten && 0 <= fprintf(file, "  ]\n}\n");

	const bool_t bClosed = 0 == fclose(file);

	if (!bWritten || !bClosed)
	{
		error_code cleanupError;
		std::filesystem::remove(temporary, cleanupError);
		m_strCustomChainStatus = "Save failed while writing; previous chains preserved.";
		return false;
	}

	if (FALSE ==
		MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		const DWORD iReplaceError = GetLastError();
		error_code cleanupError;
		std::filesystem::remove(temporary, cleanupError);
		m_strCustomChainStatus = "Save failed to atomically replace the file; previous chains "
								 "preserved. Win32 error " +
								 std::to_string(iReplaceError) + ".";
		return false;
	}

	m_strCustomChainStatus =
		"Saved " + std::to_string(m_CustomChainLibrary.size()) + " chains to " + destination.filename().string() + ".";

	return true;
}

// 대표 호출 위치 · CAnimation_Tool::Render_ValtanCustomChainWindow
// 화면의 “Create Pattern” 항목의 입력 분기에서 GetSystemTimeAsFileTime를 호출해 편집 명령을 적용한다.
void CAnimation_Tool::Render_ValtanPatternCreatePanel()
{
	ImGui::SeparatorText("Create New Pattern");

	if (2 == m_iValtanPatternCreateSourceKind)
	{
		const bool_t bBusy = nullptr != m_hValtanPatternCreateProcess;
		const bool_t bDirty =
			nullptr == m_pBalanceTool || m_pBalanceTool->Is_ValtanDraftDirty() || Is_ValtanDocumentDirty();
		string SourceRevision, SourceStatus;
		const bool_t bAdmitted = nullptr != m_pBalanceTool &&
								 m_pBalanceTool->Get_ValtanCanonicalSourceRevision(SourceRevision, SourceStatus) &&
								 !m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() &&
								 !m_pBalanceTool->Is_ServerRuntimeSetPublishRunning();

		ImGui::TextWrapped(
			"Enter a name to create an empty Pattern, then append Animation clips, Effects, Sounds and Colliders in the Sequencer.");
		ImGui::BeginDisabled(bBusy);
		ImGui::SetNextItemWidth(360.f);
		ImGui::InputTextWithHint(
			"Pattern name",
			"Korean or English name",
			m_ValtanPatternCreateDisplayName,
			sizeof(m_ValtanPatternCreateDisplayName));
		ImGui::BeginDisabled(bDirty || !bAdmitted || '\0' == m_ValtanPatternCreateDisplayName[0]);

		// 판단 1. ‘Create Pattern’에 선택 입력이 들어온 프레임에만 GetSystemTimeAsFileTime을 호출한다.
		if (ImGui::Button("Create Pattern"))
		{
			// Identity is allocated once for this request; display text is not a key.
			FILETIME Time{};

			GetSystemTimeAsFileTime(&Time);
			ULARGE_INTEGER Stamp{};
			Stamp.LowPart = Time.dwLowDateTime;
			Stamp.HighPart = Time.dwHighDateTime;

			const string Id =
				"VALTAN_AUTHORED_" + std::to_string(Stamp.QuadPart) + "_" + std::to_string(GetCurrentProcessId());

			snprintf(m_ValtanPatternCreatePatternId, sizeof(m_ValtanPatternCreatePatternId), "%s", Id.c_str());
			m_iValtanPatternCreateTargetPolicy = 0;
			m_iValtanPatternCreateAimPolicy = 0;
			(void)Start_ValtanPatternCreateCommand(true);
		}

		ImGui::EndDisabled();

		if (ImGui::Button("Import Animation Sequence..."))
		{
			m_iValtanPatternCreateSourceKind = 0;
			m_ValtanPatternCreatePatternId[0] = '\0';
			m_strValtanPatternCreateValidatedRequestSha256.clear();
		}

		ImGui::EndDisabled();

		if (bDirty)
		{
			ImGui::TextWrapped("Save the current Pattern edits before creating another Pattern.");
		}

		if (!bAdmitted)
		{
			ImGui::TextWrapped("Load the current Pattern data before creating a Pattern.");
		}

		if (!m_strValtanPatternCreateStatus.empty())
		{
			ImGui::TextWrapped("%s", m_strValtanPatternCreateStatus.c_str());
		}

		if (!m_strValtanPatternCreateDiagnostic.empty() && ImGui::CollapsingHeader("Create process diagnostic"))
		{
			ImGui::TextWrapped("%s", m_strValtanPatternCreateDiagnostic.c_str());
		}

		return;
	}

	ImGui::BeginDisabled(nullptr != m_hValtanPatternCreateProcess);

	if (ImGui::Button("Create an empty Pattern instead"))
	{
		m_iValtanPatternCreateSourceKind = 2;
		m_strValtanPatternCreateValidatedRequestSha256.clear();
	}

	ImGui::EndDisabled();

	if (2 == m_iValtanPatternCreateSourceKind)
	{
		return;
	}

	ImGui::TextWrapped(
		"Promote one reviewed Animation Intake chain into a new test-only "
		"Valtan pattern. Validate performs the full staged transaction without "
		"writing. Apply is enabled only for those exact validated request bytes.");
	ImGui::TextDisabled(
		"Defaults: MANUAL_SERVER_TEST / TEST_ONLY; hit, motion and "
		"special gameplay logic remain NONE until authored by their typed owners.");

	const bool_t bBusy = nullptr != m_hValtanPatternCreateProcess;

	ImGui::BeginDisabled(bBusy);

	const char_t* const SourceKinds[] = {"Current assembled chain", "Saved intake chain"};
	ImGui::SetNextItemWidth(240.f);

	if (ImGui::Combo(
			"Intake source",
			&m_iValtanPatternCreateSourceKind,
			SourceKinds,
			static_cast<int32_t>(std::size(SourceKinds))))
	{
		m_strValtanPatternCreateValidatedRequestSha256.clear();
	}

	m_iValtanPatternCreateSourceKind = std::clamp(m_iValtanPatternCreateSourceKind, 0, 1);

	if (1 == m_iValtanPatternCreateSourceKind)
	{
		if (m_CustomChainLibrary.empty())
		{
			ImGui::TextColored(
				ImVec4(1.f, 0.6f, 0.25f, 1.f),
				"No saved intake chain is available. Save or Reload Animation Intake first.");
		}
		else
		{
			m_iValtanPatternCreateSavedIndex =
				std::clamp(m_iValtanPatternCreateSavedIndex, 0, static_cast<int32_t>(m_CustomChainLibrary.size() - 1u));

			const CUSTOM_CHAIN_ENTRY& Selected =
				m_CustomChainLibrary[static_cast<size_t>(m_iValtanPatternCreateSavedIndex)];

			ImGui::SetNextItemWidth(360.f);

			if (ImGui::BeginCombo("Saved intake chain", Selected.chainId.c_str()))
			{
				for (size_t iChain = 0u; iChain < m_CustomChainLibrary.size(); ++iChain)
				{
					const bool_t bSelected = iChain == static_cast<size_t>(m_iValtanPatternCreateSavedIndex);

					if (ImGui::Selectable(m_CustomChainLibrary[iChain].chainId.c_str(), bSelected))
					{
						m_iValtanPatternCreateSavedIndex = static_cast<int32_t>(iChain);
						m_strValtanPatternCreateValidatedRequestSha256.clear();
					}

					if (bSelected)
					{
						ImGui::SetItemDefaultFocus();
					}
				}

				ImGui::EndCombo();
			}

			ImGui::TextDisabled("Selected: %s | %zu clips", Selected.chainId.c_str(), Selected.steps.size());
		}
	}
	else
	{
		ImGui::TextDisabled(
			"Current assembled chain: %s | %zu clips",
			'\0' == m_CustomChainId[0] ? "<name required>" : m_CustomChainId,
			m_CustomChainSteps.size());
	}

	ImGui::SetNextItemWidth(360.f);

	if (ImGui::InputTextWithHint(
			"Stable patternId",
			"VALTAN_MY_NEW_PATTERN",
			m_ValtanPatternCreatePatternId,
			sizeof(m_ValtanPatternCreatePatternId)))
	{
		m_strValtanPatternCreateValidatedRequestSha256.clear();
	}

	ImGui::SetNextItemWidth(360.f);

	if (ImGui::InputTextWithHint(
			"Display name",
			"Korean or English authoring label",
			m_ValtanPatternCreateDisplayName,
			sizeof(m_ValtanPatternCreateDisplayName)))
	{
		m_strValtanPatternCreateValidatedRequestSha256.clear();
	}

	ImGui::SetNextItemWidth(200.f);

	if (ImGui::SliderInt("Authoring phase", &m_iValtanPatternCreateAuthoringPhase, 1, 3))
	{
		m_strValtanPatternCreateValidatedRequestSha256.clear();
	}

	ImGui::SetNextItemWidth(300.f);

	if (ImGui::Combo(
			"Target policy",
			&m_iValtanPatternCreateTargetPolicy,
			VALTAN_PATTERN_CREATE_TARGET_POLICIES.data(),
			static_cast<int32_t>(VALTAN_PATTERN_CREATE_TARGET_POLICIES.size())))
	{
		m_strValtanPatternCreateValidatedRequestSha256.clear();
	}

	ImGui::SetNextItemWidth(300.f);

	if (ImGui::Combo(
			"Aim policy",
			&m_iValtanPatternCreateAimPolicy,
			VALTAN_PATTERN_CREATE_AIM_POLICIES.data(),
			static_cast<int32_t>(VALTAN_PATTERN_CREATE_AIM_POLICIES.size())))
	{
		m_strValtanPatternCreateValidatedRequestSha256.clear();
	}

	ImGui::EndDisabled();

	if ((0 == m_iValtanPatternCreateTargetPolicy) != (0 == m_iValtanPatternCreateAimPolicy))
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.6f, 0.25f, 1.f),
			"Target and Aim must both be NONE or both select a lock policy.");
	}

	const bool_t bBalanceDirty = nullptr == m_pBalanceTool || m_pBalanceTool->Is_ValtanDraftDirty();
	const bool_t bOtherValtanOwnerDirty = Is_ValtanDocumentDirty();
	const bool_t bMutationAdmitted = Can_MutateValtanView(m_eValtanPatternMasterAdmission);

	if (bBalanceDirty || bOtherValtanOwnerDirty)
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.6f, 0.25f, 1.f),
			"Apply blocked: save or discard every Balance / Valtan Animation-Sound owner draft first. Validate remains read-only.");
	}

	if (!bMutationAdmitted)
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.6f, 0.25f, 1.f),
			"Create blocked: Pattern data is %s. Load the current data before saving.",
			ValtanPatternMasterAdmissionLabel());
	}

	ImGui::BeginDisabled(bBusy);

	if (ImGui::Button("Validate Create Request"))
	{
		(void)Start_ValtanPatternCreateCommand(false);
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(
		m_strValtanPatternCreateValidatedRequestSha256.empty() || bBalanceDirty || bOtherValtanOwnerDirty ||
		!bMutationAdmitted);

	if (ImGui::Button("Apply Create Pattern"))
	{
		(void)Start_ValtanPatternCreateCommand(true);
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();

	if (!m_strValtanPatternCreateValidatedRequestSha256.empty())
	{
		ImGui::TextColored(
			ImVec4(0.35f, 0.9f, 0.45f, 1.f),
			"VALIDATED request SHA-256: %s",
			m_strValtanPatternCreateValidatedRequestSha256.c_str());
	}

	if (!m_strValtanPatternCreateStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strValtanPatternCreateStatus.c_str());
	}

	if (!m_ValtanPatternCreateRequestPath.empty())
	{
		ImGui::TextDisabled("Request file (preserved): %s", m_ValtanPatternCreateRequestPath.string().c_str());
	}

	if (!m_ValtanPatternCreateDiagnosticPath.empty())
	{
		ImGui::TextDisabled("Diagnostic file (preserved): %s", m_ValtanPatternCreateDiagnosticPath.string().c_str());
	}

	if (m_bValtanPatternCreateHasExitCode)
	{
		ImGui::TextDisabled("Last exit code: %u", m_iValtanPatternCreateExitCode);
	}

	if (!m_strValtanPatternCreateDiagnostic.empty() && ImGui::CollapsingHeader("Create process diagnostic"))
	{
		ImGui::TextWrapped("%s", m_strValtanPatternCreateDiagnostic.c_str());
	}
}

// 호출 위치 · CAnimation_Tool::Start_ValtanPatternCreateCommand
// strOutRequest를 JSON 값 Verification으로 해석한다. 해석 오류는 strParseError에 전달한다.
bool_t CAnimation_Tool::Build_ValtanPatternCreateRequest(string& strOutRequest, string& strOutError) const
{
	strOutRequest.clear();
	strOutError.clear();

	const string strPatternId = m_ValtanPatternCreatePatternId;
	const string strDisplayName = m_ValtanPatternCreateDisplayName;

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StablePatternAuthoringId(strPatternId))
	{
		strOutError = "patternId must be a 1..160 character stable ID [A-Za-z0-9_.-].";
		return false;
	}

	const size_t iDisplayFirst = strDisplayName.find_first_not_of(" \t\r\n");
	const size_t iDisplayLast = strDisplayName.find_last_not_of(" \t\r\n");

	if (strDisplayName.empty() || 0u != iDisplayFirst || iDisplayLast != strDisplayName.size() - 1u)
	{
		strOutError = "Display name must be non-empty and trimmed.";
		return false;
	}

	if (m_iValtanPatternCreateAuthoringPhase < 1 || m_iValtanPatternCreateAuthoringPhase > 3 ||
		m_iValtanPatternCreateTargetPolicy < 0 ||
		static_cast<size_t>(m_iValtanPatternCreateTargetPolicy) >= VALTAN_PATTERN_CREATE_TARGET_POLICIES.size() ||
		m_iValtanPatternCreateAimPolicy < 0 ||
		static_cast<size_t>(m_iValtanPatternCreateAimPolicy) >= VALTAN_PATTERN_CREATE_AIM_POLICIES.size())
	{
		strOutError = "Create New Pattern policy or phase selection is invalid.";
		return false;
	}

	if ((0 == m_iValtanPatternCreateTargetPolicy) != (0 == m_iValtanPatternCreateAimPolicy))
	{
		strOutError = "Target and Aim must both be NONE or both select a lock policy.";
		return false;
	}

	/* Create Pattern is a Valtan data transaction and must remain usable from
	   the data-only Composition Workbench before an Arena Clone/model has
	   populated m_AssetName.  Its backend owns this one fixed intake source. */
	const std::filesystem::path SourcePath =
		CProjectDataRoot::Resolve(std::filesystem::path(L"Valtan") / L"Valtan.presentation.debug.json");
	string strSourceBytes;

	// 판단 2. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (SourcePath.empty())
	{
		strOutError = "Could not resolve Data/Valtan/Valtan.presentation.debug.json for Create Pattern.";
		return false;
	}

	if (!Read_BoundedFile(SourcePath, VALTAN_PATTERN_CREATE_MAX_DIAGNOSTIC_BYTES, strSourceBytes, strOutError))
	{
		strOutError = "Could not read the exact Animation Intake source: " + strOutError;
		return false;
	}

	const string strSourceSha256 = CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(strSourceBytes);

	if (!Is_LowerSha256(strSourceSha256))
	{
		strOutError = "Could not compute the Animation Intake source SHA-256.";
		return false;
	}

	ostringstream Request;
	Request << R"json({
  "schema": "lostark.valtan-animation-pattern-create-request",
  "formatVersion": 1,
  "expectedSourceSha256": ")json"
			<< strSourceSha256 << R"json(",
  "patternId": ")json"
			<< CDataJson::Escape(strPatternId) << R"json(",
  "displayName": ")json"
			<< CDataJson::Escape(strDisplayName) << R"json(",
  "authoringPhase": )json"
			<< m_iValtanPatternCreateAuthoringPhase << R"json(,
  "targetPolicy": ")json"
			<< VALTAN_PATTERN_CREATE_TARGET_POLICIES[static_cast<size_t>(m_iValtanPatternCreateTargetPolicy)]
			<< R"json(",
  "aimPolicy": ")json"
			<< VALTAN_PATTERN_CREATE_AIM_POLICIES[static_cast<size_t>(m_iValtanPatternCreateAimPolicy)] << R"json(",
  "intakeChain": )json";

	if (2 == m_iValtanPatternCreateSourceKind)
	{
		Request << R"json({"selectionKind": "EMPTY_PATTERN"}
})json";
	}
	else if (1 == m_iValtanPatternCreateSourceKind)
	{
		// 판단 3. m_iValtanPatternCreateSavedIndex가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
		if (m_CustomChainLibrary.empty() || m_iValtanPatternCreateSavedIndex < 0 ||
			static_cast<size_t>(m_iValtanPatternCreateSavedIndex) >= m_CustomChainLibrary.size())
		{
			strOutError = "Select one saved intake chain.";
			return false;
		}

		const CUSTOM_CHAIN_ENTRY& Entry = m_CustomChainLibrary[static_cast<size_t>(m_iValtanPatternCreateSavedIndex)];

		if (!Is_StablePatternAuthoringId(Entry.chainId))
		{
			strOutError = "The selected saved chain has an invalid stable ID.";
			return false;
		}

		Request << R"json({
    "selectionKind": "SAVED_INTAKE_CHAIN",
    "sourceChainId": ")json"
				<< CDataJson::Escape(Entry.chainId) << R"json("
  }
})json";
	}
	else
	{
		const string strChainId = m_CustomChainId;

		if (!Is_StablePatternAuthoringId(strChainId))
		{
			strOutError = "Current assembled chain needs a stable chain name before validation.";
			return false;
		}

		if (m_CustomChainSteps.empty() || m_CustomChainSteps.size() > 64u)
		{
			strOutError = "Current assembled chain must contain 1..64 clips.";
			return false;
		}

		Request << R"json({
    "selectionKind": "CURRENT_CHAIN",
)json";

		if (m_bValtanPatternCreateExactSourceSelection)
		{
			if (m_iValtanPatternCreateSourceActionId <= 0 || m_iValtanPatternCreateSourceSequenceIndex < 0 ||
				m_iValtanPatternCreateSourceSequenceIndex > 4096)
			{
				strOutError =
					"The staged exact Animation source identity is outside the canonical action/sequence range.";
				return false;
			}

			Request << R"json(    "sourceActionId": )json" << m_iValtanPatternCreateSourceActionId << R"json(,
    "sourceSequenceIndex": )json"
					<< m_iValtanPatternCreateSourceSequenceIndex << R"json(,
)json";
		}

		Request << R"json(    "chain": {
      "chainId": ")json"
				<< CDataJson::Escape(strChainId) << R"json(",
      "targetPatternId": "",
      "targetStageId": "",
      "animation": {
        "endPolicy": "NATIVE_CLIP_LENGTHS",
        "repeatCount": )json"
				<< m_CustomChainSteps.size() << R"json(,
        "occurrences": [
)json";

		for (size_t iStep = 0u; iStep < m_CustomChainSteps.size(); ++iStep)
		{
			const CUSTOM_CHAIN_STEP& Step = m_CustomChainSteps[iStep];

			// 판단 4. Step.fDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!Is_StablePatternAuthoringId(Step.clipName) || !std::isfinite(Step.fDurationSeconds) ||
				Step.fDurationSeconds < 0.f ||
				Step.fDurationSeconds * 1000.0 > static_cast<double>((numeric_limits<int32_t>::max)()))
			{
				strOutError = "Current assembled chain contains an invalid clip or duration.";
				return false;
			}

			const int32_t iPlayMs = static_cast<int32_t>(std::lround(Step.fDurationSeconds * 1000.f));
			ostringstream OccurrenceId;
			OccurrenceId << "valtan.debug." << strChainId << ".clip." << std::setw(2) << std::setfill('0')
						 << iStep + 1u;

			if (!Is_StablePatternAuthoringId(OccurrenceId.str()))
			{
				strOutError = "The current chain name is too long for stable clip occurrence IDs.";
				return false;
			}

			Request << R"json(          {
            "clipOccurrenceId": ")json"
					<< CDataJson::Escape(OccurrenceId.str()) << R"json(",
            "clip": ")json"
					<< CDataJson::Escape(Step.clipName) << R"json(",
            "mappingBasis": "PROJECT_AUTHORED",
            "sourceStartMs": 0,
            "playMs": )json"
					<< iPlayMs << R"json(,
            "playRate": 1.0,
            "repeatUntilStageEnd": false
          })json" << (iStep + 1u == m_CustomChainSteps.size() ? "\n" : ",\n");
		}

		Request << R"json(        ]
      }
    }
  }
})json";
	}

	strOutRequest = Request.str();
	DATA_JSON_VALUE Verification;
	string strParseError;

	if (!CDataJson::Parse(strOutRequest, Verification, strParseError) || !Verification.Is_Object())
	{
		strOutRequest.clear();
		strOutError = "The strict Create request could not self-parse: " + strParseError;
		return false;
	}

	return true;
}

// 호출 위치 · CAnimation_Tool::Render_ValtanPatternCreatePanel
// m_hValtanPatternCreateProcess가 유효한 경우 false를 반환한다. bApply 값을 m_bValtanPatternCreateActiveApply에 기록한다.
bool_t CAnimation_Tool::Start_ValtanPatternCreateCommand(const bool_t bApply)
{
	if (nullptr != m_hValtanPatternCreateProcess)
	{
		m_strValtanPatternCreateStatus = "A Create New Pattern Validate/Apply process is already running.";
		return false;
	}

	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanCanonicalSourceRevision에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (bApply && (nullptr == m_pBalanceTool || m_pBalanceTool->Is_ValtanDraftDirty() || Is_ValtanDocumentDirty()))
	{
		m_strValtanPatternCreateStatus =
			"Apply rejected before mutation: save or discard every Balance / Valtan Animation-Sound owner draft first.";
		return false;
	}

	string SourceRevision, SourceStatus;

	if (bApply &&
		(nullptr == m_pBalanceTool ||
		 !m_pBalanceTool->Get_ValtanCanonicalSourceRevision(SourceRevision, SourceStatus) ||
		 m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning()))
	{
		m_strValtanPatternCreateStatus =
			"Create stopped before writing: load the current source and finish any active Save. " + SourceStatus;
		return false;
	}

	string strRequest;
	string strError;

	if (!Build_ValtanPatternCreateRequest(strRequest, strError))
	{
		m_strValtanPatternCreateStatus = "Create New Pattern request rejected: " + strError;
		return false;
	}

	const string strRequestSha256 = CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(strRequest);

	if (!Is_LowerSha256(strRequestSha256))
	{
		m_strValtanPatternCreateStatus = "Create New Pattern request SHA-256 could not be computed.";
		return false;
	}

	// Empty creation has one explicit command; the backend stages and validates
	// that exact request under its writer lock before any commit.
	if (bApply && 2 != m_iValtanPatternCreateSourceKind &&
		strRequestSha256 != m_strValtanPatternCreateValidatedRequestSha256)
	{
		m_strValtanPatternCreateValidatedRequestSha256.clear();
		m_strValtanPatternCreateStatus =
			"Apply rejected: the source or authoring fields changed after Validate. Validate the exact request again.";
		return false;
	}

	error_code Error;
	const std::filesystem::path ProjectRoot =
		std::filesystem::weakly_canonical(CProjectDataRoot::Get().parent_path(), Error);

	const std::filesystem::path Script =
		ProjectRoot / L"Tools" / L"ValtanPipeline" / L"promote_valtan_animation_chains.py";

	if (Error || ProjectRoot.empty() || !std::filesystem::is_directory(ProjectRoot, Error) || Error ||
		!std::filesystem::is_regular_file(Script, Error) || Error)
	{
		m_strValtanPatternCreateStatus =
			"The fixed Create New Pattern backend could not be resolved; no process was started.";
		return false;
	}

	std::filesystem::path Python;

	if (!Resolve_PythonExecutable(Python, strError))
	{
		m_strValtanPatternCreateStatus = strError;
		return false;
	}

	const std::filesystem::path TemporaryRoot = std::filesystem::temp_directory_path(Error);

	if (Error || TemporaryRoot.empty())
	{
		m_strValtanPatternCreateStatus = "The Create New Pattern diagnostic directory could not be resolved.";
		return false;
	}

	if (0u == ++m_iValtanPatternCreateCommandSequence)
	{
		++m_iValtanPatternCreateCommandSequence;
	}

	const wstring strStem = L"LostArk.ValtanCreatePattern." + std::to_wstring(GetCurrentProcessId()) + L"." +
							std::to_wstring(GetTickCount64()) + L"." +
							std::to_wstring(m_iValtanPatternCreateCommandSequence) +
							(bApply ? L".Apply" : L".Validate");

	m_ValtanPatternCreateRequestPath = TemporaryRoot / (strStem + L".request.json");
	m_ValtanPatternCreateDiagnosticPath = TemporaryRoot / (strStem + L".diagnostic.log");

	{
		ofstream RequestFile(m_ValtanPatternCreateRequestPath, std::ios::binary | std::ios::out | std::ios::trunc);
		RequestFile.write(strRequest.data(), static_cast<std::streamsize>(strRequest.size()));
		RequestFile.flush();

		if (!RequestFile)
		{
			m_strValtanPatternCreateStatus = "Could not write the preserved Create New Pattern request file.";
			return false;
		}
	}

	Client::CToolProcessRunner runner;
	const auto logStatus =
		runner.Open_Log(m_ValtanPatternCreateDiagnosticPath.c_str(), FILE_SHARE_READ | FILE_SHARE_DELETE, CREATE_NEW);

	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::OUTPUT_FAILED)
	{
		m_strValtanPatternCreateStatus = "Could not create the preserved Create diagnostic file (Win32 " +
										 std::to_string(runner.Get_LogError()) + ").";
		return false;
	}

	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::INPUT_FAILED)
	{
		const DWORD iError = runner.Get_LogError();

		m_strValtanPatternCreateStatus =
			"Could not create the Create process input handle (Win32 " + std::to_string(iError) + ").";
		return false;
	}

	/* User-authored fields live only in the JSON request.  The executable,
	   script, mode, repository and request paths below are fixed/canonical;
	   lpApplicationName pins python.exe and no shell interprets the command. */
	wstring Command = L"\"" + Python.wstring() + L"\" \"" + Script.wstring() + L"\" --repo-root \"" +
					  ProjectRoot.wstring() + L"\" --mode " + (bApply ? L"Apply" : L"Validate") +
					  L" --request-file \"" + m_ValtanPatternCreateRequestPath.wstring() + L"\"";
	const auto Process = runner.Start(Command, ProjectRoot.c_str(), Python.c_str(), true);

	if (!Process.hProcess)
	{
		m_strValtanPatternCreateStatus = "Could not start the Create New Pattern backend (Win32 " +
										 std::to_string(Process.iError) +
										 "). Request and diagnostic files were preserved.";
		return false;
	}

	m_hValtanPatternCreateProcess = Process.hProcess;
	m_strValtanPatternCreateActiveRequestSha256 = strRequestSha256;
	m_strValtanPatternCreateActivePatternId = m_ValtanPatternCreatePatternId;
	m_bValtanPatternCreateActiveApply = bApply;
	m_bValtanPatternCreateActiveEmpty = 2 == m_iValtanPatternCreateSourceKind;
	m_bValtanPatternCreateHasExitCode = false;
	m_iValtanPatternCreateExitCode = 0u;
	m_iValtanPatternCreateStartedAtMilliseconds = GetTickCount64();
	m_strValtanPatternCreateDiagnostic.clear();

	if (!bApply)
	{
		m_strValtanPatternCreateValidatedRequestSha256.clear();
	}

	m_strValtanPatternCreateStatus = string(bApply ? "Apply Create Pattern" : "Validate Create Request") +
									 " is running. Its request and diagnostic files are preserved.";

	return true;
}

// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
// m_hValtanPatternCreateProcess가 null인 경우 이 단계에서 반환한다. true 값을 m_bCustomChainLibraryLoadAttempted에 기록한다. CloseHandle에 Process를 인자로 전달한다.
void CAnimation_Tool::Poll_ValtanPatternCreateCommand()
{
	if (nullptr == m_hValtanPatternCreateProcess)
	{
		return;
	}

	const HANDLE Process = static_cast<HANDLE>(m_hValtanPatternCreateProcess);
	const DWORD iWait = WaitForSingleObject(Process, 0u);

	if (WAIT_TIMEOUT == iWait)
	{
		if (GetTickCount64() - m_iValtanPatternCreateStartedAtMilliseconds >=
				VALTAN_PATTERN_CREATE_TIMEOUT_MILLISECONDS &&
			string::npos == m_strValtanPatternCreateStatus.find("still running after"))
		{
			m_strValtanPatternCreateStatus =
				"Create New Pattern is still running after 120 seconds. It was not terminated because the all-or-nothing transaction must finish or roll back; request and diagnostic files remain available.";
		}

		return;
	}

	if (WAIT_OBJECT_0 != iWait)
	{
		m_strValtanPatternCreateStatus = "Create New Pattern process observation failed (Win32 " +
										 std::to_string(GetLastError()) +
										 "). The child was not terminated and its files remain preserved.";
		return;
	}

	DWORD iExitCode = 1u;
	const bool_t bExitKnown = FALSE != GetExitCodeProcess(Process, &iExitCode);

	CloseHandle(Process);
	m_hValtanPatternCreateProcess = nullptr;
	m_bValtanPatternCreateHasExitCode = bExitKnown;
	m_iValtanPatternCreateExitCode = iExitCode;
	string strReadError;

	if (!Read_BoundedFile(
			m_ValtanPatternCreateDiagnosticPath,
			VALTAN_PATTERN_CREATE_MAX_DIAGNOSTIC_BYTES,
			m_strValtanPatternCreateDiagnostic,
			strReadError))
	{
		m_strValtanPatternCreateStatus =
			"Create New Pattern exited, but its bounded diagnostic could not be read: " + strReadError +
			". Files remain preserved.";
		return;
	}

	if (!bExitKnown)
	{
		m_strValtanPatternCreateStatus =
			"Create New Pattern exited without a readable exit code. No success is assumed; inspect the preserved diagnostic.";
		return;
	}

	if (0u != iExitCode)
	{
		if (!m_bValtanPatternCreateActiveApply)
		{
			m_strValtanPatternCreateValidatedRequestSha256.clear();
		}

		m_strValtanPatternCreateStatus =
			string(m_bValtanPatternCreateActiveApply ? "Apply Create Pattern" : "Validate Create Request") +
			" failed with exit code " + std::to_string(iExitCode) +
			". No success is assumed; inspect the preserved diagnostic.";
		return;
	}

	string strParseError;

	if (!Parse_ValtanPatternCreateResult(m_strValtanPatternCreateDiagnostic, strParseError))
	{
		if (!m_bValtanPatternCreateActiveApply)
		{
			m_strValtanPatternCreateValidatedRequestSha256.clear();
		}

		m_strValtanPatternCreateStatus =
			"Create New Pattern returned exit code 0 but its typed result was rejected: " + strParseError +
			". No success is assumed.";
		return;
	}

	if (!m_bValtanPatternCreateActiveApply)
	{
		m_strValtanPatternCreateValidatedRequestSha256 = m_strValtanPatternCreateActiveRequestSha256;
		m_strValtanPatternCreateStatus =
			"Create New Pattern Validate passed. Apply is unlocked only for this exact request SHA-256.";
		return;
	}

	m_strValtanPatternCreateValidatedRequestSha256.clear();
	string strBalanceReloadStatus = "Balance source reload is unavailable.";
	const bool_t bBalanceReloaded =
		nullptr != m_pBalanceTool && m_pBalanceTool->Reload_ValtanSource(strBalanceReloadStatus);

	m_bCustomChainLibraryLoadAttempted = true;

	const bool_t bIntakeReloaded = bBalanceReloaded && Load_ValtanCustomChainLibrary();
	const string strIntakeStatus =
		bBalanceReloaded ? m_strCustomChainStatus
						 : "Intake reload was not attempted because joined source/Product admission failed.";
	VALTAN_PATTERN_TREE_VIEW CreatedAuthoringView;
	string strAnimationStatus;
	const bool_t bAnimationReloaded =
		bBalanceReloaded && (m_bValtanPatternCreateActiveEmpty
								 ? m_pBalanceTool->Get_ValtanAuthoringView(CreatedAuthoringView, strAnimationStatus)
								 : Reload_ValtanPatternMaster());

	if (!m_bValtanPatternCreateActiveEmpty)
	{
		strAnimationStatus = m_strValtanPatternMasterStatus;
	}

	if (!bBalanceReloaded)
	{
		strAnimationStatus = "Animation reload was not attempted because joined source admission failed.";
	}

	string strBossStatus = bAnimationReloaded
							   ? "Boss canonical graph reload is unavailable."
							   : "Boss canonical graph reload was not attempted because Anim reload failed.";
	const bool_t bBossReloaded =
		m_bValtanPatternCreateActiveEmpty ||
		(bAnimationReloaded && nullptr != m_pValtanBossTool && m_pValtanBossTool->Reload_CanonicalGraph(strBossStatus));

	if (m_bValtanPatternCreateActiveEmpty)
	{
		strBossStatus = "Empty authoring Pattern; Product admission waits for Animation clips.";
	}

	const bool_t bAnimationAdmitted = bAnimationReloaded && (m_bValtanPatternCreateActiveEmpty ||
															 Can_MutateValtanView(m_eValtanPatternMasterAdmission));
	bool_t bSelected = false;

	if (bAnimationAdmitted)
	{
		vector<const VALTAN_PATTERN_VIEW*> Patterns;

		if (m_bValtanPatternCreateActiveEmpty)
		{
			// 판단 1. Patterns에 넣을 값은 CreatedAuthoringView.Gimmicks의 각 항목에서 가져온다.
			for (const auto& Pattern : CreatedAuthoringView.Gimmicks)
			{
				Patterns.push_back(&Pattern);
			}

			for (const auto& Pattern : CreatedAuthoringView.Rotation)
			{
				Patterns.push_back(&Pattern);
			}
		}
		else
		{
			Patterns = Collect_ValtanPatternMasterPatterns();
		}

		for (size_t iPattern = 0u; iPattern < Patterns.size(); ++iPattern)
		{
			const VALTAN_PATTERN_VIEW* const pPattern = Patterns[iPattern];

			// 판단 2. pPattern의 멤버 strPatternId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == pPattern || pPattern->strPatternId != m_strValtanPatternCreateActivePatternId)
			{
				continue;
			}

			if (!m_bValtanPatternCreateActiveEmpty)
			{
				m_iValtanPatternMasterSelected = static_cast<int32_t>(iPattern);
			}

			m_strValtanWorkbenchPatternId = pPattern->strPatternId;
			m_strValtanWorkbenchStageId = pPattern->Stages.empty() ? string{} : pPattern->Stages.front().strStageId;
			m_eValtanWorkbenchSelection = VALTAN_WORKBENCH_SELECTION_KIND::PATTERN;
			m_eValtanWorkbenchDetailOwner = VALTAN_WORKBENCH_DETAIL_OWNER::ANIMATION;
			m_bValtanWorkbenchFocusDetailRequested = true;
			bSelected = true;
			break;
		}
	}
#ifdef _DEBUG
	if (bSelected && !m_bValtanPatternCreateActiveEmpty)
	{
		if (auto* const pApp = CClientDeveloperTools::Get().Find_PlaybackCommands())
		{
			(void)pApp->Debug_SelectCompletePlayPattern(m_strValtanPatternCreateActivePatternId);
		}
	}
#endif
	const bool_t bReloadClosureAdmitted =
		bBalanceReloaded && bIntakeReloaded && bAnimationAdmitted && bBossReloaded && bSelected;

	if (bReloadClosureAdmitted)
	{
		m_strValtanCompositionPatternCreatedId = m_strValtanPatternCreateActivePatternId;
		m_bValtanCompositionPatternCreatedPending = true;
	}

	m_strValtanPatternCreateStatus =
		string(
			bReloadClosureAdmitted
				? "Apply completed the Data source/Product transaction and local canonical reload for "
				: "Apply committed the Data source transaction, but the local Product/canonical reload is INCOMPLETE for ") +
		m_strValtanPatternCreateActivePatternId +
		". Balance source reload: " + (bBalanceReloaded ? "PASS" : "REJECTED") + " (" + strBalanceReloadStatus +
		"). Apply transaction source/Product closure: PASS (validated before exit 0). Intake reload: " +
		(bIntakeReloaded ? "PASS" : "REJECTED") + " (" + strIntakeStatus +
		"). Anim joined-master admission/selection: " + (bAnimationAdmitted && bSelected ? "PASS" : "REJECTED") + " (" +
		strAnimationStatus + "). Boss canonical graph/inventory reload: " + (bBossReloaded ? "PASS" : "REJECTED") +
		" (" + strBossStatus + ").";

	if (bReloadClosureAdmitted)
	{
		m_strValtanPatternCreateStatus =
			m_bValtanPatternCreateActiveEmpty
				? "Pattern created and saved. Append Animation clips to STEP_01, then add Effects, Sounds and Colliders. Use Save for edits and Save & Publish when ready for Server play."
				: "Pattern created, saved and reloaded. Use Save & Publish when ready for Server play; the running Server has not been changed.";
	}
}

static const DATA_JSON_VALUE* Find_ResultString(const DATA_JSON_VALUE& Root, const string_view strKey)
{
	const DATA_JSON_VALUE* const pValue = Root.Find(strKey);

	return nullptr != pValue && pValue->Is_String() ? pValue : nullptr;
}

static bool_t Read_ResultCount(const DATA_JSON_VALUE& Root, const string_view strKey, uint64_t& iOut)
{
	const DATA_JSON_VALUE* const pValue = Root.Find(strKey);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (nullptr == pValue || !pValue->Is_Number() || pValue->Was_FloatingPointToken() ||
		!std::isfinite(pValue->Get_Number()) || pValue->Get_Number() < 0.0 ||
		pValue->Get_Number() > static_cast<double>((numeric_limits<uint32_t>::max)()))
	{
		return false;
	}

	iOut = static_cast<uint64_t>(pValue->Get_Number());

	return static_cast<double>(iOut) == pValue->Get_Number();
}

// 호출 위치 · CAnimation_Tool::Poll_ValtanPatternCreateCommand
// strDiagnostic를 JSON 값 Root으로 해석한다. 결과의 "sourceOnly" 필드를 확인한다.
bool_t CAnimation_Tool::Parse_ValtanPatternCreateResult(const string& strDiagnostic, string& strOutError) const
{
	DATA_JSON_VALUE Root;

	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 Root의 JSON 형식을 먼저 확인한다.
	if (!CDataJson::Parse(strDiagnostic, Root, strOutError) || !Root.Is_Object())
	{
		strOutError = "Create backend result is not strict JSON: " + strOutError;
		return false;
	}

	constexpr array<string_view, 12u> RequiredKeys = {
		"schema",
		"formatVersion",
		"mode",
		"patternId",
		"sourceChainId",
		"admissionState",
		"selectionMode",
		"sourceSha256",
		"patternCount",
		"stageCount",
		"projectedArtifactCount",
		"sourceOnly"};
	bool bKeysMatch = Root.Get_Object().size() == RequiredKeys.size();

	for (const auto key : RequiredKeys)
	{
		if (!Root.Get_Object().contains(string(key)))
		{
			bKeysMatch = false;
			break;
		}
	}

	if (!bKeysMatch)
	{
		strOutError = "Create backend result properties do not match v1.";
		return false;
	}

	const DATA_JSON_VALUE* const pSchema = Find_ResultString(Root, "schema");
	const DATA_JSON_VALUE* const pMode = Find_ResultString(Root, "mode");
	const DATA_JSON_VALUE* const pPatternId = Find_ResultString(Root, "patternId");
	const DATA_JSON_VALUE* const pSourceChainId = Find_ResultString(Root, "sourceChainId");
	const DATA_JSON_VALUE* const pAdmission = Find_ResultString(Root, "admissionState");
	const DATA_JSON_VALUE* const pSelection = Find_ResultString(Root, "selectionMode");
	const DATA_JSON_VALUE* const pSourceSha = Find_ResultString(Root, "sourceSha256");
	const DATA_JSON_VALUE* const pSourceOnly = Root.Find("sourceOnly");
	uint64_t iVersion = 0u;
	uint64_t iPatternCount = 0u;
	uint64_t iStageCount = 0u;
	uint64_t iProjectedCount = 0u;

	// 판단 2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	// 실패 조건 1. 백엔드 결과의 스키마와 모드가 이번 생성 명령에 대응해야 한다.
	// 실패 조건 2. 결과의 원본 식별값과 SHA 형식, 초기 기본값 계약을 검사해 다른 생성 결과를 편집 상태에 적용하지 않는다.
	if (nullptr == pSchema || nullptr == pMode || nullptr == pPatternId || nullptr == pSourceChainId ||
		nullptr == pAdmission || nullptr == pSelection || nullptr == pSourceSha ||
		!Read_ResultCount(Root, "formatVersion", iVersion) || 1u != iVersion ||
		!Read_ResultCount(Root, "patternCount", iPatternCount) || !Read_ResultCount(Root, "stageCount", iStageCount) ||
		!Read_ResultCount(Root, "projectedArtifactCount", iProjectedCount) || 0u == iPatternCount ||
		0u == iStageCount || nullptr == pSourceOnly || !pSourceOnly->Is_Boolean() ||
		pSourceOnly->Get_Boolean() != m_bValtanPatternCreateActiveEmpty ||
		(m_bValtanPatternCreateActiveEmpty ? 0u != iProjectedCount : 0u == iProjectedCount) ||
		pSchema->Get_String() != "lostark.valtan-animation-pattern-create-result" ||
		pMode->Get_String() != (m_bValtanPatternCreateActiveApply ? "Apply" : "Validate") ||
		pPatternId->Get_String() != m_strValtanPatternCreateActivePatternId ||
		!Is_StablePatternAuthoringId(pSourceChainId->Get_String()) ||
		pAdmission->Get_String() != "MANUAL_SERVER_AUDITION" || pSelection->Get_String() != "AUDITION_ONLY" ||
		!Is_LowerSha256(pSourceSha->Get_String()))
	{
		strOutError = "Create backend result identity, mode or safe-default contract is invalid.";
		return false;
	}

	return true;
}

NS_END
