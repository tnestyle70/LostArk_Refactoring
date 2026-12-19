#include "Effect_Tool_Internal.h"
#include "Client_StdDefines.h"
#include "Loading_EffectCatalog.h"
#include "imgui.h"
#include "ClassSelectionTimeline.h"
#include "EffectAuthoringResourceTree.h"
#include "EffectAuthoringSequencer.h"
#include "Loading_EffectDocumentCodec.h"
#include "KoukuSaydonCompositionDocument.h"
#include "Effect_Object.h"
#include "Effect_VisualProgramCorpus.h"
#include "EffectV2_Catalog.h"
#include "Profiler.h"
#include "GameInstance.h"
#include "ProjectDataRoot.h"
#include <cstdio>
#include <cstring>
#include <ranges>

NS_BEGIN(Client)

// 편집으로 삭제되거나 미리보기에서 제외된 요소만 선택 목록에서 뺀다. 남은 ID 순서는 보존한다.
static void Remove_UnavailablePreviewIds(vector<string>& ids, const EFFECT_DOCUMENT_DESC& document)
{
	auto output = ids.begin();

	for (auto id = ids.begin(); id != ids.end(); ++id)
	{
		// 판단 1. document.Elements에서 id에 대응하는 항목을 찾기 위해 element를 하나씩 대조한다.
		for (const auto& element : document.Elements)
		{
			if (element.strElementId != *id || !EffectToolDetail::Is_ElementPreviewAdmitted(element))
			{
				continue;
			}

			if (output != id)
			{
				*output = std::move(*id);
			}

			++output;
			break;
		}
	}

	ids.erase(output, ids.end());
}

// 입력 player를 m_Sequencer.pSequencer->Set_Player에 전달한다.
void CEffect_Tool::Configure_AuthoringWorkspace(CKoukuSaydonPresentationPlayer* player)
{
	if (!m_Sequencer.pResources)
	{
		m_Sequencer.pResources =
			std::make_unique<CEffectAuthoringResourceTree>(EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT);
	}

	if (!m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer = Create_CompositionSequencer("effect.sequence.default");
		m_Sequencer.pSequencer->Set_AnimationResourcePreviewEnabled(true);
	}

	m_Sequencer.pSequencer->Set_Player(player);
}

bool CEffect_Tool::Build_KoukuPatternPreviewContext(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string& patternId,
	const string& occurrenceId,
	const string& effectId,
	EFFECT_TOOL_KOUKU_PATTERN_PREVIEW& context,
	string& status)
{
	status.clear();

	const auto pattern = ranges::find(document.Patterns, patternId, &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

	// 판단 1. document.Patterns의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (pattern == document.Patterns.end())
	{
		return false;
	}

	set<string> resources;

	for (const auto& resource : document.PresentationResources)
	{
		if (resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT && resource.strAssetId == effectId &&
			(resource.strResourceKind == "V1_EFFECT" || resource.strResourceKind == "V1_ELEMENT"))
		{
			resources.insert(resource.strResourceId);
		}
	}

	vector<const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE*> matches;
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE* selected = nullptr;

	// 판단 2. matches에 넣을 값은 pattern->PresentationOccurrences의 각 항목에서 가져온다.
	for (const auto& row : pattern->PresentationOccurrences)
	{
		if (resources.contains(row.strResourceId))
		{
			matches.push_back(&row);

			if (row.strOccurrenceId == occurrenceId)
			{
				selected = &row;
			}
		}
	}

	// 판단 3. matches에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (matches.empty())
	{
		return false;
	}

	if (!selected && matches.size() == 1u)
	{
		selected = matches.front();
	}

	// 판단 4. selected의 멤버 iDurationMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!selected)
	{
		return Reject_PatternPreview(status, "select one of this Effect's Pattern boxes.");
	}

	if (!pattern->strLoadError.empty())
	{
		return Reject_PatternPreview(status, "the selected Pattern is invalid.");
	}

	if (!pattern->PatternOccurrences.empty() || !pattern->AnimationBlendWindows.empty())
	{
		return Reject_PatternPreview(status, "nested Patterns and animation blends require their Composition preview.");
	}

	if (!selected->iDurationMs || selected->iStartMs > 600000u || selected->iDurationMs > 600000u - selected->iStartMs)
	{
		return Reject_PatternPreview(status, "the selected box has an invalid timing window.");
	}

	EFFECT_TOOL_KOUKU_PATTERN_PREVIEW staged;
	staged.strEffectAssetId = effectId;
	staged.strPatternId = pattern->strPatternId;
	staged.strOccurrenceId = selected->strOccurrenceId;
	staged.iEffectStartMs = selected->iStartMs;
	staged.iDurationMs = selected->iDurationMs;
	staged.bLoopEffectToDuration = selected->Effect.bLoopEffectToDuration;
	auto& source = staged.SourceModelPreview;
	source.strGateId = pattern->strGateId;
	source.strActorProfileId = pattern->strActorProfileId;
	source.strTargetBossPlacementId = pattern->strTargetBossPlacementId;
	uint32_t stageStartMs = 0u;

	for (const auto& stage : pattern->Stages)
	{
		if (stage.iDurationMs > 600000u - stageStartMs)
		{
			return Reject_PatternPreview(status, "the stage duration exceeds the animation limit.");
		}

		for (const auto& animation : stage.AnimationOccurrences)
		{
			if (animation.iStartOffsetMs > stage.iDurationMs || !animation.iPlayMs ||
				animation.iPlayMs > stage.iDurationMs - animation.iStartOffsetMs || animation.iSourceEndMs ||
				animation.iBlendInMs || animation.iPoseStartMs != UINT32_MAX)
			{
				return Reject_PatternPreview(status, "trimmed or blended animation needs its Composition preview.");
			}

			EFFECT_SOURCE_MODEL_ANIMATION row;
			row.strRuntimeClip = animation.strRuntimeClip;
			row.iStartOffsetMs = stageStartMs + animation.iStartOffsetMs;
			row.iSourceStartMs = animation.iSourceStartMs;
			row.iPlayMs = animation.iPlayMs;
			row.fPlayRate = animation.fPlayRate;
			row.strEndPolicy = animation.strEndPolicy;
			source.Animations.push_back(std::move(row));
		}

		stageStartMs += stage.iDurationMs;
	}

	if (source.Animations.empty())
	{
		return Reject_PatternPreview(status, "the selected Pattern has no animation.");
	}

	ranges::stable_sort(source.Animations, {}, &EFFECT_SOURCE_MODEL_ANIMATION::iStartOffsetMs);
	context = std::move(staged);
	status = "Current Pattern " + context.strPatternId + " / " + context.strOccurrenceId + ": animation at " +
			 std::to_string(context.iEffectStartMs) + " ms, window " + std::to_string(context.iDurationMs) +
			 " ms; source speed preserved.";

	return true;
}

bool CEffect_Tool::Reject_PatternPreview(string& status, const char* reason)
{
	status = string("Current Pattern preview unavailable: ") + reason + " Preview selection preserved.";
	return false;
}

// 시퀀서는 문서와 배치가 필요할 때 생성한 툴의 멤버 함수를 직접 호출한다.
shared_ptr<CEffectAuthoringSequencer> CEffect_Tool::Create_CompositionSequencer(const char* sequenceId)
{
	return std::make_shared<CEffectAuthoringSequencer>(
		m_pDevice,
		m_pContext,
		m_pCharacterPreviewPanel,
		sequenceId,
		this);
}

// 시퀀서에서 해제된 발생만 레이어와 두 조회 표에서 함께 제거한다.
void CEffect_Tool::Release_AuthoringOccurrence(const shared_ptr<CEffectObject>& object)
{
	const auto found = m_Sequencer.AuthoringOccurrenceLevels.find(object.get());

	if (found == m_Sequencer.AuthoringOccurrenceLevels.end())
	{
		return;
	}

	object->Set_Visible(false);
	CGameInstance::Get().Remove_GameObject_from_Layer(found->second, AUTHORING_LAYER, object);
	m_Sequencer.AuthoringOccurrenceDocuments.erase(object.get());
	m_Sequencer.AuthoringOccurrenceLevels.erase(found);
}

// 입력 player를 m_Sequencer.pSequencer->Set_Player에 전달한다.
void CEffect_Tool::Set_AuthoringPlayer(CKoukuSaydonPresentationPlayer* player)
{
	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Set_Player(player);
	}
}

// 입력 camera를 m_Sequencer.pSequencer->Set_Camera에 전달한다.
void CEffect_Tool::Set_AuthoringCamera(const shared_ptr<Engine::CCamera>& camera)
{
	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Set_Camera(camera);
	}
}

// 입력 dt와 active를 m_Sequencer.pSequencer->Update에 전달한다. m_Sequencer.pSequencer에 Update를 호출해 현재 프레임의 갱신을 맡긴다. 입력에는 dt, active를 사용한다.
void CEffect_Tool::Update_AuthoringWorkspace(float dt, bool active)
{
	// 판단 1. m_Sequencer.pSequencer의 멤버 Is_Active에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Sequencer.pSequencer)
	{
		return;
	}

	const bool wasPlaying = m_Sequencer.pSequencer->Is_Active();
	const string previousStatus = m_Sequencer.pSequencer->Status();

	m_Sequencer.pSequencer->Update(dt, active);

	// A failure after the initial frame must remain visible in the Effect browser too.
	if (wasPlaying && m_Sequencer.pSequencer->Status() != previousStatus && !m_Sequencer.pSequencer->Status().empty())
	{
		m_Preview.strStatus = m_Sequencer.pSequencer->Status();
	}
}

// 직접 호출 · CDevTool_Manager::Update_FrameInput(AuthoringFrame.cpp)
// 입력 active를 m_Sequencer.pSequencer->Update_PreviewPlacementInput에 전달한다.
bool CEffect_Tool::Update_AuthoringPlacementInput(const bool active)
{
	return m_Sequencer.pSequencer && m_Sequencer.pSequencer->Update_PreviewPlacementInput(active);
}

// false 값을 m_Preview.bPlaying에 기록한다. m_Sequencer.pSequencer에 Stop를 호출해 진행 중인 동작을 정지한다.
void CEffect_Tool::Deactivate_AuthoringWorkspace()
{
	(void)End_ClassMovieEditing();

	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Stop();
	}

	m_Preview.bPlaying = false;
	Release_WorldPreview(true);
}

// key가 유효한 경우 true를 반환한다. Resolve_DirectAuthoredEditablePath에 key.strStableId, m_strDocumentStatus를 인자로 전달한다.
bool CEffect_Tool::Open_AuthoringResource(const EFFECT_RESOURCE_KEY& key)
{
	if (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT && key.strStableId.starts_with("effect.kouku."))
	{
		std::filesystem::path path;

		// 판단 1. Try_LoadDocumentPath도 path를 사용하므로 먼저 Resolve_SavedKoukuEffectSource의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!Resolve_SavedKoukuEffectSource(key.strStableId, path, m_strDocumentStatus))
		{
			return false;
		}

		return Try_LoadDocumentPath(
			path,
			EFFECT_DOCUMENT_SOURCE::AUTHORED,
			key.strStableId,
			EFFECT_DOCUMENT_PREVIEW_INTENT::SYNCHRONIZED_PRODUCT);
	}

	if (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT && key.strStableId.starts_with("effect.valtan."))
	{
		Initialize_CatalogMetadataView();

		const auto* path = Resolve_DirectAuthoredEditablePath(key.strStableId, m_strDocumentStatus);

		if (!path)
		{
			// Composition shares the physical All Effects inventory, including
			// documents saved after this Tool's first metadata snapshot.
			if (!Refresh_DataFiles())
			{
				return false;
			}

			path = Resolve_DirectAuthoredEditablePath(key.strStableId, m_strDocumentStatus);
		}

		if (!path)
		{
			return false;
		}

		// Full Restore loads its exact source clock before the unsaved guard,
		// and carries it through the existing pending-document transaction.
		const bool opened = Try_OpenValtanStandaloneEffect(*path, key.strStableId);

		if (!opened && !m_Preview.strStatus.empty())
		{
			m_strDocumentStatus = m_Preview.strStatus;
		}

		return opened;
	}

	if (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
	{
		return Try_LoadDocument(key.strStableId);
	}

	if (key.Is_Valid())
	{
		m_PendingTypedEffectResourceOpen = key;
		return true;
	}

	m_strDocumentStatus = "Effect open rejected an invalid owner or ID.";

	return false;
}

// 시퀀서에 대기 중인 저작 상호작용 요청이 있으면 한 번 소비해 전달한다. 시퀀서가 없으면 false다.
bool CEffect_Tool::Consume_AuthoringInteraction()
{
	return m_Sequencer.pSequencer && m_Sequencer.pSequencer->Consume_InteractionRequest();
}

// Resources의 World motion 선택을 MainApp의 기존 WorldObjectTool 진입점에 전달한다.
bool CEffect_Tool::Consume_WorldMotionRequest(COMPOSITION_ANIMATION_RESOURCE& resource)
{
	return m_Sequencer.pSequencer && m_Sequencer.pSequencer->Consume_WorldMotionRequest(resource);
}

// 독립 창과 셸의 Resources 패널이 같은 선택·명령 큐를 사용한다. 셸에서는 바깥 창을 다시 열지 않는다.
void CEffect_Tool::Render_AuthoringResourceTree(const bool embedded)
{
	if (!embedded)
	{
		ImGui::SetNextWindowPos(ImVec2(1110.f, 35.f), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(ImVec2(430.f, 660.f), ImGuiCond_FirstUseEver);

		if (!ImGui::Begin("Composition Resources###EffectCompositionResources"))
		{
			ImGui::End();
			return;
		}

		if (m_Sequencer.pSequencer)
		{
			m_Sequencer.pSequencer->Render_PreviewPlacementControls();
		}
	}

	m_Sequencer.pResources->Set_IncludeV2InComposition(embedded);
	m_Sequencer.pResources->Set_V1CopySource(
		m_ActiveDocument ? m_ActiveDocument->strEffectAssetId : string{},
		m_ActiveDocument ? m_ActiveDocument->strDisplayName : string{});

	// 공통 Composition Resources를 사용하고 Effect 폴더·편집 명령은 기존 문서 owner에 맡긴다.
	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Render_WorkbenchResources(true);
	}

	CEffectAuthoringResourceTree::COMMAND command;

	while (m_Sequencer.pResources->Take_Command(command))
	{
		const EFFECT_RESOURCE_KEY key{command.eKind, command.strAssetId};

		if (command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::OPEN)
		{
			if (embedded && key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
			{
				m_Sequencer.bOpenSourceEditor = true;
			}

			m_Sequencer.AuthoringParents[Parent_Key(key)] = command.strParentId;

			if (!Open_AuthoringResource(key))
			{
				m_Sequencer.pResources->Set_Status(m_strDocumentStatus);
			}
			else if (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
			{
				m_Sequencer.strAuthoringParentId = command.strParentId;
			}
		}
		else if (command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::CREATE_V1_COPY)
		{
			// 판단 1. 복사 명령의 원본 ID와 실제로 열린 문서를 대조한다. 트리에서 방금 고른 원본과 편집 중인 초안이 다르면 현재 초안을 다른 자산의 사본으로 저장하지 않는다.
			if (!m_ActiveDocument || m_ActiveDocument->strEffectAssetId != command.strSourceAssetId)
			{
				m_strDocumentStatus = "The selected V1 copy source changed; select it again before copying.";
			}
			else
			{
				(void)Try_SaveDocumentAs(command.strAssetId, command.strDisplayName, command.strParentId);
			}

			m_Sequencer.pResources->Set_Status(m_strDocumentStatus);
		}
		else if (command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::CREATE_EFFECT)
		{
			if (embedded)
			{
				m_Sequencer.bOpenSourceEditor = true;
			}

			m_Sequencer.pResources->Set_Status("Create a new V1 Effect in All Effects > Create Effect.");
		}
		else if (command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::PREVIEW)
		{
			string status;
			(void)Preview_EffectResource(key, status, command.iDurationMs);

			if (embedded && m_PendingDocumentLoad)
			{
				m_Sequencer.bOpenSourceEditor = true;
			}

			m_Sequencer.pResources->Set_Status(std::move(status));
		}
		else if (command.eCommand == CEffectAuthoringResourceTree::COMMAND_KIND::APPEND && m_Sequencer.pSequencer)
		{
			const uint32_t duration =
				m_ActiveDocument && key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
						m_ActiveDocument->strEffectAssetId == key.strStableId
					? static_cast<uint32_t>((std::max)(0.001f, m_Preview.fDurationSeconds) * 1000.f)
					: (command.iDurationMs ? command.iDurationMs : 3000u);

			if (m_Sequencer.pSequencer->Append(key, duration, command.bScreenPost))
			{
				Release_WorldPreview(true);
			}

			m_Sequencer.pResources->Set_Status(m_Sequencer.pSequencer->Status());
		}
	}

	if (!embedded)
	{
		ImGui::End();
	}
}

void CEffect_Tool::Render_CompositionResourceTree()
{
	m_Sequencer.pResources->Render();
}

// 부모 소유자 종류와 안정 ID를 콜론으로 결합해 서로 다른 도메인의 부모 키를 구분한다.
string CEffect_Tool::Parent_Key(const EFFECT_RESOURCE_KEY& key)
{
	return std::to_string(static_cast<int>(key.eOwnerKind)) + ":" + key.strStableId;
}

// CEffectDocumentCodec::Validate(preview, error) 검사를 통과하지 못한 경우 이 단계에서 반환한다. 0u 값을 인자 modelStartMs에 기록한다. context.SourceModelPreview 값을 preview.SourceModelPreview에 대응시켜 기록한다.
void CEffect_Tool::Resolve_KoukuPatternPreviewContext(
	EFFECT_DOCUMENT_DESC& preview, optional<uint32_t>& durationMs, uint32_t& modelStartMs, bool& loopEffectToDuration)
{
	durationMs.reset();
	modelStartMs = 0u;
	loopEffectToDuration = false;
	m_Sequencer.strKoukuPatternPreviewStatus.clear();

	// The resource browser opens the Effect's saved source animation. An old
	// Composition selection must not silently replace a shared Effect's clip.
	if (!m_Sequencer.KoukuPatternPreviewContext ||
		m_Sequencer.KoukuPatternPreviewContext->strEffectAssetId != preview.strEffectAssetId)
	{
		return;
	}

	const auto& context = *m_Sequencer.KoukuPatternPreviewContext;
	const auto savedSource = preview.SourceModelPreview;
	preview.SourceModelPreview = context.SourceModelPreview;
	string error;

	if (!CEffectDocumentCodec::Validate(preview, error))
	{
		preview.SourceModelPreview = savedSource;
		m_Sequencer.strKoukuPatternPreviewStatus =
			"Current Pattern animation is unsupported: " + error + " Using the saved source animation.";
		return;
	}

	durationMs = context.iDurationMs;
	modelStartMs = context.iEffectStartMs;
	loopEffectToDuration = context.bLoopEffectToDuration;
	m_Sequencer.strKoukuPatternPreviewStatus =
		"Selected Pattern " + context.strPatternId + " / " + context.strOccurrenceId + ": animation at " +
		std::to_string(modelStartMs) + " ms, window " + std::to_string(*durationMs) + " ms; source speed preserved.";
}

// Connect_EffectWorkspace가 생성한 문서 하나에 typed copy/paste/drop을 전달한다.
ISequencerDocument& CEffect_Tool::Get_EditCommands() noexcept
{
	return *m_Sequencer.pSequencer;
}

bool CEffect_Tool::Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status)
{
	// 판단 1. m_Sequencer.pSequencer의 멤버 Execute_WorkbenchAction에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (Has_ClassMovieContext() || !m_Sequencer.pSequencer)
	{
		status = "Open the Effect timeline before using this command.";
		return false;
	}

	return m_Sequencer.pSequencer->Execute_WorkbenchAction(action, status);
}

void CEffect_Tool::Begin_WorkbenchFrame()
{
	Initialize_CatalogMetadataView();
}

void CEffect_Tool::Render_ContentPane(const COMPOSITION_WORKBENCH_PANE pane)
{
	switch (pane)
	{
	case COMPOSITION_WORKBENCH_PANE::TOOLBAR:
		// 판단 1. ‘Open Effect Source Editor’에 선택 입력이 들어온 프레임에만 m_Sequencer.bOpenSourceEditor에 true 값을 저장한다.
		if (ImGui::Button("Open Effect Source Editor"))
		{
			m_Sequencer.bOpenSourceEditor = true;
		}
		if (Has_ClassMovieContext())
		{
			ImGui::SameLine();

			if (ImGui::Button("Finish Movie Editing"))
			{
				(void)End_ClassMovieEditing();
			}

			if (!m_strClassMovieStatus.empty())
			{
				ImGui::TextWrapped("%s", m_strClassMovieStatus.c_str());
			}
		}
		break;
	case COMPOSITION_WORKBENCH_PANE::RESOURCES:
		Render_AuthoringResourceTree(true);
		break;
	case COMPOSITION_WORKBENCH_PANE::SEQUENCER:
		if (!Has_ClassMovieContext())
		{
			m_Sequencer.pSequencer->Render_Sequencer("Effect Sequencer###EffectAuthoring", true, true);
		}
		else
		{
			ImGui::TextDisabled("Choose Finish Movie Editing to use the Effect timeline.");
		}
		break;
	case COMPOSITION_WORKBENCH_PANE::PREVIEW:
		m_Sequencer.pSequencer->Render_ModelView();
		break;
	default:
		break;
	}
}

void CEffect_Tool::Render_SelectedBoxDetail(BOX_DETAIL_HOST)
{
	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Render_WorkbenchDetail();
	}
}

void CEffect_Tool::On_WorkbenchDeactivated()
{
	// 카테고리 전환 시 카메라·재생 객체를 반환하고 저장 전의 행과 선택은 보존한다.
	m_Sequencer.pSequencer->Stop();

	if (!Has_ClassMovieContext())
	{
		m_Preview.bPlaying = false;
		Release_WorldPreview(true);
	}
}

// 대표 호출 위치 · CEffect_Tool::Render_ClassMovieControls (effectId에 box.resource 전달)
// classId 값을 m_strClassMovieId에 기록한다. classId가 "valtan.entrance"인 분기에서는 m_strClassMovieStatus에 m_strDocumentStatus를 기록한다.
bool CEffect_Tool::Open_ClassMovie(const string& classId, const bool loop, const string& effectId)
{
	const auto timeline = m_ClassMovieCallbacks.timeline ? m_ClassMovieCallbacks.timeline(classId, loop) : nullptr;

	// 판단 1. timeline의 멤버 rows에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!timeline)
	{
		m_strClassMovieStatus =
			classId == "valtan.entrance"
				? "Enter Valtan Arena to open the complete entrance cinematic."
				: "This Movie is not prepared. Enter Character Select and select an available Movie.";
		return false;
	}

	const CLASS_MOVIE_TIMELINE_BOX* selected = nullptr;

	for (const auto& row : timeline->rows)
	{
		if (row.kind == "Effect")
		{
			for (const auto& box : row.boxes)
			{
				if (!selected && (effectId.empty() || box.resource == effectId))
				{
					selected = &box;
				}
			}
		}
	}

	if (!selected)
	{
		m_strClassMovieStatus = "This Movie phase has no matching Effect. Use Timeline / Camera for other rows.";
		return false;
	}

	const bool sameEffect = m_ActiveDocument && m_ActiveDocument->strEffectAssetId == selected->resource &&
							m_eActiveDocumentSource == EFFECT_DOCUMENT_SOURCE::AUTHORED;

	if (Has_UnsavedWork() && (!sameEffect || (Has_ClassMovieContext() && m_strClassMovieId != classId)))
	{
		m_strClassMovieStatus = "Save or discard the current Effect changes before opening another Movie Effect.";
		return false;
	}

	if (Has_ClassMovieContext() && m_strClassMovieId != classId && !End_ClassMovieEditing())
	{
		return false;
	}

	if (Is_ValtanCinematicEditor() && m_ActiveDocument && !Has_UnsavedWork())
	{
		m_CinematicElementDocuments[m_ActiveDocument->strEffectAssetId] = *m_ActiveDocument;
	}

	if (!sameEffect && !(classId == "valtan.entrance"
							 ? Try_LoadDocument(selected->resource)
							 : Open_AuthoringResource({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, selected->resource})))
	{
		m_strClassMovieStatus = m_strDocumentStatus;
		return false;
	}

	if (m_Sequencer.pSequencer)
	{
		m_Sequencer.pSequencer->Stop();
	}

	Release_WorldPreview(true);
	Reset_SynchronizedAnimationSequence();
	m_Preview.bPlaying = false;
	m_strClassMovieId = classId;
	m_Preview.PreviewIsolationElementIds.clear();
	m_ClassMovieFilterTargetIds.clear();
	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();
	m_bClassMovieSelectionRepeat = false;
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_bClassMovieLoop = loop;
	m_bClassMovieScrubbing = false;
	m_AllEffectsView.category = Is_ValtanCinematicEditor() ? EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS
														   : EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::WORLD;

	if (Is_ValtanCinematicEditor() && m_CinematicElementDocuments.empty())
	{
		Refresh_CinematicElementList();
	}

	const auto state = m_ClassMovieCallbacks.state ? m_ClassMovieCallbacks.state(classId) : CLASS_MOVIE_STATE{};

	if (!state.active && m_ClassMovieCallbacks.seek &&
		!m_ClassMovieCallbacks.seek(classId, loop, selected->movieStartMs, m_strClassMovieStatus))
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC document;

	if (!Resolve_AuthoringOccurrenceDocument(
			{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, selected->resource},
			document,
			m_strClassMovieStatus) ||
		!Stage_ClassMovieEffect(document))
	{
		m_strClassMovieStatus = "Movie editor opened; previous Effect preview retained: " + m_Preview.strStatus;
		return true;
	}

	m_strClassMovieStatus =
		Is_ValtanCinematicEditor()
			? "Entrance opened. All Cinematic Elements lists every source; Play All/Solo follows the original actor animation and timing."
			: "Movie opened in V1. Select an Effect and Element; Play All uses its actors, camera and full timeline.";

	return true;
}

// Resolve_AuthoringOccurrenceDocument에 document, m_strClassMovieStatus를 인자로 전달한다.
bool CEffect_Tool::Play_ClassMovie()
{
	if (!Has_ClassMovieContext() || !m_ClassMovieCallbacks.play)
	{
		return false;
	}

	const auto previousFilter = std::exchange(m_Preview.eFilter, EFFECT_PREVIEW_FILTER::COMPLETE);
	const auto previousIsolation = std::exchange(m_Preview.PreviewIsolationElementIds, {});

	if (m_ActiveDocument && Is_ClassMovieEffect(m_ActiveDocument->strEffectAssetId))
	{
		EFFECT_DOCUMENT_DESC document;

		// 판단 1. 현재 선택이 직업 영상의 이펙트라면 해당 발생의 실제 문서를 확인한 다음 재생을 요청한다. 찾지 못한 경우 기존 오류를 영상 성공 상태로 가리지 않는다.
		if (!Resolve_AuthoringOccurrenceDocument(
				{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId},
				document,
				m_strClassMovieStatus) ||
			!Stage_ClassMovieEffect(document))
		{
			m_Preview.PreviewIsolationElementIds = previousIsolation;
			m_Preview.eFilter = previousFilter;

			if (!m_Preview.strStatus.empty())
			{
				m_strClassMovieStatus = m_Preview.strStatus;
			}

			return false;
		}
	}

	const bool played = m_ClassMovieCallbacks.play(m_strClassMovieId, m_strClassMovieStatus);

	m_Preview.strStatus = m_strClassMovieStatus;

	if (played)
	{
		m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
		m_ClassMovieFilterTargetIds.clear();
		m_bClassMovieLoop = false;
		m_bClassMovieScrubbing = false;
		m_bClassMovieSelectionRepeat = false;
	}
	else
	{
		m_Preview.PreviewIsolationElementIds = previousIsolation;
		m_Preview.eFilter = previousFilter;
		Sync_ClassMovieSelection();
	}

	return played;
}

// Has_ClassMovieContext 검사를 통과하지 못한 경우 true를 반환한다. false 값을 m_bClassMovieSelectionRepeat에 기록한다. m_strClassMovieId를 비워 등록된 항목을 정리한다.
bool CEffect_Tool::End_ClassMovieEditing()
{
	if (!Has_ClassMovieContext())
	{
		return true;
	}

	if (m_ClassMovieCallbacks.clearPreviews && !m_ClassMovieCallbacks.clearPreviews(m_strClassMovieStatus))
	{
		return false;
	}

	m_strClassMovieId.clear();
	m_CinematicElementDocuments.clear();
	m_CinematicElementErrors.clear();
	m_strCinematicSoloOccurrence.clear();
	m_Preview.PreviewIsolationElementIds.clear();
	m_ClassMovieFilterTargetIds.clear();
	m_Preview.strPreviewIsolationElementId.clear();
	m_Preview.strPreviewIsolationGroupId.clear();
	m_bClassMovieSelectionRepeat = false;
	m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	m_bClassMovieScrubbing = false;

	return true;
}

// 직접 호출 · CEffect_Tool::Render_EffectDetailWindow(Effect_Tool_Detail.cpp)
// 화면의 “Play All” 항목의 입력 분기에서 Play_ClassMovie를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_ClassMovieControls(const bool showEffects)
{
	Sync_ClassMovieSelection();

	const auto state =
		m_ClassMovieCallbacks.state ? m_ClassMovieCallbacks.state(m_strClassMovieId) : CLASS_MOVIE_STATE{};
	const auto movie = ranges::find(m_ClassMovieResources, m_strClassMovieId, &CLASS_MOVIE_RESOURCE_ROW::classId);
	const bool cinematic = Is_ValtanCinematicEditor();
	ImGui::SeparatorText(cinematic ? "Valtan Entrance / Animation + Effects" : "Movie / Character Animation");
	ImGui::TextWrapped(
		"%s",
		cinematic                              ? "Valtan Entrance"
		: movie == m_ClassMovieResources.end() ? m_strClassMovieId.c_str()
											   : movie->label.c_str());
	ImGui::BeginDisabled(!state.available);

	// 판단 1. ‘Play All’에 선택 입력이 들어온 프레임에만 Play_ClassMovie을 호출한다.
	if (ImGui::Button("Play All"))
	{
		(void)Play_ClassMovie();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	Render_DocumentHistoryControls();
	ImGui::SameLine();
	ImGui::BeginDisabled(!state.active);

	if (ImGui::Button(state.paused ? "Resume" : "Pause") && m_ClassMovieCallbacks.pause)
	{
		m_ClassMovieCallbacks.pause(!state.paused);
	}

	ImGui::SameLine();

	if (ImGui::Button("Stop") && m_ClassMovieCallbacks.stop)
	{
		m_ClassMovieCallbacks.stop();
	}

	ImGui::EndDisabled();

	if (!cinematic)
	{
		ImGui::SameLine();

		if (ImGui::Button("Timeline / Camera"))
		{
			m_PendingClassMovieEditor = m_strClassMovieId;
		}
	}

	ImGui::BeginDisabled(!state.available);
	float playbackRate = static_cast<float>(state.playbackRate);

	if (ImGui::SliderFloat("Movie playback rate", &playbackRate, .05f, 2.f, "%.2fx") &&
		m_ClassMovieCallbacks.setPlaybackRate)
	{
		(void)m_ClassMovieCallbacks.setPlaybackRate(playbackRate);
	}

	if (!m_Preview.PreviewIsolationElementIds.empty() && m_Preview.eFilter != EFFECT_PREVIEW_FILTER::MUTE_SELECTED &&
		m_Preview.eFilter != EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP)
	{
		if (ImGui::Button("Restart Selection"))
		{
			(void)Restart_ClassMoviePreview();
		}

		ImGui::SameLine();
		bool repeat = state.selectionActive ? state.selectionRepeat : m_bClassMovieSelectionRepeat;

		if (ImGui::Checkbox("Repeat Selection", &repeat))
		{
			const auto ids = m_Preview.PreviewIsolationElementIds;
			(void)Try_PreviewElementsTimeline(ids, repeat);
		}

		ImGui::TextDisabled("Selected: %zu Elements", m_Preview.PreviewIsolationElementIds.size());
	}

	ImGui::EndDisabled();

	const char* scopeNames[] = {
		"Complete Movie",
		"All Particles",
		"Standalone Mesh",
		"Mesh Particles",
		"Standalone Sprite",
		"Sprite Particles",
		"Solo Element",
		"Mute Element",
		"Solo Group",
		"Mute Group"};
	const EFFECT_PREVIEW_FILTER scopes[] = {
		EFFECT_PREVIEW_FILTER::COMPLETE,
		EFFECT_PREVIEW_FILTER::SOLO_PARTICLE_SYSTEM,
		EFFECT_PREVIEW_FILTER::SOLO_STANDALONE_MESHES,
		EFFECT_PREVIEW_FILTER::SOLO_MESH_EMITTERS,
		EFFECT_PREVIEW_FILTER::SOLO_STANDALONE_SPRITES,
		EFFECT_PREVIEW_FILTER::SOLO_SPRITE_EMITTERS,
		EFFECT_PREVIEW_FILTER::SOLO_SELECTED,
		EFFECT_PREVIEW_FILTER::MUTE_SELECTED,
		EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP,
		EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP};
	const char* scopeLabel = "Selected Family";

	for (size_t i = 0; i < std::size(scopes); ++i)
	{
		if (scopes[i] == m_Preview.eFilter)
		{
			scopeLabel = scopeNames[i];
		}
	}

	if (ImGui::BeginCombo("Movie preview scope", scopeLabel))
	{
		for (size_t i = 0; i < std::size(scopes); ++i)
		{
			if (ImGui::Selectable(scopeNames[i], scopes[i] == m_Preview.eFilter))
			{
				(void)Try_SetPreviewFilter(scopes[i]);
			}
		}

		ImGui::EndCombo();
	}

	if (m_ActiveDocument)
	{
		ImGui::PushID("MovieElementVisibility");
		ImGui::SeparatorText("Element visibility");

		if (ImGui::BeginCombo(
				"Element",
				m_EffectDetail.strSelectedElementId.empty() ? "Select an Element"
															: m_EffectDetail.strSelectedElementId.c_str()))
		{
			for (const auto& element : m_ActiveDocument->Elements)
			{
				const string label = (element.strDisplayName.empty() ? element.strElementId : element.strDisplayName) +
									 (element.bVisible ? "" : " [hidden]") + "##" + element.strElementId;

				if (ImGui::Selectable(label.c_str(), element.strElementId == m_EffectDetail.strSelectedElementId))
				{
					(void)Try_SelectElement(m_ActiveDocument->strEffectAssetId, element.strElementId);
				}
			}

			ImGui::EndCombo();
		}

		if (const auto* selected = Find_SelectedElement())
		{
			const EFFECT_ELEMENT_DESC selectedSnapshot = *selected;
			const string selectedId = selectedSnapshot.strElementId;

			if (ImGui::Button("Solo Element"))
			{
				(void)Try_SoloElement(m_ActiveDocument->strEffectAssetId, selectedId);
			}

			ImGui::SameLine();

			const bool muted =
				!cinematic &&
				(m_Preview.eFilter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED ||
				 m_Preview.eFilter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP) &&
				std::find(m_ClassMovieFilterTargetIds.begin(), m_ClassMovieFilterTargetIds.end(), selectedId) !=
					m_ClassMovieFilterTargetIds.end();

			if (ImGui::Button(muted ? "Unmute Element" : "Mute Element"))
			{
				if (muted)
				{
					EFFECT_DOCUMENT_DESC full;

					if (Resolve_AuthoringOccurrenceDocument(
							{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId},
							full,
							m_Preview.strStatus))
					{
						auto targets = m_ClassMovieFilterTargetIds;
						std::erase(targets, selectedId);
						vector<string> visibleIds;

						// 판단 2. visibleIds에 넣을 값은 full.Elements의 각 항목에서 가져온다.
						for (const auto& element : full.Elements)
						{
							if (EffectToolDetail::Is_ElementPreviewAdmitted(element) &&
								std::find(targets.begin(), targets.end(), element.strElementId) == targets.end())
							{
								visibleIds.push_back(element.strElementId);
							}
						}

						if (m_ClassMovieCallbacks.previewVisibility &&
							m_ClassMovieCallbacks.previewVisibility(full, visibleIds, m_Preview.strStatus))
						{
							m_ClassMovieFilterTargetIds = std::move(targets);
							m_Preview.PreviewIsolationElementIds =
								m_ClassMovieFilterTargetIds.empty() ? vector<string>{} : std::move(visibleIds);
							m_Preview.eFilter = m_ClassMovieFilterTargetIds.empty()
													? EFFECT_PREVIEW_FILTER::COMPLETE
													: EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP;
							m_strClassMovieStatus = m_Preview.strStatus =
								"Element unmuted at the current Movie time. Saved Visible settings are unchanged.";
						}
					}
				}
				else
				{
					// The chosen row, not an earlier Solo target, owns this command.
					const auto previous = m_Preview.strPreviewIsolationElementId;

					m_Preview.strPreviewIsolationElementId = selectedId;

					if (!Try_SetClassMoviePreviewFilter(EFFECT_PREVIEW_FILTER::MUTE_SELECTED))
					{
						m_Preview.strPreviewIsolationElementId = previous;
					}
				}
			}

			bool visible = m_EffectDetail.ElementDraft && m_EffectDetail.strDetailDraftElementId == selectedId
							   ? m_EffectDetail.ElementDraft->bVisible
							   : selectedSnapshot.bVisible;

			if (ImGui::Checkbox("Visible (saved with Effect)", &visible))
			{
				if (!m_EffectDetail.ElementDraft || m_EffectDetail.strDetailDraftElementId != selectedId)
				{
					m_EffectDetail.ElementDraft = selectedSnapshot;
					m_EffectDetail.strDetailDraftElementId = selectedId;
					Refresh_DetailDraftAdmission(selectedSnapshot);
				}

				m_EffectDetail.ElementDraft->bVisible = visible;
				m_EffectDetail.bDetailDraftDirty = true;
				m_EffectDetail.bDetailDraftPreviewPending = false;
				m_EffectDetail.bDetailDraftPreviewRestartRequested = false;
				(void)Stage_DetailDraftPreview();
				m_strClassMovieStatus = m_Preview.strStatus;
			}

			ImGui::SameLine();

			if (ImGui::Button("Save Changes (Effect)"))
			{
				(void)Try_ApplyDraftAndSave();
			}
		}

		if ((!m_strElementStatus.empty() || !m_Preview.strStatus.empty() || !m_strDocumentStatus.empty()) &&
			ImGui::TreeNode("Status##MovieElement"))
		{
			if (!m_strElementStatus.empty())
			{
				ImGui::TextWrapped("%s", m_strElementStatus.c_str());
			}

			if (!m_Preview.strStatus.empty())
			{
				ImGui::TextWrapped("%s", m_Preview.strStatus.c_str());
			}

			if (!m_strDocumentStatus.empty())
			{
				ImGui::TextWrapped("%s", m_strDocumentStatus.c_str());
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	if (state.active)
	{
		ImGui::Text(
			"Playing %s: %.3f / %.3f s%s",
			state.loop ? "Loop" : "Intro",
			state.clockMs * .001,
			state.durationMs * .001,
			state.paused ? " (paused)" : "");
	}

	if (!cinematic)
	{
		if (ImGui::RadioButton("Intro Effects", !m_bClassMovieLoop))
		{
			m_bClassMovieLoop = false;
			m_bClassMovieScrubbing = false;
		}

		ImGui::SameLine();

		if (ImGui::RadioButton("Loop Effects", m_bClassMovieLoop))
		{
			m_bClassMovieLoop = true;
			m_bClassMovieScrubbing = false;
		}
	}

	const auto timeline =
		m_ClassMovieCallbacks.timeline ? m_ClassMovieCallbacks.timeline(m_strClassMovieId, m_bClassMovieLoop) : nullptr;

	if (timeline)
	{
		if (!m_bClassMovieScrubbing)
		{
			m_fClassMovieSeekSeconds =
				state.active && state.loop == m_bClassMovieLoop ? static_cast<float>(state.clockMs * .001) : 0.f;
		}

		ImGui::BeginDisabled(!state.available);
		ImGui::SliderFloat(
			"Movie time",
			&m_fClassMovieSeekSeconds,
			0.f,
			static_cast<float>(timeline->movieDurationMs * .001),
			"%.3f s");

		if (ImGui::IsItemActive())
		{
			m_bClassMovieScrubbing = true;
		}

		if (ImGui::IsItemDeactivated())
		{
			m_bClassMovieScrubbing = false;

			if (ImGui::IsItemDeactivatedAfterEdit() && m_ClassMovieCallbacks.seek)
			{
				(void)m_ClassMovieCallbacks.seek(
					m_strClassMovieId,
					m_bClassMovieLoop,
					m_fClassMovieSeekSeconds * 1000.,
					m_strClassMovieStatus);
			}
		}

		ImGui::EndDisabled();

		if (cinematic && showEffects)
		{
			Render_CinematicElementList();
		}

		if (showEffects && !cinematic)
		{
			ImGui::SeparatorText("Movie Effects");
			set<string> shown;

			for (const auto& row : timeline->rows)
			{
				if (row.kind == "Effect")
				{
					for (const auto& box : row.boxes)
					{
						// 판단 3. shown의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
						if (!shown.insert(box.resource).second)
						{
							continue;
						}

						ImGui::PushID(box.resource.c_str());

						const bool selected = m_ActiveDocument && m_ActiveDocument->strEffectAssetId == box.resource;

						if (ImGui::Selectable(box.resource.c_str(), selected))
						{
							(void)Open_ClassMovie(m_strClassMovieId, m_bClassMovieLoop, box.resource);
						}

						if (selected)
						{
							ImGui::BeginDisabled(!state.available);

							if (ImGui::SmallButton("View in Movie") && m_ClassMovieCallbacks.seek)
							{
								(void)m_ClassMovieCallbacks.seek(
									m_strClassMovieId,
									m_bClassMovieLoop,
									box.movieStartMs + (std::min)(100., (box.movieEndMs - box.movieStartMs) * .5),
									m_strClassMovieStatus);
							}

							ImGui::EndDisabled();
							ImGui::SameLine();
							ImGui::TextDisabled("First occurrence %.3f s", box.movieStartMs * .001);
						}

						ImGui::PopID();
					}
				}
			}
		}
	}

	if (!cinematic)
	{
		m_ClassMovieInspector.Render(m_ClassMovieCallbacks.inspection, m_strClassMovieId, m_bClassMovieLoop);
	}

	if ((!state.status.empty() || !m_strClassMovieStatus.empty()) && ImGui::TreeNode("Status##ClassMovie"))
	{
		if (!state.status.empty())
		{
			ImGui::TextWrapped("%s", state.status.c_str());
		}

		if (!m_strClassMovieStatus.empty())
		{
			ImGui::TextWrapped("%s", m_strClassMovieStatus.c_str());
		}

		ImGui::TreePop();
	}

	if (showEffects && ImGui::Button("End Movie Editing"))
	{
		(void)End_ClassMovieEditing();
	}
}

// 화면의 “Refresh Element List” 항목의 입력 분기에서 Refresh_CinematicElementList를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_CinematicElementList()
{
	const auto timeline =
		m_ClassMovieCallbacks.timeline ? m_ClassMovieCallbacks.timeline(m_strClassMovieId, false) : nullptr;

	// 판단 1. timeline의 멤버 rows에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!timeline)
	{
		return;
	}

	ImGui::SeparatorText("All Cinematic Elements");

	// 판단 2. ‘Refresh Element List’에 선택 입력이 들어온 프레임에만 Refresh_CinematicElementList을 호출한다.
	if (ImGui::SmallButton("Refresh Element List"))
	{
		Refresh_CinematicElementList();
	}

	ImGui::SameLine();

	if (ImGui::SmallButton("Solo: All occurrences") && m_ClassMovieCallbacks.selectEffectOccurrence &&
		m_ClassMovieCallbacks.selectEffectOccurrence({}, m_strClassMovieStatus))
	{
		m_strCinematicSoloOccurrence.clear();
	}

	if (!m_strCinematicSoloOccurrence.empty())
	{
		ImGui::TextWrapped("Solo occurrence: %s", m_strCinematicSoloOccurrence.c_str());
	}

	ImGui::InputText("Find Element", m_CinematicElementSearch.data(), m_CinematicElementSearch.size());

	const string search = m_CinematicElementSearch.data();
	map<string, vector<const CLASS_MOVIE_TIMELINE_BOX*>> occurrences;

	for (const auto& row : timeline->rows)
	{
		if (row.kind == "Effect")
		{
			for (const auto& box : row.boxes)
			{
				occurrences[box.resource].push_back(&box);
			}
		}
	}

	size_t elementCount = 0u, occurrenceCount = 0u;

	for (const auto& [id, boxes] : occurrences)
	{
		const auto cached = m_CinematicElementDocuments.find(id);
		const auto* document = m_ActiveDocument && m_ActiveDocument->strEffectAssetId == id ? &*m_ActiveDocument
							   : cached != m_CinematicElementDocuments.end()                ? &cached->second
																							: nullptr;

		if (document)
		{
			elementCount += document->Elements.size();
			occurrenceCount += document->Elements.size() * boxes.size();
		}
	}

	ImGui::Text(
		"%zu Effects | %zu Elements | %zu Element occurrences",
		occurrences.size(),
		elementCount,
		occurrenceCount);

	if (ImGui::TreeNode("Linked Animations"))
	{
		for (const auto& row : timeline->rows)
		{
			if (row.kind == "Animation")
			{
				for (const auto& box : row.boxes)
				{
					ImGui::BulletText(
						"%s: %s (%.3f - %.3f s)",
						row.label.c_str(),
						box.label.c_str(),
						box.movieStartMs * .001,
						box.movieEndMs * .001);
				}
			}
		}

		ImGui::TreePop();
	}

	string openAsset, openElement;
	bool playSolo = false;
	ImGui::BeginChild("CinematicElementList", ImVec2(0.f, 360.f), ImGuiChildFlags_Borders);

	for (const auto& [id, boxes] : occurrences)
	{
		const auto cached = m_CinematicElementDocuments.find(id);
		const auto* document = m_ActiveDocument && m_ActiveDocument->strEffectAssetId == id ? &*m_ActiveDocument
							   : cached != m_CinematicElementDocuments.end()                ? &cached->second
																							: nullptr;
		const bool bodyMatch = search.empty() || Contains_NoCase(id, search) ||
							   (document && Contains_NoCase(document->strDisplayName, search));

		if (!bodyMatch && (!document || !Matches_ElementSearch(*document, search)))
		{
			continue;
		}

		ImGui::PushID(id.c_str());
		ImGui::SetNextItemOpen(true, search.empty() ? ImGuiCond_Once : ImGuiCond_Always);

		const bool expanded = ImGui::TreeNodeEx(
			"Effect",
			ImGuiTreeNodeFlags_OpenOnArrow,
			"%s (%zu)",
			document ? document->strDisplayName.c_str() : id.c_str(),
			document ? document->Elements.size() : 0u);

		// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", id.c_str());
		}

		if (expanded)
		{
			for (const auto* box : boxes)
			{
				ImGui::PushID(box->id.c_str());

				if (ImGui::RadioButton("Use occurrence", m_strCinematicSoloOccurrence == box->id) &&
					m_ClassMovieCallbacks.selectEffectOccurrence &&
					m_ClassMovieCallbacks.selectEffectOccurrence(box->id, m_strClassMovieStatus))
				{
					m_strCinematicSoloOccurrence = box->id;
				}

				ImGui::SameLine();
				ImGui::TextDisabled(
					"%s | %.3f - %.3f s",
					box->label.c_str(),
					box->movieStartMs * .001,
					box->movieEndMs * .001);
				ImGui::PopID();
			}

			if (const auto error = m_CinematicElementErrors.find(id); error != m_CinematicElementErrors.end())
			{
				ImGui::TextWrapped("Source refresh failed; previous list retained: %s", error->second.c_str());
			}

			if (document)
			{
				for (const auto& element : document->Elements)
				{
					if (!bodyMatch && !Contains_NoCase(element.strElementId, search) &&
						!Contains_NoCase(element.strDisplayName, search))
					{
						continue;
					}

					ImGui::PushID(element.strElementId.c_str());

					const bool admitted = Is_ElementPreviewAdmitted(element);
					ImGui::BeginDisabled(!admitted);

					if (ImGui::SmallButton("Solo"))
					{
						openAsset = id;
						openElement = element.strElementId;
						playSolo = true;
					}

					ImGui::EndDisabled();

					if (!admitted && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
					{
						ImGui::SetTooltip(
							"This Element is hidden or failed runtime admission. Select it to inspect its details.");
					}

					ImGui::SameLine();

					const bool selected = m_ActiveDocument && m_ActiveDocument->strEffectAssetId == id &&
										  m_EffectDetail.strSelectedElementId == element.strElementId;
					const string label = element.strDisplayName.empty() ? element.strElementId : element.strDisplayName;

					if (ImGui::Selectable(label.c_str(), selected))
					{
						openAsset = id;
						openElement = element.strElementId;
						playSolo = false;
					}

					if (ImGui::IsItemHovered())
					{
						ImGui::SetTooltip(
							"%s\nSource age %.3f s",
							element.strElementId.c_str(),
							element.Detail.Timing.fStartDelaySeconds);
					}

					ImGui::PopID();
				}
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::EndChild();

	// Defer document changes until no row retains references into the previous source.
	if (!openAsset.empty())
	{
		const auto& boxes = occurrences.at(openAsset);

		if (!m_strCinematicSoloOccurrence.empty() &&
			ranges::find(boxes, m_strCinematicSoloOccurrence, &CLASS_MOVIE_TIMELINE_BOX::id) == boxes.end() &&
			m_ClassMovieCallbacks.selectEffectOccurrence &&
			m_ClassMovieCallbacks.selectEffectOccurrence({}, m_strClassMovieStatus))
		{
			m_strCinematicSoloOccurrence.clear();
		}

		const bool active = m_ActiveDocument && m_ActiveDocument->strEffectAssetId == openAsset;

		if (active || Open_ClassMovie("valtan.entrance", false, openAsset))
		{
			if (Try_SelectElement(openAsset, openElement) && playSolo)
			{
				(void)Try_SoloElement(openAsset, openElement);
			}

			if (!m_strElementStatus.empty())
			{
				m_strClassMovieStatus = m_strElementStatus;
			}
		}
	}
}

// 화면의 “Use saved source animation” 항목의 입력 분기에서 Deactivate_AuthoringWorkspace를 호출해 편집 명령을 적용한다.
void CEffect_Tool::Render_AuthoringCommands()
{
	if (Has_ClassMovieContext())
	{
		return;
	}

	if (!m_Sequencer.pSequencer)
	{
		return;
	}

	if (m_ActiveDocument && m_ActiveDocument->strEffectAssetId.starts_with("effect.kouku."))
	{
		if (m_Sequencer.KoukuPatternPreviewContext &&
			m_Sequencer.KoukuPatternPreviewContext->strEffectAssetId == m_ActiveDocument->strEffectAssetId)
		{
			ImGui::TextWrapped(
				"Animation: Pattern %s / %s",
				m_Sequencer.KoukuPatternPreviewContext->strPatternId.c_str(),
				m_Sequencer.KoukuPatternPreviewContext->strOccurrenceId.c_str());

			// 판단 1. ‘Use saved source animation’에 선택 입력이 들어온 프레임에만 Deactivate_AuthoringWorkspace을 호출한다.
			if (ImGui::SmallButton("Use saved source animation"))
			{
				Deactivate_AuthoringWorkspace();
				m_Sequencer.KoukuPatternPreviewContext.reset();
				m_Sequencer.strKoukuPatternPreviewStatus.clear();
				Recalculate_PreviewDuration();
				m_Preview.strStatus = "Saved source animation selected. Play All or Play Group to preview.";
			}
		}
		else
		{
			ImGui::TextDisabled("Animation: saved Effect source");

			if (m_ActiveDocument->SourceModelPreview)
			{
				for (const auto& animation : m_ActiveDocument->SourceModelPreview->Animations)
				{
					ImGui::TextDisabled("  %s", animation.strRuntimeClip.c_str());
				}
			}
		}

		ImGui::BeginDisabled(!m_Sequencer.KoukuPatternPreviewProvider);

		if (ImGui::SmallButton("Use current Pattern animation"))
		{
			EFFECT_TOOL_KOUKU_PATTERN_PREVIEW context;
			string status;

			if (m_Sequencer.KoukuPatternPreviewProvider(m_ActiveDocument->strEffectAssetId, context, status))
			{
				EFFECT_DOCUMENT_DESC preview = *m_ActiveDocument;
				preview.SourceModelPreview = context.SourceModelPreview;

				if (context.strEffectAssetId == preview.strEffectAssetId &&
					CEffectDocumentCodec::Validate(preview, status))
				{
					Deactivate_AuthoringWorkspace();
					m_Sequencer.KoukuPatternPreviewContext = std::move(context);
					m_Preview.fDurationSeconds =
						static_cast<float>(m_Sequencer.KoukuPatternPreviewContext->iDurationMs) * .001f;
					m_Sequencer.strKoukuPatternPreviewStatus.clear();
					m_Preview.strStatus =
						"Pattern animation selected: " + m_Sequencer.KoukuPatternPreviewContext->strPatternId + " / " +
						m_Sequencer.KoukuPatternPreviewContext->strOccurrenceId +
						". Play All or Play Group to preview.";
				}
				else
				{
					m_Preview.strStatus = "Pattern animation was not changed: " + status;
				}
			}
			else
			{
				m_Preview.strStatus =
					status.empty()
						? "Select this Effect's box in a boss Pattern, then use its animation here. Current preview preserved."
						: status;
			}
		}

		ImGui::EndDisabled();

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"Use the selected Pattern box's animation and lifetime for this preview. Reopening an Effect restores its saved source animation.");
		}
	}

	EFFECT_RESOURCE_KEY selected;

	if (m_ActiveDocument)
	{
		selected = {EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId};
	}

	ImGui::BeginDisabled(!selected.Is_Valid());

	if (ImGui::Button("Append##EffectSequence"))
	{
		const uint32_t duration = static_cast<uint32_t>((std::max)(0.001f, m_Preview.fDurationSeconds) * 1000.f);

		if (m_Sequencer.pSequencer->Append(selected, duration))
		{
			Release_WorldPreview(true);
		}
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Append this Effect at the Sequencer cursor. Play All, Family and Element buttons keep their preview scopes.");
	}

	if (!m_Sequencer.pSequencer->Status().empty() && ImGui::TreeNode("Status##AuthoringCommands"))
	{
		ImGui::TextWrapped("%s", m_Sequencer.pSequencer->Status().c_str());
		ImGui::TreePop();
	}

	ImGui::Separator();
}

// “Refresh World Objects” 조작을 받으면 m_Sequencer.bAuthoringWorldLoaded를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
bool CEffect_Tool::Render_WorldObjectResourceGrid(bool draft)
{
	if (!m_Sequencer.pResources)
	{
		return false;
	}

	ImGui::PushID(draft ? "WorldObjectSeed" : "WorldObjectBinding");
	ImGui::Combo("Resource Category", &m_Sequencer.iAuthoringResourceSource, "Effect Assets\0World Object\0");

	if (m_Sequencer.iAuthoringResourceSource != 1)
	{
		ImGui::PopID();
		return false;
	}

	// 판단 1. ‘Refresh World Objects’에 선택 입력이 들어온 프레임에만 m_Sequencer.bAuthoringWorldLoaded에 true 값을 저장한다.
	if (!m_Sequencer.bAuthoringWorldLoaded || ImGui::Button("Refresh World Objects"))
	{
		uint32_t revision = 0;
		vector<EFFECT_COMPOSITION_WORLD_RESOURCE> staged;

		if (Read_EffectCompositionWorldResources(
				"LV_LUT_MIDNIGHTC_ED",
				staged,
				revision,
				m_Sequencer.strAuthoringWorldStatus))
		{
			m_Sequencer.AuthoringWorldObjects = std::move(staged);
		}

		m_Sequencer.bAuthoringWorldLoaded = true;
	}

	if (!m_Sequencer.strAuthoringWorldStatus.empty() && ImGui::TreeNode("Status##WorldResources"))
	{
		ImGui::TextWrapped("%s", m_Sequencer.strAuthoringWorldStatus.c_str());
		ImGui::TreePop();
	}

	for (const auto& entry : m_Sequencer.AuthoringWorldObjects)
	{
		ImGui::PushID(entry.resource.objectId.c_str());

		if (ImGui::TreeNodeEx("Object", 0, "%s", entry.resource.displayName.c_str()))
		{
			ImGui::TextWrapped("%s", entry.resource.modelAssetId.c_str());
			ImGui::BeginDisabled(entry.resource.modelAssetId.empty());

			if (ImGui::Button("Bind Model to selected slot"))
			{
				Bind_WorldResource(entry.resource.modelAssetId, draft);
			}

			ImGui::EndDisabled();
			ImGui::BeginDisabled(entry.resource.diffuseTextureAssetId.empty());

			if (ImGui::Button("Bind Texture to selected slot"))
			{
				Bind_WorldResource(entry.resource.diffuseTextureAssetId, draft);
			}

			ImGui::EndDisabled();

			for (const auto& motion : entry.motions)
			{
				ImGui::Text("Motion: %s (%.3f s)", motion.displayName.c_str(), motion.durationMs / 1000.f);

				for (const auto& clip : motion.animationTracks)
				{
					ImGui::BulletText("%s", clip.clipName.c_str());
				}
			}

			if (!entry.error.empty())
			{
				ImGui::TextWrapped("%s", entry.error.c_str());
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::PopID();

	return true;
}

// 캐릭터 선택 연출 컨텍스트와 타임라인 콜백이 있는지 확인해 선택 항목이 해당 영화 이펙트인지 판정한다.
bool CEffect_Tool::Is_ClassMovieEffect(const string& assetId) const
{
	if (!Has_ClassMovieContext() || !m_ClassMovieCallbacks.timeline)
	{
		return false;
	}

	// 판단 1. {false, true}의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const bool loop : {false, true})
	{
		if (const auto timeline = m_ClassMovieCallbacks.timeline(m_strClassMovieId, loop))
		{
			for (const auto& row : timeline->rows)
			{
				if (row.kind == "Effect")
				{
					for (const auto& box : row.boxes)
					{
						if (box.resource == assetId)
						{
							return true;
						}
					}
				}
			}
		}
	}

	return false;
}

// 현재 시네마틱 타임라인의 이펙트 상자에서 사용하는 리소스를 모으고 저장된 이펙트 ID·경로와 실제 occurrence의 대응을 다시 확인한다.
void CEffect_Tool::Refresh_CinematicElementList()
{
	const auto timeline =
		m_ClassMovieCallbacks.timeline ? m_ClassMovieCallbacks.timeline(m_strClassMovieId, false) : nullptr;

	// 판단 1. timeline의 멤버 rows에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!timeline)
	{
		return;
	}

	set<string> resources;

	for (const auto& row : timeline->rows)
	{
		if (row.kind == "Effect")
		{
			for (const auto& box : row.boxes)
			{
				resources.insert(box.resource);
			}
		}
	}

	for (const auto& id : resources)
	{
		if (m_ActiveDocument && m_ActiveDocument->strEffectAssetId == id)
		{
			m_CinematicElementDocuments[id] = *m_ActiveDocument;
			m_CinematicElementErrors.erase(id);
			continue;
		}

		const auto path = CEffectCatalog::Get_DirectAuthoredPath(id);
		EFFECT_DOCUMENT_DESC document;
		string error;

		if (!path.empty() && CEffectDocumentCodec::Load(path, document, error) && document.strEffectAssetId == id)
		{
			m_CinematicElementDocuments[id] = std::move(document);
			m_CinematicElementErrors.erase(id);
		}
		else
		{
			m_CinematicElementErrors[id] =
				error.empty() ? "The saved Effect ID/path does not match this occurrence." : error;
		}
	}
}

// 영화 선택을 먼저 맞춘 뒤 현재 격리 요소 ID와 반복 여부로 캐릭터 선택 이펙트 미리보기를 재시작한다.
bool CEffect_Tool::Restart_ClassMoviePreview()
{
	Sync_ClassMovieSelection();

	const auto ids = m_Preview.PreviewIsolationElementIds;

	return ids.empty() ? Play_ClassMovie() : Try_PreviewElementsTimeline(ids, m_bClassMovieSelectionRepeat);
}

void CEffect_Tool::Sync_ClassMovieSelection()
{
	// 판단 1. 캐릭터 선택 연출 상태 콜백이 제공될 때 현재 영화 선택을 미리보기 선택과 동기화한다.
	if (!Has_ClassMovieContext() || !m_ClassMovieCallbacks.state)
	{
		return;
	}

	const auto state = m_ClassMovieCallbacks.state(m_strClassMovieId);

	m_bClassMovieSelectionRepeat = state.selectionActive && state.selectionRepeat;

	// Live Mute has no test interval, including when its draw set is empty.
	if (!Is_ValtanCinematicEditor() && (m_Preview.eFilter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED ||
										m_Preview.eFilter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP))
	{
		m_bClassMovieSelectionRepeat = false;
		return;
	}

	if (!state.selectionActive)
	{
		m_Preview.PreviewIsolationElementIds.clear();
		m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	}
}

// 호출 위치 · CEffect_Tool::Render_ClassMovieControls
// filter 값이 EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUE와 같은 경우 또는 filter 값이 EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUES와 같은 경우 false를 반환한다. filter 값을 m_Preview.eFilter에 기록한다.
bool CEffect_Tool::Try_SetClassMoviePreviewFilter(const EFFECT_PREVIEW_FILTER filter)
{
	Sync_ClassMovieSelection();

	// 판단 1. m_ActiveDocument의 멤버 strEffectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_ActiveDocument || filter == EFFECT_PREVIEW_FILTER::END)
	{
		return false;
	}

	// 판단 2. EFFECT_PREVIEW_FILTER::COMPLETE 상태에 들어온 경우의 동작은 Play_ClassMovie 호출로 처리한다.
	if (filter == EFFECT_PREVIEW_FILTER::COMPLETE)
	{
		return Play_ClassMovie();
	}

	if (filter == EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUE || filter == EFFECT_PREVIEW_FILTER::SOLO_MODEL_CUES)
	{
		m_Preview.strStatus = "Movie actors use the WORLD animation rows. Select an Effect Element or group to test.";
		return false;
	}

	const auto previousElement = m_Preview.strPreviewIsolationElementId;
	const auto previousGroup = m_Preview.strPreviewIsolationGroupId;

	if ((filter == EFFECT_PREVIEW_FILTER::SOLO_SELECTED || filter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED) &&
		m_Preview.strPreviewIsolationElementId.empty())
	{
		m_Preview.strPreviewIsolationElementId = m_EffectDetail.strSelectedElementId;
	}

	if ((filter == EFFECT_PREVIEW_FILTER::SOLO_SELECTED || filter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED) &&
		m_Preview.strPreviewIsolationElementId.empty())
	{
		m_Preview.strStatus = "Select an Element before choosing Solo or Mute.";
		return false;
	}

	if ((filter == EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP ||
		 filter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP) &&
		m_Preview.strPreviewIsolationGroupId.empty() && m_ClassMovieFilterTargetIds.empty())
	{
		m_Preview.strStatus = "Use Play Group to select the Movie group first.";
		return false;
	}

	if (filter == EFFECT_PREVIEW_FILTER::SOLO_AUTHORING_FAMILY &&
		m_Preview.ePreviewIsolationAuthoringFamily == EFFECT_AUTHORING_FAMILY::END)
	{
		m_Preview.strStatus = "Use Play Family to select a Movie family first.";
		return false;
	}

	EFFECT_DOCUMENT_DESC full;

	// 판단 3. ranges::find도 full를 사용하므로 먼저 Resolve_AuthoringOccurrenceDocument의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Resolve_AuthoringOccurrenceDocument(
			{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId},
			full,
			m_Preview.strStatus))
	{
		return false;
	}

	if (!Is_ValtanCinematicEditor() &&
		(filter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED || filter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP))
	{
		vector<string> targets;

		if (filter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED)
		{
			const auto& selected = m_EffectDetail.strSelectedElementId.empty() ? m_Preview.strPreviewIsolationElementId
																			   : m_EffectDetail.strSelectedElementId;

			// 판단 4. full.Elements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if ((ranges::find(full.Elements, selected, &EFFECT_ELEMENT_DESC::strElementId) == full.Elements.end()))
			{
				m_Preview.strStatus = "The selected Element no longer exists; the previous preview was preserved.";
				return false;
			}

			if (m_Preview.eFilter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED ||
				m_Preview.eFilter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP)
			{
				targets = m_ClassMovieFilterTargetIds;
			}

			// 판단 5. 필터에는 미리보기에서 숨긴 요소도 남긴다. 문서에서 삭제된 ID만 제외한다.
			for (auto target = targets.begin(); target != targets.end();)
			{
				if (ranges::find(full.Elements, *target, &EFFECT_ELEMENT_DESC::strElementId) == full.Elements.end())
				{
					target = targets.erase(target);
					continue;
				}

				++target;
			}

			if (std::find(targets.begin(), targets.end(), selected) == targets.end())
			{
				targets.push_back(selected);
			}
		}
		else if (!m_Preview.strPreviewIsolationGroupId.empty())
		{
			// 판단 6. targets에 넣을 값은 full.Elements의 각 항목에서 가져온다.
			for (const auto& element : full.Elements)
			{
				if (element.strGroupId == m_Preview.strPreviewIsolationGroupId)
				{
					targets.push_back(element.strElementId);
				}
			}
		}
		else
		{
			targets = m_ClassMovieFilterTargetIds;
		}

		// 판단 7. targets에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
		if (targets.empty())
		{
			m_Preview.strStatus = "Select an Element or group before Mute.";
			return false;
		}

		vector<string> visible;

		for (const auto& element : full.Elements)
		{
			if (EffectToolDetail::Is_ElementPreviewAdmitted(element) &&
				std::find(targets.begin(), targets.end(), element.strElementId) == targets.end())
			{
				visible.push_back(element.strElementId);
			}
		}

		if (!m_ClassMovieCallbacks.previewVisibility ||
			!m_ClassMovieCallbacks.previewVisibility(full, visible, m_Preview.strStatus))
		{
			return false;
		}

		m_ClassMovieFilterTargetIds = std::move(targets);
		m_Preview.PreviewIsolationElementIds = std::move(visible);
		m_Preview.eFilter = filter;
		m_bClassMovieSelectionRepeat = false;
		m_strClassMovieStatus = m_Preview.strStatus =
			"Movie Element Mute applied at the current time. Play All clears Mute; Visible and Save Changes persist a hide.";
		return true;
	}

	const auto previousFilter = std::exchange(m_Preview.eFilter, filter);
	const auto previousScope = m_Preview.PreviewIsolationElementIds;
	auto filterTargets = m_ClassMovieFilterTargetIds;

	Remove_UnavailablePreviewIds(filterTargets, full);

	if ((filter == EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP ||
		 filter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP) &&
		m_Preview.strPreviewIsolationGroupId.empty() && filterTargets.empty())
	{
		m_Preview.eFilter = previousFilter;
		m_Preview.strStatus = "The selected group no longer has visible Elements.";
		return false;
	}

	if (filter == EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP || filter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP)
	{
		m_Preview.PreviewIsolationElementIds = filterTargets;
	}

	vector<string> ids;
	const auto filtered = Build_PreviewDocument(full, &ids);

	m_Preview.eFilter = previousFilter;
	m_Preview.PreviewIsolationElementIds = previousScope;

	if (ids.empty())
	{
		for (const auto& element : filtered.Elements)
		{
			if (EffectToolDetail::Is_ElementPreviewAdmitted(element))
			{
				ids.push_back(element.strElementId);
			}
		}
	}

	Remove_UnavailablePreviewIds(ids, full);

	const auto selectedElement = m_Preview.strPreviewIsolationElementId;
	const auto selectedGroup = m_Preview.strPreviewIsolationGroupId;

	if (!Try_PreviewElementsTimeline(ids, filter != EFFECT_PREVIEW_FILTER::SOLO_SELECTED))
	{
		m_Preview.strPreviewIsolationElementId = previousElement;
		m_Preview.strPreviewIsolationGroupId = previousGroup;
		return false;
	}

	// Filter labels identify the user's target; the ID set identifies the resulting draw scope.
	m_Preview.eFilter = filter;

	if (filter == EFFECT_PREVIEW_FILTER::SOLO_SELECTED_GROUP || filter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP)
	{
		m_ClassMovieFilterTargetIds = filterTargets;
	}

	m_Preview.strPreviewIsolationElementId = selectedElement;
	m_Preview.strPreviewIsolationGroupId = selectedGroup;

	return true;
}

// ids의 내용을 m_Preview.PreviewIsolationElementIds로 이동해 보관한다. 입력 document와 ids, filtered를 Build_ElementsPreviewDocument에 전달한다.
bool CEffect_Tool::Stage_ClassMovieEffect(const EFFECT_DOCUMENT_DESC& document)
{
	Sync_ClassMovieSelection();

	if (!Is_ClassMovieEffect(document.strEffectAssetId) || !m_ClassMovieCallbacks.preview)
	{
		m_Preview.strStatus = "This Effect is not part of the selected Movie. Open its Movie Effect again.";
		return false;
	}

	if (!Is_ValtanCinematicEditor() && (m_Preview.eFilter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED ||
										m_Preview.eFilter == EFFECT_PREVIEW_FILTER::MUTE_SELECTED_GROUP))
	{
		vector<string> visible;

		// 판단 1. visible에 넣을 값은 document.Elements의 각 항목에서 가져온다.
		for (const auto& element : document.Elements)
		{
			if (EffectToolDetail::Is_ElementPreviewAdmitted(element) &&
				std::find(
					m_ClassMovieFilterTargetIds.begin(),
					m_ClassMovieFilterTargetIds.end(),
					element.strElementId) == m_ClassMovieFilterTargetIds.end())
			{
				visible.push_back(element.strElementId);
			}
		}

		if (!m_ClassMovieCallbacks.previewVisibility ||
			!m_ClassMovieCallbacks.previewVisibility(document, visible, m_Preview.strStatus))
		{
			return false;
		}

		m_Preview.PreviewIsolationElementIds = std::move(visible);
		m_strClassMovieStatus = m_Preview.strStatus;
		return true;
	}

	EFFECT_DOCUMENT_DESC filtered;
	auto ids = m_Preview.PreviewIsolationElementIds;

	// Delete/visibility edits retire stale selection IDs only after the new target commits.
	Remove_UnavailablePreviewIds(ids, document);
	uint32_t startMs = 0u, endMs = 0u;
	string label;

	// 판단 2. m_ClassMovieCallbacks.previewSelection도 filtered를 사용하므로 먼저 Build_ElementsPreviewDocument의
	// 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ids.empty() && (!Build_ElementsPreviewDocument(document, ids, filtered, m_Preview.strStatus) ||
						 !Resolve_ElementsPreviewWindow(filtered, ids, startMs, endMs, label, m_Preview.strStatus)))
	{
		return false;
	}

	const bool applied =
		ids.empty()
			? m_ClassMovieCallbacks.preview(document, m_Preview.strStatus)
			: m_ClassMovieCallbacks.previewSelection &&
				  m_ClassMovieCallbacks.previewSelection(document, filtered, ids, startMs, endMs, m_Preview.strStatus);

	if (!applied)
	{
		return false;
	}

	m_Preview.PreviewIsolationElementIds = std::move(ids);

	if (m_Preview.PreviewIsolationElementIds.empty())
	{
		m_Preview.eFilter = EFFECT_PREVIEW_FILTER::COMPLETE;
	}

	m_strClassMovieStatus = m_Preview.strStatus;

	return true;
}

// V1 문서의 EffectId로 저작 트리의 부모를 찾아 발탄 생성 폴더 형식이면 소유 PatternId를 출력하고 성공을 반환한다.
bool_t CEffect_Tool::Try_GetValtanCreationPattern(const string& EffectId, string& PatternId) const
{
	const auto Parent =
		m_Sequencer.AuthoringParents.find(Parent_Key({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, EffectId}));

	return Parent != m_Sequencer.AuthoringParents.end() &&
		   CEffectAuthoringResourceTree::Try_ParseValtanCreationParent(Parent->second, PatternId);
}

// 문서 이름이 검색어와 다를 때 내부 요소의 ID와 표시 이름까지 확인한다.
bool CEffect_Tool::Matches_ElementSearch(const EFFECT_DOCUMENT_DESC& document, const string& search)
{
	// 판단 1. document.Elements의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& element : document.Elements)
	{
		if (EffectToolDetail::Contains_NoCase(element.strElementId, search) ||
			EffectToolDetail::Contains_NoCase(element.strDisplayName, search))
		{
			return true;
		}
	}

	return false;
}

void CEffect_Tool::Bind_WorldResource(const string& assetId, bool draft)
{
	if (draft)
	{
		Try_BindMeshAuthoringResource(assetId);
		return;
	}

	Try_BindResource(assetId);
}

// 선별한 요소에서 참조하는 궤적만 원래 순서대로 남긴다.
void CEffect_Tool::Remove_UnusedHistories(EFFECT_DOCUMENT_DESC& document)
{
	auto& histories = document.RuntimeExtensions.BakedEdgeHistories;
	auto output = histories.begin();

	for (auto history = histories.begin(); history != histories.end(); ++history)
	{
		for (const auto& element : document.Elements)
		{
			// 판단 1. 이번 순회의 시각 기준은 history이다. element.RuntimeCarrier.strHistoryId 값이 다르면 이 항목을 건너뛴다.
			if (element.RuntimeCarrier.strHistoryId != history->strHistoryId)
			{
				continue;
			}

			if (output != history)
			{
				*output = std::move(*history);
			}

			++output;
			break;
		}
	}

	histories.erase(output, histories.end());
}

// m_Sequencer.AuthoringWorldObjects의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
bool CEffect_Tool::Is_AuthoringWorldResource(const string& id, EFFECT_RESOURCE_FILE_KIND kind) const
{
	if (!m_Sequencer.bAuthoringWorldLoaded || id.empty())
	{
		return false;
	}

	// 판단 1. m_Sequencer.AuthoringWorldObjects에서 id에 대응하는 항목을 찾기 위해 row를 하나씩 대조한다.
	for (const auto& row : m_Sequencer.AuthoringWorldObjects)
	{
		if (!row.error.empty())
		{
			continue;
		}

		if ((kind == EFFECT_RESOURCE_FILE_KIND::MODEL && row.resource.modelAssetId == id) ||
			(kind == EFFECT_RESOURCE_FILE_KIND::TEXTURE && row.resource.diffuseTextureAssetId == id))
		{
			return true;
		}
	}

	return false;
}

// key.eOwnerKind 값이 EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT와 다른 경우 또는 key가 유효하지 않은 경우 false를 반환한다. 입력 document를 Apply_ParticleSystemDraft에 전달한다.
bool CEffect_Tool::Resolve_AuthoringOccurrenceDocument(
	const EFFECT_RESOURCE_KEY& key, EFFECT_DOCUMENT_DESC& document, string& error) const
{
	if (key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT || !key.Is_Valid())
	{
		error = "Invalid V1 Effect reference.";
		return false;
	}

	// An explicit staged document already contains the intended Detail/Model edits.
	// Reapplying the old active draft here would overwrite the transaction candidate.
	if (m_pAuthoringRefreshDocument && m_pAuthoringRefreshDocument->strEffectAssetId == key.strStableId)
	{
		document = *m_pAuthoringRefreshDocument;
	}
	else if (m_ActiveDocument && m_ActiveDocument->strEffectAssetId == key.strStableId)
	{
		document = *m_ActiveDocument;

		if (m_EffectDetail.bParticleSystemDraftDirty && !Apply_ParticleSystemDraft(document))
		{
			error = "The particle-system draft could not be applied.";
			return false;
		}

		if (m_EffectDetail.bDetailDraftDirty && !Apply_DetailDraft(document))
		{
			error = m_EffectDetail.strStatus;
			return false;
		}

		if (m_EffectDetail.bModelCueDraftDirty && !Apply_ModelCueDraft(document))
		{
			error = "The model-cue draft could not be applied.";
			return false;
		}
	}
	else
	{
		const auto path = CEffectCatalog::Get_DirectAuthoredPath(key.strStableId);

		if (!CEffectDocumentCodec::Load(path, document, error))
		{
			return false;
		}
	}

	// 판단 1. 저장 파일을 읽은 뒤 문서 내부 ID와 선택 행의 안정 ID를 대조한다. 다른 이펙트 문서가 같은 경로로 옮겨졌다면 미리보기용 사본으로 넘기지 않는다.
	if (document.strEffectAssetId != key.strStableId)
	{
		error = "Saved Effect identity does not match the selected row.";
		return false;
	}

	return true;
}

bool CEffect_Tool::Create_AuthoringOccurrence(
	const EFFECT_RESOURCE_KEY& key,
	const vector<string>& elementIds,
	const float4x4_t& root,
	shared_ptr<CEffectObject>& object,
	uint32_t& previewStartMs,
	uint32_t& previewEndMs,
	string& error)
{
	EFFECT_DOCUMENT_DESC document;

	// 판단 1. CEffectDocumentCodec::Validate_Drawable도 document를 사용하므로 먼저
	// Resolve_AuthoringOccurrenceDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve_AuthoringOccurrenceDocument(key, document, error))
	{
		return false;
	}

	if (!elementIds.empty())
	{
		if (!CEffectDocumentCodec::Validate_Drawable(document, error))
		{
			return false;
		}

		EFFECT_DOCUMENT_DESC selected;

		if (!Build_ElementsPreviewDocument(document, elementIds, selected, error))
		{
			return false;
		}

		string label;

		if (!Resolve_ElementsPreviewWindow(selected, elementIds, previewStartMs, previewEndMs, label, error))
		{
			return false;
		}

		document = std::move(selected);
		Remove_UnusedHistories(document);
	}

	if (!CEffectDocumentCodec::Validate_Drawable(document, error))
	{
		return false;
	}

	const auto immutableDocument = std::make_shared<const EFFECT_DOCUMENT_DESC>(std::move(document));
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> projection;
	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> prepared;

	// Whole-document and selected previews use the same validated payload.
	// An ordinary v15 document does not need a runtime-carrier projection.
	if (CEffectDocumentCodec::Requires_DocumentOwnedRuntimeProjection(*immutableDocument))
	{
		if (!CEffectVisualProgramCorpusCodec::Create_DocumentOwnedRuntimeProjection(
				immutableDocument,
				projection,
				error) ||
			!projection || !projection->Is_Valid() || projection->Get_DocumentShared().get() != immutableDocument.get())
		{
			if (error.empty())
			{
				error = "The authored Effect runtime projection is invalid.";
			}

			return false;
		}

		if (!CEffectDocumentRenderer::Prepare_VisualProgramDocument(
				m_pDevice,
				m_pContext,
				projection,
				prepared,
				error) ||
			!prepared)
		{
			if (error.empty())
			{
				error = "The authored Effect runtime resources could not be prepared.";
			}

			return false;
		}
	}

	const uint32_t level = CGameInstance::Get().Get_CurrentLevelID();

	CEffectObject::EFFECT_OBJECT_DESC desc{};
	desc.RootWorld = root;
	desc.bAutoPlay = false;
	shared_ptr<CGameObject> clone;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(LEVEL::STATIC),
				L"Prototype_GameObject_EffectObject",
				level,
				AUTHORING_LAYER,
				&desc,
				&clone)))
	{
		error = "EffectObject prototype is not available in this level.";
		return false;
	}

	auto staged = std::dynamic_pointer_cast<CEffectObject>(clone);
	const bool isStaged =
		staged && (projection ? staged->Stage_PrevalidatedVisualProgramDocument(projection, prepared, error)
							  : staged->Stage_Document(*immutableDocument, error));

	if (!isStaged || (!elementIds.empty() && !staged->Set_SubmissionElementSet(elementIds, error)))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(level, AUTHORING_LAYER, clone);
		return false;
	}

	staged->Set_RootWorld(root);
	staged->Set_Playing(false);
	staged->Set_Visible(false);
	m_Sequencer.AuthoringOccurrenceLevels.emplace(staged.get(), level);
	m_Sequencer.AuthoringOccurrenceDocuments.emplace(staged.get(), immutableDocument);
	object = std::move(staged);

	return true;
}

void CEffect_Tool::Attach_AuthoringSaved()
{
	if (!m_Sequencer.pResources || !m_ActiveDocument)
	{
		return;
	}

	string status;
	string PatternId;
	const bool_t bValtanCreatedFolder = Try_GetValtanCreationPattern(m_ActiveDocument->strEffectAssetId, PatternId);
	const auto Parent = m_Sequencer.AuthoringParents.find(
		Parent_Key({EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId}));
	int32_t iKoukuGate = 0;
	const bool_t bKoukuCreatedFolder =
		Parent != m_Sequencer.AuthoringParents.end() &&
		CEffectAuthoringResourceTree::Try_ParseKoukuCreationParent(Parent->second, iKoukuGate);
	const bool_t bCreatedFolder = bValtanCreatedFolder || bKoukuCreatedFolder;
	const VALTAN_PATTERN_VIEW* pPattern = PatternId.empty() ? nullptr : Find_ValtanPattern(PatternId);
	const bool_t bNewSavedRow =
		bCreatedFolder && !m_DirectAuthoredEditableEntries.contains(m_ActiveDocument->strEffectAssetId);

	if (!m_Sequencer.pResources->Attach_Saved(
			EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT,
			m_ActiveDocument->strEffectAssetId,
			m_ActiveDocument->strDisplayName,
			m_Sequencer.AuthoringParents[Parent_Key(
				{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_ActiveDocument->strEffectAssetId})],
			status,
			pPattern ? pPattern->strDisplayName : PatternId))
	{
		// 판단 1. 본문 저장은 끝났어도 제작 소속 저장이 끝나야 Save 성공으로 처리한다.
		// dirty를 유지해 전환을 보호하고 metadata Reload 뒤 같은 Save로 재시도한다.
		m_bDocumentDirty = true;
		m_strDocumentStatus += " Effect saved; tree placement needs retry: " + status;
	}
	else if (bNewSavedRow)
	{
		// 최초 저장만 목록에 반영한다. 이미 열린 source의 일반 튜닝 Save는 전체 목록을 다시 읽지 않는다.
		(void)Refresh_DataFiles();

		if (bValtanCreatedFolder)
		{
			(void)Refresh_ValtanPatternTree();
		}

		if (bKoukuCreatedFolder)
		{
			// 본문과 분류가 모두 저장된 뒤 메모리 신규 행을 정식 저장 행으로 교체한다.
			m_AllEffectsView.bSavedEffectOrganizationLoaded = false;
			m_AllEffectsView.bRevealCreatedEffect = true;
		}
	}
}

void CEffect_Tool::Render_SequencerWindow()
{
	if (m_Sequencer.pSequencer && !Has_ClassMovieContext())
	{
		// Engine::CProfilerScope SequencerProfile(
		// CGameInstance::Get().Get_Profiler(), "EffectTool.SequencerWindow");
		m_Sequencer.pSequencer->Render_Sequencer("Effect Sequencer###EffectAuthoring", true);
	}
}

NS_END
