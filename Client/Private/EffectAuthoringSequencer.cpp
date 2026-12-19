// 모델·스킬·발탄 편집 대상을 불러와 애니메이션·이펙트 시계를 진행하고 시퀀스 저장과 미리보기 자원 수명을 관리한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "EffectAuthoringSequencer.h"
#include "Effect_Tool.h"
#include "EffectAuthoringV2Pane.h"
#include "Timeline_Playback.h"
#include "EffectSequenceDataParser.h"
#include "ActionPresentationTimeline.h"
#include "Loading_CharacterSkillBinding.h"
#include "Loading_CharacterEffectCue.h"
#include "CharacterActionCombatDocument.h"
#include "SoundCueCatalog.h"
#include "RuntimeAssetRoot.h"
#include "Character.h"
#include "CharacterSpec.h"
#include "CompositionTimeline.h"
#include "DataJson.h"
#include "EffectEditingSession.h"
#include "EffectRecoveryCamera.h"
#include "Effect_Object.h"
#include "Loading_EffectDocumentCodec.h"
#include "Effect_Presentation.h"
#include "Level_Development.h"
#include "Gameplay/MaharakaWaterpangContract.h"
#include "GameInstance.h"
#include "Model.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "PlayerSkillCatalog.h"
#include "ProjectDataRoot.h"
#include "Loading_EffectCatalog.h"
#include "Transform.h"
#include "UIInputRouter.h"
#include "ValtanPatternTree.h"
#include <cctype>
#include <cstdio>
#include <locale>

NS_BEGIN(Client)
const uint32_t CEffectAuthoringSequencer::MAX_SEQUENCE_MS = CEffectSequenceDataParser::MAX_DURATION_MS;

// 시퀀스 ID를 편집 버퍼에 복사하고 초기 배치·방향 행렬로 미리보기 기준점을 준비한다.
// 생성 위치 · CEffect_Tool_V2::Configure_AuthoringWorkspace(Effect_Tool_V2.cpp), CEffect_Tool::Create_CompositionSequencer(Effect_Tool_Workspace.cpp), CAuthoringPreviewSession::Preview_RecoveryCamera(AuthoringPreviewSession.cpp)에서 이 형식의 소유 객체를 생성한다.
CEffectAuthoringSequencer::CEffectAuthoringSequencer(
	ComPtr<ID3D11Device> device,
	ComPtr<ID3D11DeviceContext> context,
	shared_ptr<CCharacterPreviewPanel> panel,
	const char* sequenceId,
	CEffect_Tool* pEffectTool)
	: m_Device(std::move(device)), m_Context(std::move(context)), m_Panel(std::move(panel)), m_pEffectTool(pEffectTool)
{
	std::snprintf(m_SequenceId, sizeof(m_SequenceId), "%s", sequenceId);
	XMStoreFloat4x4(&m_WorldRoot, XMMatrixIdentity());

	// 판단 1. 표시 장치가 있는 세션만 카메라 앞을 초기 배치로 사용한다. 값 편집은 장면 파이프라인 없이도 가능하다.
	if (m_Device && m_Context)
	{
		if (const auto* world = CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW))
		{
			const auto matrix = XMLoadFloat4x4(world);

			XMStoreFloat4x4(
				&m_WorldRoot,
				XMMatrixTranslationFromVector(matrix.r[3] + XMVector3Normalize(matrix.r[2]) * 5.f));
		}
	}
}

CEffectAuthoringSequencer::~CEffectAuthoringSequencer()
{
	Stop();
}

// player 값이 m_Player와 같은 경우 이 단계에서 반환한다. player 값을 m_Player에 기록한다. 입력 player를 m_Kouku.Set_Player에 전달한다.
void CEffectAuthoringSequencer::Set_Player(CKoukuSaydonPresentationPlayer* player)
{
	if (player == m_Player)
	{
		return;
	}

	Stop();
	m_Player = player;
	m_Kouku.Set_Player(player);
}

void CEffectAuthoringSequencer::Set_V2Pane(CEffectAuthoringV2Pane& pane)
{
	m_pV2Pane = &pane;
}

// 직접 호출 · CEffect_Tool::Resolve_AuthoringSourceAnchors(Effect_Tool.cpp)
bool CEffectAuthoringSequencer::Resolve_KoukuSourceAnchors(
	const EFFECT_DOCUMENT_DESC& document,
	const float4x4_t& root,
	const float seconds,
	unordered_map<string, float4x4_t>& anchors,
	string& error) const
{
	EFFECT_V2_TARGET target;
	EFFECT_V2_TARGET_VIEW view;
	const auto* model =
		m_KoukuEffectPreview ? (m_KoukuEffectPreview->model ? &*m_KoukuEffectPreview->model : nullptr) : &m_Kouku;
	const auto member =
		m_KoukuEffectPreview && model && !model->Actors().empty() ? model->Actors().front().memberId : m_AnchorMember;

	if (!Uses_KoukuSourceModel() || !model || !model->Resolve_Target(member, target, view))
	{
		error = "The selected Kouku animation target is unavailable.";
		return false;
	}

	const bool usePreviewSource = m_KoukuEffectPreview && m_KoukuEffectPreview->assetId == document.strEffectAssetId &&
								  m_KoukuEffectPreview->sourceModelPreview;

	// 판단 1. 미리보기에서 원본 모델 자료를 보유했다면 그 자료와 기준 시각 오프셋을 한 쌍으로 쓴다. 다른 모델 시계에 맞춰 본 앵커를 읽지 않는다.
	const auto* source = usePreviewSource ? &*m_KoukuEffectPreview->sourceModelPreview : nullptr;

	// 고정 간격으로 생성되는 궤적 샘플은 화면에 표시한 Pattern 자세의 시계를 사용한다.
	const float sourceSeconds = seconds + (usePreviewSource ? m_KoukuEffectPreview->modelStartMs * .001f : 0.f);

	return CKoukuSaydonPresentationPlayer::Sample_SourceAnchorWorlds(
		document,
		view,
		root,
		sourceSeconds,
		anchors,
		error,
		source);
}

bool CEffectAuthoringSequencer::Load_SequenceSnapshot(EFFECT_ROW& row)
{
	// 판단 1. 편집 중인 리소스는 저장 전 초안을 사용하고 그 외 배치는 카탈로그에서 읽는다.
	if (m_pV2Pane && m_pV2Pane->Owns_Resource(row.key))
	{
		EFFECT_RESOURCE_KEY selected;

		return m_pV2Pane->Snapshot(selected, row.snapshot, m_Status);
	}

	const auto owner = row.key.eOwnerKind;

	if (m_pV2Pane && owner != EFFECT_RESOURCE_OWNER_KIND::V2_LEAF && owner != EFFECT_RESOURCE_OWNER_KIND::V2_GROUP)
	{
		m_Status = "Open V1 Effects in Effect Tool V1.";
		return false;
	}

	const auto kind =
		owner == EFFECT_RESOURCE_OWNER_KIND::V2_GROUP ? EFFECT_V2_RESOURCE_KIND::GROUP : EFFECT_V2_RESOURCE_KIND::LEAF;

	return CEffectV2Catalog::Get().Load_ResourceSnapshot(kind, row.key.strStableId, row.snapshot, m_Status);
}

void CEffectAuthoringSequencer::Render_WorkbenchDetail()
{
	Render_SelectedBoxDetail(BOX_DETAIL_HOST::WORKBENCH);
}

// 직접 호출 · CCharacterActionWorkbench::Open_Composition(CharacterActionWorkbench.cpp)
// Ensure_RecoveryCameraSaved(m_Status) 검사를 통과하지 못한 경우 false를 반환한다. sequenceId 값을 m_PersistedSequenceId에 기록한다. CProjectDataRoot가 관리하는 상태의 조회를 Resolve에 맡긴다.
bool CEffectAuthoringSequencer::Open_CharacterModelSequence(const string& sequenceId, const bool loadSaved)
{
	if (!Ensure_RecoveryCameraSaved(m_Status))
	{
		return false;
	}

	if (m_Dirty || !CEffectV2Document::Is_ValidEffectId(sequenceId) || sequenceId.size() >= sizeof(m_SequenceId))
	{
		m_Status = "Save the current sequence before selecting another action";
		return false;
	}

	std::filesystem::path path;

	// 판단 1. CEffectSequenceDataParser::Read_File도 path를 사용하므로 먼저 Resolve_Path의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!CEffectSequenceDataParser::Resolve_Path(sequenceId, path, m_Status))
	{
		return false;
	}

	string bytes;
	bool exists = false;

	if (!CEffectSequenceDataParser::Read_File(path, bytes, exists, m_Status))
	{
		return false;
	}

	const string previousId = m_SequenceId;
	std::snprintf(m_SequenceId, sizeof(m_SequenceId), "%s", sequenceId.c_str());

	if (!exists || !loadSaved)
	{
		m_SequenceBaseline = std::move(bytes);
		m_SequenceExisted = exists;
		m_PersistedSequenceId = sequenceId;
		Reset_TimelineHistory();
		return true;
	}

	const auto skillId = m_CharacterActionSkillId;

	if (!Load_Sequence())
	{
		std::snprintf(m_SequenceId, sizeof(m_SequenceId), "%s", previousId.c_str());
		return false;
	}

	m_CharacterActionSkillId = skillId;

	return true;
}

// 직접 호출 · CCharacterActionWorkbench::Save_Composition(CharacterActionWorkbench.cpp)
// Ensure_RecoveryCameraSaved(status) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 binding로 이동해 보관한다. left 항목을 정렬해 후속 작업에 넘긴다.
bool CEffectAuthoringSequencer::Export_CharacterModelAction(
	ANIMATION_SKILL_BINDING& binding,
	ANIMATION_EFFECT_CUE_DOCUMENT& cues,
	const string& soundOwner,
	string& status,
	const bool presentationOnly)
{
	if (!Ensure_RecoveryCameraSaved(status))
	{
		return false;
	}

	if (!m_CustomAnimation || m_AnimationRows.empty() || !Validate_AnimationRows(m_AnimationRows))
	{
		status = "Select a valid model action before saving its Product binding";
		return false;
	}

	if (!presentationOnly && (!m_Colliders.empty() || !m_CameraRows.empty()))
	{
		status =
			"Collider and Camera rows belong to Save Effect Sequence; this Product binding has no combat/camera authority";
		return false;
	}

	auto rows = m_AnimationRows;
	std::ranges::stable_sort(rows, {}, &CLIP::startMs);
	ANIMATION_SKILL_BINDING staged;
	staged.iSkillId = binding.iSkillId;
	staged.Stages.push_back({});
	ANIMATION_EFFECT_CUE_DOCUMENT events;
	events.strAnimationAssetId = m_AssetName;
	uint32_t end = 0u;

	// 판단 1. Clips에 넣을 값은 rows의 각 항목에서 가져온다.
	for (const auto& row : rows)
	{
		if (row.muted || row.loop || row.startMs != end)
		{
			status =
				"Product chains require consecutive, unmuted, non-looping animation rows; save gaps/loops as a sequence or bake them into an authored bone clip";
			return false;
		}

		uint32_t index = 0u;
		float ticks = 0.f, tickRate = 0.f;

		if (!CAnimation_Playback::Read_ClipMetadata(
				CAnimationTargetService::Resolve_Model(),
				row.clipName,
				index,
				ticks,
				tickRate))
		{
			status = "Cannot resolve the Product animation source duration.";
			return false;
		}

		const ACTION_PRESENTATION_CLIP_TIMING
			timing{ticks / tickRate, row.sourcePlayMs, row.playRate, false, row.sourceStartMs * .001f};
		float sourceDuration = 0.f, wallDuration = 0.f;

		// 판단 1-1. std::ceil도 wallDuration를 사용하므로 먼저 Resolve_ClipDuration의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CActionPresentationTimeline::Resolve_ClipDuration(timing, sourceDuration, wallDuration))
		{
			return false;
		}

		const auto wallMs = static_cast<uint32_t>(std::ceil(wallDuration * 1000.f));
		uint32_t playMs = row.sourcePlayMs;

		if (row.durationMs > wallMs + 1u)
		{
			status =
				"This Animation box holds beyond its source. Adjust playback rate or bake the hold before saving Product clips.";
			return false;
		}

		if (row.durationMs + 1u < wallMs)
		{
			playMs = (std::max)(1u, static_cast<uint32_t>(std::floor(row.durationMs * row.playRate)));
		}

		staged.Stages.front().Clips.push_back({row.clipName, playMs, row.playRate, row.sourceStartMs, row.id});
		end += row.durationMs;
	}

	vector<pair<size_t, string>> cueProjections;

	vector<uint32_t> projectionTimes;

	for (const auto& row : m_Effects)
	{
		if (row.muted || row.productExternalOwner)
		{
			continue;
		}

		const auto* clip = CAnimation_Playback::Find_ActiveClip(rows, row.startMs);

		if (row.productScalePolicy || row.productSourcePlayRate != 1.f || row.productSourceOffsetMs != 0u)
		{
			status = "This Effect source clock/scale policy cannot be exported to Character Product cues.";
			return false;
		}

		// 판단 2. clip의 멤버 clipName에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!clip || row.screenPost || row.worldAnchor || row.key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
		{
			status = "Product cues require a V1 Effect anchored to a playing model clip";
			return false;
		}

		ANIMATION_EFFECT_CUE cue;
		cue.strClipName = clip->clipName;
		cue.iStartMs =
			clip->sourceStartMs + static_cast<uint32_t>(std::llround((row.startMs - clip->startMs) * clip->playRate));
		cue.iEndMs = cue.iStartMs + static_cast<uint32_t>(std::llround(row.durationMs * clip->playRate));
		cue.strEffectAssetId = row.key.strStableId;
		cue.strAnchorSlotId = row.anchorSlotId;
		cue.LocalTransform.vPosition = row.offset;
		cue.LocalTransform.vRotationDegrees = row.rotation;
		cue.LocalTransform.vScale = row.scale;
		cue.eFollowPolicy = row.productSnapshot ? EFFECT_FOLLOW_POLICY::SNAPSHOT : EFFECT_FOLLOW_POLICY::FOLLOW;
		cue.eOrientationPolicy =
			row.productActionFacing ? EFFECT_ORIENTATION_POLICY::ACTION_FACING : EFFECT_ORIENTATION_POLICY::ANCHOR;
		cue.eStopPolicy = row.productNaturalDuration ? EFFECT_STOP_POLICY::NATURAL : EFFECT_STOP_POLICY::CUE_END;
		cueProjections.emplace_back(static_cast<size_t>(clip - rows.data()), Build_CueSignature(cue));
		projectionTimes.push_back(cue.iStartMs);
		events.Cues.push_back(std::move(cue));
	}

	CSoundCueCatalog::EVENT_VARIANTS variants;
	string soundStatus;

	if (!m_Sounds.empty() && !CSoundCueCatalog::Load_ClassSnapshot(soundOwner, variants, soundStatus))
	{
		status = soundStatus;
		return false;
	}

	for (const auto& row : m_Sounds)
	{
		if (row.muted)
		{
			continue;
		}

		const auto* clip = CAnimation_Playback::Find_ActiveClip(rows, row.startMs);

		if (!clip || row.sourceStartMs || std::abs(row.volume - 1.f) > .0001f)
		{
			status = "Product sound cues require full catalog events at unit volume";
			return false;
		}

		string event;
		const auto labeled = variants.find(row.label);

		if (labeled != variants.end() &&
			std::find(labeled->second.begin(), labeled->second.end(), row.assetId) != labeled->second.end())
		{
			event = labeled->first;
		}

		if (event.empty())
		{
			for (const auto& [name, assets] : variants)
			{
				if (std::find(assets.begin(), assets.end(), row.assetId) != assets.end())
				{
					if (!event.empty() && event != name)
					{
						status = "Sound asset belongs to multiple events; select an unambiguous event";
						return false;
					}

					event = name;
				}
			}
		}

		// 판단 3. event에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
		if (event.empty())
		{
			status = "Sound is not in this action's sound catalog";
			return false;
		}

		const auto start =
			clip->sourceStartMs + static_cast<uint32_t>(std::llround((row.startMs - clip->startMs) * clip->playRate));

		events.Sounds.push_back({clip->clipName, start, event});
		cueProjections.emplace_back(
			static_cast<size_t>(clip - rows.data()),
			"S " + std::to_string(start) + " " + event);
		projectionTimes.push_back(start);
	}

	for (size_t first = 0u; first < rows.size(); ++first)
	{
		for (size_t second = first + 1u; second < rows.size(); ++second)
		{
			if (rows[first].clipName != rows[second].clipName)
			{
				continue;
			}

			const auto begin = (std::max)(rows[first].sourceStartMs, rows[second].sourceStartMs);
			const auto end =
				(std::min)(rows[first].sourceStartMs +
							   static_cast<uint32_t>(std::ceil(rows[first].durationMs * rows[first].playRate)),
						   rows[second].sourceStartMs +
							   static_cast<uint32_t>(std::ceil(rows[second].durationMs * rows[second].playRate)));

			if (end <= begin)
			{
				continue;
			}

			vector<string> left, right;

			for (size_t cue = 0u; cue < cueProjections.size(); ++cue)
			{
				if (projectionTimes[cue] >= begin && projectionTimes[cue] < end)
				{
					if (cueProjections[cue].first == first)
					{
						left.push_back(cueProjections[cue].second);
					}

					if (cueProjections[cue].first == second)
					{
						right.push_back(cueProjections[cue].second);
					}
				}
			}

			std::sort(left.begin(), left.end());
			std::sort(right.begin(), right.end());

			if (left != right)
			{
				status =
					"Repeated source clips have different Effect/Sound cues. Apply the edit to every occurrence or use separate authored clips before Product Save.";
				return false;
			}
		}
	}

	binding = std::move(staged);
	cues = std::move(events);

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Append_CharacterAnimation
bool CEffectAuthoringSequencer::Can_AppendCharacterAnimation(
	const COMPOSITION_ANIMATION_RESOURCE& resource, const bool replace, string& status) const
{
	const auto model = CAnimationTargetService::Resolve_Model();

	// 판단 1. 활성 미리보기의 캐릭터 에셋과 선택한 애니메이션 리소스가 같은지 확인하고, 교체 모드에서는 교체 대상 행도 검사한다. 거부 사유를 status에 기록한다.
	if (!m_Panel || !m_Panel->Is_PreviewActive() || !model || resource.strTargetAssetName != m_AssetName ||
		m_AssetName != CAnimationTargetService::Resolve_AssetName() || !m_CustomAnimation)
	{
		status = "Select this model's Character action before appending its animation.";
		return false;
	}

	uint32_t index = 0u;
	float ticks = 0.f, rate = 0.f;

	if (!CAnimation_Playback::Read_ClipMetadata(model, resource.strRuntimeClip, index, ticks, rate))
	{
		status = "The animation is missing or ambiguous on the selected model.";
		return false;
	}

	if (replace && (m_SelectedTrack != TRACK_KIND::ANIMATION ||
					(Find_TimelineRow(m_AnimationRows, m_SelectedRowId) == m_AnimationRows.end())))
	{
		status = "Select the Animation box to replace.";
		return false;
	}

	return true;
}

// 직접 호출 · CCharacterActionWorkbench::Append_CompositionAnimationResource(CharacterActionWorkbench.cpp)
// Can_AppendCharacterAnimation에서 resource, replace, status를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool CEffectAuthoringSequencer::Append_CharacterAnimation(
	const COMPOSITION_ANIMATION_RESOURCE& resource, const bool replace, string& status)
{
	if (!Can_AppendCharacterAnimation(resource, replace, status))
	{
		return false;
	}

	bool result = false;

	if (replace)
	{
		auto row = *Find_TimelineRow(m_AnimationRows, m_SelectedRowId);
		row.clipName = row.label = resource.strRuntimeClip;
		row.sourceStartMs = row.sourcePlayMs = 0u;
		uint32_t index = 0u;
		float ticks = 0.f, rate = 0.f;

		if (!CAnimation_Playback::Read_ClipMetadata(
				CAnimationTargetService::Resolve_Model(),
				row.clipName,
				index,
				ticks,
				rate))
		{
			return false;
		}

		const double duration = std::ceil(static_cast<double>(ticks) / rate / row.playRate * 1000.0);

		// 판단 1. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(duration) || duration < 1.0 || duration > MAX_SEQUENCE_MS)
		{
			status = "Replacement duration exceeds the composition range.";
			return false;
		}

		row.durationMs = static_cast<uint32_t>(duration);
		result = Apply_AnimationRow(row);
	}
	else
	{
		result = Append_Animation(resource.strRuntimeClip, true);
	}

	status = m_Status;

	return result;
}

// Validate_AnimationRows에 m_AnimationRows를 인자로 전달한다.
bool CEffectAuthoringSequencer::Rebind_CharacterModel(string& status)
{
	if (!m_Panel || !m_Panel->Is_PreviewActive() || m_AssetName != CAnimationTargetService::Resolve_AssetName() ||
		!m_CustomAnimation || !Validate_AnimationRows(m_AnimationRows))
	{
		status = "Restore this composition's exact model before continuing: " + m_AssetName;
		return false;
	}

	for (const auto& row : m_Effects)
	{
		// 판단 1. 모델을 다시 연결하면 본 앵커가 달라질 수 있다. 독립 월드 앵커를 제외한 각 이펙트 행을 새 모델에서 다시 검증한다.
		if (!row.worldAnchor && !Validate_Anchor(row.anchorSlotId, true, false))
		{
			status = m_Status;
			return false;
		}
	}

	Stop();
	m_InventoryGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	Refresh_ModelResources();
	status = "Restored the composition model; animation and Effect drafts were preserved.";

	return true;
}

bool CEffectAuthoringSequencer::Can_Undo() const
{
	return !Has_PendingBoxEdit() && !m_RecoveryCameraSession.Is_Dirty() &&
		   (m_TimelineHistory.Can_Undo() || m_TimelineHistory.Is_Pending());
}

bool CEffectAuthoringSequencer::Can_Redo() const
{
	return !Has_PendingBoxEdit() && !m_RecoveryCameraSession.Is_Dirty() && m_TimelineHistory.Can_Redo();
}

bool CEffectAuthoringSequencer::Undo()
{
	Finish_TimelineEdit();

	if (!Can_Undo())
	{
		return false;
	}

	const auto* entry = m_TimelineHistory.Prepare_Undo();

	if (!entry || !Restore_TimelineHistory(entry->before, entry->after))
	{
		return false;
	}

	m_TimelineHistory.Finish_Undo();

	return true;
}

bool CEffectAuthoringSequencer::Redo()
{
	Finish_TimelineEdit();

	if (!Can_Redo())
	{
		return false;
	}

	const auto* entry = m_TimelineHistory.Prepare_Redo();

	if (!entry || !Restore_TimelineHistory(entry->after, entry->before))
	{
		return false;
	}

	m_TimelineHistory.Finish_Redo();

	return true;
}

void CEffectAuthoringSequencer::Set_WorkbenchSaveCallback(function<bool()> callback)
{
	m_WorkbenchSave = std::move(callback);
}

bool CEffectAuthoringSequencer::Save_WorkbenchSequence()
{
	return Save_Sequence();
}

void CEffectAuthoringSequencer::Refresh_ModelResources()
{
	m_ResourceModelGeneration = ~uint64_t{0u};
}

void CEffectAuthoringSequencer::Set_AnimationResourcePreviewEnabled(bool enabled)
{
	m_AnimationResourcePreviewEnabled = enabled;
}

void CEffectAuthoringSequencer::Refresh_AnimationResources()
{
	m_ResourcesLoaded = false;
}

void CEffectAuthoringSequencer::Render_ModelView()
{
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		m_Interaction = true;
	}

	ImGui::PushID("EffectAuthoringModel");
	Render_PreviewPlacementControls();
	ImGui::SeparatorText("Animation sequence");

	// 판단 1. ‘No model sequence’에 선택 입력이 들어온 프레임에만 Stop을 호출한다.
	if (ImGui::SmallButton("No model sequence"))
	{
		TIMELINE_EDIT edit(*this);

		Stop();
		m_SelectedSequence.clear();
		m_AnimationRows.clear();
		m_CustomAnimation = false;
		m_UseKouku = false;
		m_Dirty = true;
	}

	int source = m_UseKouku ? 1 : 0;

	if (ImGui::Combo("Pattern source", &source, "Selected character / Valtan\0KoukuSaydon Patterns\0"))
	{
		TIMELINE_EDIT edit(*this);

		Stop();
		m_UseKouku = source == 1;
		m_AnimationRows.clear();
		m_CustomAnimation = false;
		m_ClockMs = 0;
		m_Dirty = true;
	}

	if (m_UseKouku)
	{
		ImGui::TextWrapped(
			"Source-attached Effects use their saved boss and animation. Play All automatically includes props from their unique linked Pattern; internal left/right bone groups stay independent.");

		if (ImGui::BeginChild("KoukuPatternList", {0.f, 220.f}, ImGuiChildFlags_Borders))
		{
			Draw_KoukuInventory();
		}

		ImGui::EndChild();
		ImGui::Checkbox("Use selected Pattern props (Play All / Play Group)", &m_PreviewSavedHandProps);
		ImGui::TextWrapped(
			"Enable this to override automatic source props, or to select a gun for a neutral WORLD Effect.");

		if (m_PreviewSavedHandProps)
		{
			ImGui::TextWrapped(
				"Prop Pattern: %s",
				m_ExplicitKoukuPatternId.empty() ? "Select one Pattern above" : m_ExplicitKoukuPatternId.c_str());
			ImGui::BeginDisabled(m_ExplicitKoukuPatternId.empty());

			if (ImGui::SmallButton("Load saved Object anchors"))
			{
				CEffectCompositionModelPreview staged;
				staged.Set_Player(m_Player);

				if (staged.Select_WorldEffectContext(m_ExplicitKoukuPatternId))
				{
					m_PreviewPropChoices = staged.Props();
					m_PreviewPropPatternId = m_ExplicitKoukuPatternId;
					++m_PreviewPropReferenceRevision;

					if ((std::ranges::find(
							 m_PreviewPropChoices,
							 m_PreviewWorldOccurrenceId,
							 &EFFECT_COMPOSITION_MODEL_PROP::occurrenceId) == m_PreviewPropChoices.end()))
					{
						m_PreviewWorldOccurrenceId.clear();
					}

					m_Status =
						"Loaded saved Object anchors. Choose a gun for a neutral WORLD Effect, or Source model for an internally attached Effect.";
				}
				else
				{
					m_Status = staged.Status();
				}
			}

			ImGui::EndDisabled();

			const auto selectedProp = std::ranges::find(
				m_PreviewPropChoices,
				m_PreviewWorldOccurrenceId,
				&EFFECT_COMPOSITION_MODEL_PROP::occurrenceId);
			const string propLabel =
				selectedProp == m_PreviewPropChoices.end()
					? "Source model / internal bones"
					: selectedProp->displayName + " / " + selectedProp->bone + " [" + selectedProp->occurrenceId + "]";

			if (ImGui::BeginCombo("Neutral Effect preview anchor", propLabel.c_str()))
			{
				if (ImGui::Selectable("Source model / internal bones", m_PreviewWorldOccurrenceId.empty()))
				{
					m_PreviewWorldOccurrenceId.clear();
				}

				if (m_PreviewPropPatternId == m_ExplicitKoukuPatternId)
				{
					for (const auto& prop : m_PreviewPropChoices)
					{
						const string label = prop.displayName + " / " + prop.bone + " [" + prop.occurrenceId + "]";

						if (ImGui::Selectable(label.c_str(), prop.occurrenceId == m_PreviewWorldOccurrenceId))
						{
							m_PreviewWorldOccurrenceId = prop.occurrenceId;
						}
					}
				}

				ImGui::EndCombo();
			}

			ImGui::TextWrapped(
				"Save changes in Composition Actions > World Object first. Neutral WORLD Effects use the selected gun's full transform; internally attached Effects keep their source bones. This preview selection is not saved into the Effect.");
		}
	}
	else
	{
		ImGui::Text("Model: %s", CAnimationTargetService::Resolve_AssetName().c_str());

		if (ImGui::Button("Reload saved ordered clips"))
		{
			Reload_ModelSequences();
		}

		if (m_InventoryGeneration != CAnimationTargetService::Resolve_TargetGeneration())
		{
			ImGui::TextWrapped("Select a preview model, then reload its saved skill or Product pattern bindings.");
		}

		if (ImGui::BeginChild("OrderedAnimationList", {0.f, 160.f}, ImGuiChildFlags_Borders))
		{
			for (const auto& sequence : m_Sequences)
			{
				ImGui::PushID(sequence.id.c_str());

				const string label = string(Label(sequence.label, sequence.id)) + "##Sequence";

				if (ImGui::Selectable(label.c_str(), sequence.id == m_SelectedSequence))
				{
					TIMELINE_EDIT edit(*this);

					Select_ModelSequence(sequence.id);
				}

				// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip(
						"%s\n%zu clips / %u ms\n%s",
						sequence.id.c_str(),
						sequence.clips.size(),
						sequence.durationMs,
						sequence.error.c_str());
				}

				ImGui::PopID();
			}
		}

		ImGui::EndChild();
	}

	if (!m_UseKouku)
	{
		int anchor = m_ModelRoot ? 0 : 1;

		if (ImGui::Combo("Effect anchor", &anchor, "Model root\0World\0"))
		{
			TIMELINE_EDIT edit(*this);

			Stop();
			m_ModelRoot = anchor == 0;
			m_Dirty = true;
		}

		if (!m_ModelRoot || !m_Panel || !m_Panel->Is_PreviewActive())
		{
			float3_t position{m_WorldRoot._41, m_WorldRoot._42, m_WorldRoot._43};

			if (ImGui::DragFloat3("Effect world position", &position.x, .05f))
			{
				Begin_TimelineEdit();
				m_WorldRoot._41 = position.x;
				m_WorldRoot._42 = position.y;
				m_WorldRoot._43 = position.z;
				m_Dirty = true;
			}

			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				Finish_TimelineEdit();
			}

			if (ImGui::Button("In front of camera"))
			{
				if (const auto* world = CGameInstance::Get().Get_InverseTransform(D3DTS::VIEW))
				{
					TIMELINE_EDIT edit(*this);
					const auto matrix = XMLoadFloat4x4(world);

					XMStoreFloat4x4(
						&m_WorldRoot,
						XMMatrixTranslationFromVector(matrix.r[3] + XMVector3Normalize(matrix.r[2]) * 5.f));
					m_Dirty = true;
				}
			}
		}
	}

	auto nextAnchorSlotId = m_DefaultAnchorSlotId;

	if (Render_AnchorChoice("New occurrence bone/socket", nextAnchorSlotId))
	{
		// 판단 3. test의 임시 anchor 설정을 먼저 복원한 뒤 사용자의 새 선택을 적용한다.
		// named bone 선택은 현재 generic 모델의 root 모드를 명시적으로 선택한 것이다.
		if (!m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
		{
			Stop();
		}

		const bool modelRoot = nextAnchorSlotId == "root" ? m_ModelRoot : true;

		if (Validate_Anchor(nextAnchorSlotId, modelRoot, m_UseKouku))
		{
			TIMELINE_EDIT edit(*this);

			m_DefaultAnchorSlotId = std::move(nextAnchorSlotId);
			m_ModelRoot = modelRoot;
			m_Dirty = true;
		}
	}

	ImGui::TextWrapped("%s", m_Status.c_str());
	ImGui::PopID();
}

// 화면의 “Use Mouse Pos” 항목의 입력 분기에서 CGameInstance::Get를 호출해 편집 명령을 적용한다.
void CEffectAuthoringSequencer::Render_PreviewPlacementControls()
{
	ImGui::PushID("SceneEffectPlacement");
	ImGui::SeparatorText("Play All / Append Anchor");

	if (m_KoukuEffectPreview && m_KoukuEffectPreview->model && !m_KoukuEffectPreview->worldContextPatternId.empty())
	{
		const auto& preview = *m_KoukuEffectPreview;
		ImGui::TextWrapped(
			"Model props: %s / %zu objects",
			preview.worldContextPatternId.c_str(),
			preview.model->Props().size());

		if (preview.worldOccurrenceId.empty())
		{
			ImGui::TextWrapped(
				"Effect follows its internal bones. Tune Left/Right separately in Current Effect > Group by anchor > Group Center, then Save Changes.");
		}
	}

	int mode = m_ScenePreviewWorldRoot ? 1 : 0;

	if (ImGui::Combo("Placement", &mode, "Player at Play\0World (fixed)\0"))
	{
		if (mode == 0)
		{
			m_ScenePreviewWorldRoot.reset();
			++m_PreviewPlacementRevision;
			m_PreviewPlacementPickPending = false;
			m_Interaction = true;
			m_Status = "Play All and new occurrences will capture the scene player position and facing.";
		}
		else
		{
			float4x4_t root;
			string error;

			if (Capture_ScenePlayerPreviewRoot(root, error))
			{
				Set_WorldPreviewPlacement(
					{root._41, root._42, root._43},
					XMConvertToDegrees(std::atan2(root._31, root._33)));
			}
			else
			{
				Set_WorldPreviewPlacement({m_WorldRoot._41, m_WorldRoot._42, m_WorldRoot._43}, 0.f);
			}
		}
	}

	if (ImGui::Button("Use Player Pos"))
	{
		float4x4_t root;

		if (Capture_ScenePlayerPreviewRoot(root, m_Status))
		{
			Set_WorldPreviewPlacement(
				{root._41, root._42, root._43},
				XMConvertToDegrees(std::atan2(root._31, root._33)));
		}
	}

	ImGui::SameLine();

	// 판단 1. ‘Use Mouse Pos’에 선택 입력이 들어온 프레임에만 m_PreviewPlacementPickPending에 true 값을 저장한다.
	if (ImGui::Button("Use Mouse Pos"))
	{
		m_PreviewPlacementPickPending = true;
		m_PreviewPlacementLeftDown = true;
		m_PreviewPlacementPickLevel = CGameInstance::Get().Get_CurrentLevelID();
		m_Interaction = true;
		m_Status = "Click one visible world surface outside the panels. Esc or right-click cancels.";
	}

	if (m_PreviewPlacementPickPending)
	{
		ImGui::SameLine();

		if (ImGui::Button("Cancel Pick"))
		{
			m_PreviewPlacementPickPending = false;
			m_Status = "World pick cancelled; previous placement preserved.";
		}

		ImGui::TextWrapped(
			"Click a world surface; Esc / right-click cancels. The picked position is used by the next Play All or Append.");
	}

	if (m_ScenePreviewWorldRoot)
	{
		const auto& root = *m_ScenePreviewWorldRoot;
		float3_t position{root._41, root._42, root._43};
		float yaw = XMConvertToDegrees(std::atan2(root._31, root._33));
		bool changed = ImGui::InputFloat3("World Position (m)", &position.x, "%.3f");
		changed = ImGui::InputFloat("World Yaw (deg)", &yaw, 0.f, 0.f, "%.2f") || changed;

		if (changed)
		{
			Set_WorldPreviewPlacement(position, yaw);
		}

		if (m_ScenePreviewWorldLevel != CGameInstance::Get().Get_CurrentLevelID())
		{
			ImGui::TextDisabled("Pick a new position after changing Level.");
		}
	}

	ImGui::PopID();
}

// 직접 호출 · CEffect_Tool_V2::Update_AuthoringPlacementInput(Effect_Tool_V2.cpp)
// true 값을 m_PreviewPlacementSuppressMouse에 기록한다. Set_WorldPreviewPlacement에 yaw를 인자로 전달한다.
bool CEffectAuthoringSequencer::Update_PreviewPlacementInput(const bool active)
{
	const bool leftDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
	const bool rightDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;

	if (!leftDown && !rightDown)
	{
		m_PreviewPlacementSuppressMouse = false;
	}

	if (!m_PreviewPlacementPickPending)
	{
		return m_PreviewPlacementSuppressMouse;
	}

	const HWND foreground = GetForegroundWindow();
	DWORD foregroundProcess = 0u;

	if (foreground)
	{
		GetWindowThreadProcessId(foreground, &foregroundProcess);
	}

	if (!active || m_PreviewPlacementPickLevel != CGameInstance::Get().Get_CurrentLevelID() ||
		foregroundProcess != GetCurrentProcessId() || rightDown || (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0)
	{
		m_PreviewPlacementPickPending = false;
		m_PreviewPlacementSuppressMouse = leftDown || rightDown;
		m_Status = "World pick cancelled; previous placement preserved.";
		return true;
	}

	const bool pressed = leftDown && !m_PreviewPlacementLeftDown;

	m_PreviewPlacementLeftDown = leftDown;

	// 판단 1. 지정한 레벨의 실제 입력 창에서 새로 눌렀고 ImGui가 마우스를 점유하지 않았을 때만 피킹한다. 편집 패널을 누른 좌표로 배치를 변경하지 않는다.
	if (!pressed || foreground != g_hWnd || ImGui::GetIO().WantCaptureMouse || ImGui::GetIO().WantTextInput ||
		CUIInputRouter::Get().Is_MouseClaimedThisFrame() || CUIInputRouter::Get().Was_MouseClaimedLastFrame())
	{
		return true;
	}

	CUIInputRouter::Get().Claim_Mouse_This_Frame();
	m_PreviewPlacementSuppressMouse = true;
	float4_t picked{};

	if (!CGameInstance::Get().Picking(picked))
	{
		m_Status = "No visible surface at this pixel. Click a surface again, or Esc to cancel.";
		return true;
	}

	const float yaw = m_ScenePreviewWorldRoot
						  ? XMConvertToDegrees(std::atan2(m_ScenePreviewWorldRoot->_31, m_ScenePreviewWorldRoot->_33))
						  : 0.f;

	Set_WorldPreviewPlacement({picked.x, picked.y, picked.z}, yaw);

	return true;
}

// 직접 호출 · CEffect_Tool::Prepare_RecoveryPreviewTarget(Effect_Tool_CatalogPreview.cpp)
bool CEffectAuthoringSequencer::Select_CharacterSkill(
	const string& asset, const uint32_t skillId, const optional<uint32_t> stageIndex)
{
	// 판단 1. m_Panel의 멤버 Is_PreviewActive에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Panel || asset.empty() || !skillId)
	{
		m_Status = "The recovery Effect has no admitted character/skill target.";
		return false;
	}

	if ((!m_Panel->Is_PreviewActive() || CAnimationTargetService::Resolve_AssetName() != asset) &&
		!m_Panel->Select_TargetAsset(asset))
	{
		m_Status = m_Panel->Get_Status();
		return false;
	}

	if (m_AssetName != asset || m_InventoryGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
		m_Sequences.empty())
	{
		if (!Reload_ModelSequences(!Has_EffectTimelineEdits()))
		{
			return false;
		}
	}

	if (stageIndex)
	{
		const auto* skill = CPlayerSkillCatalog::Find_ById(skillId);

		if (!skill || skill->eSkillKind != LostArk::Shared::PLAYER_SKILL_KIND::COMBO ||
			*stageIndex >= skill->iComboStageCount)
		{
			m_Status = "The requested recovery Effect combo stage is not present in the Product skill binding.";
			return false;
		}
	}

	const auto id = "skill." + std::to_string(skillId);

	// Recovery/Open의 Product 선택은 저작 편집이 아니다. UI의 직접 선택만 dirty를 만든다.
	const bool previousDirty = m_Dirty;
	const bool selected = Select_ModelSequence(stageIndex ? id + ".stage." + std::to_string(*stageIndex) : id);

	m_Dirty = previousDirty;

	return selected;
}

// 직접 호출 · CCharacterActionWorkbench::Open_Composition(CharacterActionWorkbench.cpp)
bool CEffectAuthoringSequencer::Stage_CharacterAction(
	const string& asset,
	const ANIMATION_SKILL_BINDING& binding,
	const ANIMATION_EFFECT_CUE_DOCUMENT& cues,
	const vector<CHARACTER_ACTION_COMBAT_ROW>& combat,
	const optional<uint32_t> stageIndex,
	const string& soundOwner,
	const ANIMATION_EFFECT_CUE_DOCUMENT* externalOwnerCues)
{
	if (!Ensure_RecoveryCameraSaved(m_Status))
	{
		return false;
	}

	const auto model = CAnimationTargetService::Resolve_Model();
	const auto generation = CAnimationTargetService::Resolve_TargetGeneration();

	// 판단 1. stageIndex가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
	if (!model || !m_Panel || !m_Panel->Is_PreviewActive() || asset != CAnimationTargetService::Resolve_AssetName() ||
		(stageIndex && *stageIndex >= binding.Stages.size()))
	{
		m_Status = "Character action needs its exact admitted preview model and stage.";
		return false;
	}

	vector<ANIMATION_EFFECT_CUE> allCues = cues.Cues;

	if (externalOwnerCues)
	{
		allCues.insert(allCues.end(), externalOwnerCues->Cues.begin(), externalOwnerCues->Cues.end());
	}

	vector<CLIP> animations;
	vector<EFFECT_ROW> effects;
	vector<SOUND_ROW> sounds;
	vector<COLLIDER_ROW> colliders;
	vector<CAMERA_ROW> cameras;
	CSoundCueCatalog::EVENT_VARIANTS variants;
	string soundStatus;
	CSoundCueCatalog::Load_ClassSnapshot(soundOwner.empty() ? asset : soundOwner, variants, soundStatus);
	uint32_t clock = 0u;

	for (size_t stage = 0u; stage < binding.Stages.size(); ++stage)
	{
		if (stageIndex && *stageIndex != stage)
		{
			continue;
		}

		const auto stageStart = clock;

		for (const auto& source : binding.Stages[stage].Clips)
		{
			uint32_t index = 0u;
			float native = 0.f, tps = 0.f;

			if (!CAnimation_Playback::Read_ClipMetadata(model, source.strClipName, index, native, tps))
			{
				m_Status = "Missing or ambiguous Character clip: " + source.strClipName;
				return false;
			}

			float sourceDuration = 0.f, wallDuration = 0.f;
			const ACTION_PRESENTATION_CLIP_TIMING
				timing{native / tps, source.iPlayMs, source.fPlayRate, false, source.iSourceStartMs * .001f};

			// 판단 2. std::ceil도 wallDuration를 사용하므로 먼저 Resolve_ClipDuration의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!CActionPresentationTimeline::Resolve_ClipDuration(timing, sourceDuration, wallDuration))
			{
				m_Status = "Invalid Character source window: " + source.strClipName;
				return false;
			}

			CLIP clip;
			clip.id = source.strClipOccurrenceId.empty() ? CEffectEditingSession::New_Id("character.preview.")
														 : source.strClipOccurrenceId;
			clip.memberId = "stage." + std::to_string(stage);
			clip.clipName = clip.label = source.strClipName;
			clip.sourceStartMs = source.iSourceStartMs;
			clip.sourcePlayMs = source.iPlayMs;
			clip.playRate = source.fPlayRate;
			clip.startMs = clock;
			clip.durationMs = (std::max)(1u, static_cast<uint32_t>(std::ceil(wallDuration * 1000.f)));

			if (clip.durationMs > MAX_SEQUENCE_MS || clock > MAX_SEQUENCE_MS - clip.durationMs)
			{
				m_Status = "Character action exceeds the preview timeline limit.";
				return false;
			}

			const auto sourceEnd = source.iSourceStartMs + static_cast<uint32_t>(std::ceil(sourceDuration * 1000.f));

			const CLIP_SOURCE_TIME sourceTime{source.iSourceStartMs, sourceEnd, source.fPlayRate};

			for (size_t cueIndex = 0u; cueIndex < allCues.size(); ++cueIndex)
			{
				const auto& cue = allCues[cueIndex];

				// 판단 3. 이번 순회가 찾는 이름은 source다. cue.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (cue.strClipName != source.strClipName)
				{
					continue;
				}

				if (cue.strEffectAssetId.ends_with(".restore"))
				{
					EFFECT_RECOVERY_CAMERA_DOCUMENT recovery;

					if (!CEffectRecoveryCamera::Load(cue.strEffectAssetId, recovery, m_Status))
					{
						return false;
					}

					if (recovery.exists && !recovery.rows.empty())
					{
						if (recovery.asset != asset || recovery.sequence != "skill." + std::to_string(binding.iSkillId))
						{
							m_Status = "Character camera does not match the admitted skill owner.";
							return false;
						}

						for (const auto& camera : recovery.rows)
						{
							const auto cameraStart = cue.iStartMs + camera.startMs;
							const auto begin = (std::max)(source.iSourceStartMs, cameraStart);
							const auto end = (std::min)(sourceEnd, cameraStart + camera.cue.iDurationMs);

							if (end <= begin)
							{
								continue;
							}

							CAMERA_ROW staged = camera;
							staged.sourceEffectId = cue.strEffectAssetId;
							staged.sourceCameraId = camera.id;
							staged.sourceClockAtStartMs = begin - cue.iStartMs;
							staged.sourcePlayRate = source.fPlayRate;
							staged.id = CEffectEditingSession::New_Id("character.camera.preview.");
							staged.startMs = clock + sourceTime.Local_Milliseconds(begin);
							staged.cue.iDurationMs =
								(std::max)(1u, static_cast<uint32_t>((end - begin) / source.fPlayRate));
							staged.cue.Keyframes.clear();
							staged.upVectors.clear();
							set<uint32_t> sampleTimes{begin, end};

							for (const auto& key : camera.cue.Keyframes)
							{
								const auto time = cameraStart + key.iTimeMs;

								if (time > begin && time < end)
								{
									sampleTimes.insert(time);
								}
							}

							float4x4_t identity;

							XMStoreFloat4x4(&identity, XMMatrixIdentity());

							auto localCamera = camera;
							localCamera.modelRelative = false;
							// 라이브 행은 종료 경계 직전에 멈추더라도 마지막 저장 키는
							// 편집할 수 있다. 이 값을 샘플하는 임시 사본의 구간만 늘린다.
							++localCamera.cue.iDurationMs;

							// 판단 4. sampleTimes에서 key에 대응하는 항목을 찾기 위해 time를 하나씩 대조한다.
							for (const auto time : sampleTimes)
							{
								VALTAN_CINEMATIC_CAMERA_POSE pose;
								float3_t up;

								if (!CEffectRecoveryCamera::Sample(
										localCamera,
										time - cue.iStartMs,
										identity,
										1.f,
										pose,
										up,
										m_Status))
								{
									return false;
								}

								auto key = camera.cue.Keyframes.front();
								key.iTimeMs = time == end ? staged.cue.iDurationMs
														  : static_cast<uint32_t>((time - begin) / source.fPlayRate);
								key.strSceneId = staged.id + ".key." + std::to_string(key.iTimeMs);
								key.vEye = pose.vEye;
								key.vLookAt = pose.vLookAt;
								key.fFovYDegrees = pose.fFovYDegrees;

								const auto exact = std::ranges::find(
									camera.cue.Keyframes,
									time - cameraStart,
									&VALTAN_CINEMATIC_CAMERA_KEYFRAME::iTimeMs);

								key.cutBefore = exact != camera.cue.Keyframes.end() && exact->cutBefore;

								if (!staged.cue.Keyframes.empty() && staged.cue.Keyframes.back().iTimeMs == key.iTimeMs)
								{
									staged.cue.Keyframes.back() = key;
									staged.upVectors.back() = up;
								}
								else
								{
									staged.cue.Keyframes.push_back(key);
									staged.upVectors.push_back(up);
								}
							}

							cameras.push_back(std::move(staged));
						}
					}
				}

				if (!sourceTime.Contains(cue.iStartMs))
				{
					continue;
				}

				EFFECT_ROW row;
				row.id = CEffectEditingSession::New_Id("character.effect.preview.");
				row.key = {EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, cue.strEffectAssetId};
				row.startMs = clock + sourceTime.Local_Milliseconds(cue.iStartMs);
				row.productExternalOwner = cueIndex >= cues.Cues.size();
				row.productNaturalDuration = cue.eStopPolicy == EFFECT_STOP_POLICY::NATURAL;
				row.productSnapshot = cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::SNAPSHOT;
				row.productActionFacing = cue.eOrientationPolicy == EFFECT_ORIENTATION_POLICY::ACTION_FACING;
				float4x4_t actionRoot;

				if (!CAnimationTargetService::Resolve_RootTransform(&actionRoot))
				{
					m_Status = "Character root is unavailable.";
					return false;
				}

				row.productFacingDegrees = XMConvertToDegrees(std::atan2(actionRoot._31, actionRoot._33));
				row.durationMs =
					cue.eStopPolicy == EFFECT_STOP_POLICY::CUE_END && cue.iEndMs > cue.iStartMs
						? (std::max)(1u, static_cast<uint32_t>((cue.iEndMs - cue.iStartMs) / source.fPlayRate))
						: 10000u;

				if (!row.productNaturalDuration)
				{
					row.productStopDuration = row.durationMs;
				}

				row.anchorSlotId = cue.strAnchorSlotId;
				row.offset = cue.LocalTransform.vPosition;
				row.rotation = cue.LocalTransform.vRotationDegrees;
				row.scale = cue.LocalTransform.vScale;

				if (!Validate_Anchor(row.anchorSlotId, true, false))
				{
					return false;
				}

				effects.push_back(std::move(row));
			}

			// 판단 5. sounds에 넣을 값은 cues.Sounds의 각 항목에서 가져온다.
			for (const auto& cue : cues.Sounds)
			{
				// 판단 5-1. 이번 순회가 찾는 이름은 source다. cue.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (cue.strClipName != source.strClipName || !sourceTime.Contains(cue.iStartMs))
				{
					continue;
				}

				const auto found = variants.find(cue.strEventName);

				// 판단 5-2. found->second에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
				if (found == variants.end() || found->second.empty())
				{
					continue;
				}

				SOUND_ROW row;
				row.id = CEffectEditingSession::New_Id("character.sound.preview.");
				row.label = cue.strEventName;
				row.assetId = found->second.front();
				row.startMs = clock + sourceTime.Local_Milliseconds(cue.iStartMs);

				const auto path = CRuntimeAssetRoot::Resolve(row.assetId);

				if (path.empty() || !CGameInstance::Get().Get_SoundDurationMs(path.wstring(), row.durationMs) ||
					!row.durationMs)
				{
					continue;
				}

				sounds.push_back(std::move(row));
			}

			clock += clip.durationMs;
			animations.push_back(std::move(clip));
		}

		for (const auto& source : combat)
		{
			if (source.iSkillId != binding.iSkillId || source.iStageIndex != stage)
			{
				continue;
			}

			COLLIDER_ROW row;
			row.id = source.strColliderId;
			row.label = source.strResultKind;
			row.startMs = stageStart + source.iProjectileStartMs + source.iTimeMs;
			row.durationMs =
				(std::max)(34u, source.iRepeatMs * (source.iRepeatCount > 0u ? source.iRepeatCount - 1u : 0u) + 34u);
			row.offset.z = static_cast<float>(source.fOffset);
			row.resource.strResourceId = source.strColliderId;
			row.resource.strDisplayName = source.strResultKind;
			row.resource.eKind = KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;
			row.resource.Collider.strColliderKind = "GEOMETRY";
			row.resource.Collider.strShape = source.iAreaType == 2u   ? "BOX"
											 : source.iAreaType == 3u ? "SECTOR"
																	  : "CIRCLE";
			row.resource.Collider.fRadiusM = source.fRange;
			row.resource.Collider.fHalfAngleDegrees = source.fAngleDegrees * .5;
			row.resource.Collider.HalfExtents = {
				(std::max)(.001, source.fWidth * .5),
				(std::max)(.001, source.fHeight * .5),
				(std::max)(.001, source.fRange * .5)};
			HIT_AREA_SHAPE shape;
			shape.iAreaType = static_cast<int32_t>(source.iAreaType);
			shape.iAreaRange = static_cast<int32_t>(std::round(source.fRange * 100.0));
			shape.iAreaAngle =
				static_cast<int32_t>(std::round(source.iAreaType == 2u ? source.fWidth * 100.0 : source.fAngleDegrees));
			shape.iAreaOffsetX = static_cast<int32_t>(std::round(source.fOffset * 100.0));
			shape.iAreaInner = static_cast<int32_t>(std::round(source.fInner * 100.0));
			shape.fBoxHalfHeightM = static_cast<float>(source.fHeight * .5);
			row.productShape = shape;
			row.offset = {};
			colliders.push_back(std::move(row));
		}
	}

	if (animations.empty() || !Validate_AnimationRows(animations) || !Validate_CameraRows(cameras) ||
		generation != CAnimationTargetService::Resolve_TargetGeneration())
	{
		return false;
	}

	Stop();
	m_AnimationRows = std::move(animations);
	m_Effects = std::move(effects);
	m_Sounds = std::move(sounds);
	m_Colliders = std::move(colliders);
	m_CameraRows = std::move(cameras);
	m_CustomAnimation = true;
	m_UseKouku = false;
	m_SelectedSequence.clear();
	m_AssetName = asset;
	m_InventoryGeneration = generation;
	m_ModelRoot = true;
	m_ClockMs = 0;
	m_Dirty = false;
	m_CharacterActionSkillId = binding.iSkillId;
	Reset_TimelineHistory();
	m_Status = "Character Product preview prepared. Save remains with animation, cue and combat document owners.";

	return true;
}

void CEffectAuthoringSequencer::Render_PreviewOverlays()
{
	if (m_AnimationResourcePreviewRows.empty() && m_CameraResourcePreviewRows.empty())
	{
		Render_Colliders();
	}
}

// 직접 호출 · CEffect_Tool::Prepare_RecoveryPreviewTarget(Effect_Tool_CatalogPreview.cpp)
// assetId, requiresSourceModel, reusePlayerAnchor를 Select_SceneEffectTarget에 넘긴다.
bool CEffectAuthoringSequencer::Select_KoukuEffect(
	const string& assetId,
	const bool requiresSourceModel,
	const bool reusePlayerAnchor,
	const EFFECT_DOCUMENT_DESC* sourceDocument,
	const optional<uint32_t> previewDurationMs,
	const uint32_t modelStartMs,
	const bool loopEffectToDuration)
{
	return Select_SceneEffectTarget(
		assetId,
		requiresSourceModel,
		reusePlayerAnchor,
		nullopt,
		previewDurationMs,
		sourceDocument,
		modelStartMs,
		loopEffectToDuration);
}

// 호출 위치 · CEffectAuthoringSequencer::Preview
// assetId, false, reusePlayerAnchor를 Select_SceneEffectTarget에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CEffectAuthoringSequencer::Select_WorldEffect(const string& assetId, const bool reusePlayerAnchor)
{
	if (assetId.starts_with("effect.maharaka.waterpang."))
	{
		return Select_MaharakaWorldEffect(assetId);
	}

	if (assetId.starts_with("effect.maharaka.watergun.watergun_att_") || assetId == "effect.maharaka.watergun.e.speed")
	{
		return Select_MaharakaWaterGunEffect(assetId);
	}

	// 판단 1. 전용 월드 이펙트나 정해진 이동·클릭 마커 계열인지 먼저 구분한다. 용도가 다른 자산이 월드 전용 미리보기와 그 수명 설정을 가져가지 않게 한다.
	if (!assetId.starts_with("effect.world.") && !assetId.starts_with("effect.maharaka."))
	{
		m_Status = "Select a saved World Effect before preparing its scene anchor.";
		return false;
	}

	const optional<uint32_t> duration = assetId == "effect.world.mouse_click"        ? optional<uint32_t>(1200u)
										: assetId == "effect.world.move_destination" ? optional<uint32_t>(7000u)
																					 : nullopt;

	return Select_SceneEffectTarget(
		assetId,
		false,
		reusePlayerAnchor,
		assetId == "effect.world.move_destination",
		duration);
}

bool CEffectAuthoringSequencer::Select_ValtanEffect(
	const string& assetId, const vector<VALTAN_CLIP_OCCURRENCE_VIEW>& clips)
{
	if (!assetId.starts_with("effect.valtan.") || clips.empty() || clips.size() > MAX_TRACK_ROWS || !m_Panel)
	{
		m_Status = "Valtan Effect has no exact saved source animation.";
		return false;
	}

	if ((!m_Panel->Is_PreviewActive() || CAnimationTargetService::Resolve_AssetName() != "Valtan") &&
		!m_Panel->Select_TargetAsset("Valtan"))
	{
		m_Status = m_Panel->Get_Status();
		return false;
	}

	const auto model = CAnimationTargetService::Resolve_Model();
	VALTAN_EFFECT_PREVIEW_TARGET target;
	target.assetId = assetId;
	target.modelGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	uint32_t startMs = 0u;

	// 판단 1. target.clips에 넣을 값은 clips의 각 항목에서 가져온다.
	for (const auto& source : clips)
	{
		uint32_t index = 0u;
		float native = 0.f, tickRate = 0.f;

		if (source.strClipOccurrenceId.empty() ||
			!CAnimation_Playback::Read_ClipMetadata(model, source.strClipName, index, native, tickRate))
		{
			m_Status = "Valtan source clip is unavailable: " + source.strClipName;
			return false;
		}

		const ACTION_PRESENTATION_CLIP_TIMING
			timing{native / tickRate, source.iPlayMs, source.fPlayRate, source.bLoop, source.iSourceStartMs * .001f};
		float sourceDuration = 0.f, wallDuration = 0.f;

		// 판단 1-1. std::ceil도 wallDuration를 사용하므로 먼저 Resolve_ClipDuration의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CActionPresentationTimeline::Resolve_ClipDuration(timing, sourceDuration, wallDuration))
		{
			m_Status = "Valtan source animation window is invalid.";
			return false;
		}

		const auto duration =
			source.iAuthoringWallMs ? source.iAuthoringWallMs : static_cast<uint32_t>(std::ceil(wallDuration * 1000.f));

		if (!duration || duration > MAX_SEQUENCE_MS || startMs > MAX_SEQUENCE_MS - duration)
		{
			m_Status = "Valtan source animation exceeds the preview duration limit.";
			return false;
		}

		CLIP clip;
		clip.id = source.strClipOccurrenceId;
		clip.label = source.strClipName;
		clip.clipName = source.strClipName;
		clip.startMs = startMs;
		clip.durationMs = duration;
		clip.sourceStartMs = source.iSourceStartMs;
		clip.sourcePlayMs = source.iPlayMs;
		clip.playRate = source.fPlayRate;
		clip.loop = source.bLoop;
		target.clips.push_back(std::move(clip));
		startMs += duration;
	}

	if (target.modelGeneration != CAnimationTargetService::Resolve_TargetGeneration())
	{
		m_Status = "Valtan model changed during source preparation.";
		return false;
	}

	Stop();
	// Play 전과 Stop 후를 포함해 모델은 시퀀서와 별도로 재생되지
	// 않는다. Sample_Model이 편집 커서 값으로만 자세를 정한다.
	model->Set_AnimPaused(true);
	m_ValtanEffectPreview = std::move(target);
	m_ClockMs = 0.0;
	m_Status = "Valtan source animation follows the Effect sequencer cursor.";

	return true;
}

bool CEffectAuthoringSequencer::Can_OpenEffectTimeline(const EFFECT_RESOURCE_KEY& key)
{
	if (key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT || !key.Is_Valid() ||
		key.strStableId.size() >= sizeof(m_SequenceId))
	{
		m_Status = "Invalid Effect timeline identity.";
		return false;
	}

	if (Has_RecoveryTimeline(key))
	{
		return true;
	}

	// 판단 1. 문서 commit보다 먼저 검사한다. 자동 Product 선택과 달리 실제 행/Box/Camera 편집은
	// 다른 Effect로 넘길 수 없으며, 거절 시 Detail과 timeline이 이전 owner에 함께 남는다.
	if (Has_EffectTimelineEdits())
	{
		m_Status = "Save or Revert the current timeline and Box Detail before opening another Effect.";
		return false;
	}

	return true;
}

// 저장 sequence가 있는 모든 V1 문서는 같은 loader로 검증한다. 파일이 없으면 호출자가
// 선택 문서의 metadata 행을 초기화한다. 어느 경우에도 Open에서 Effect/Camera를 재생하지 않는다.
bool CEffectAuthoringSequencer::Open_RecoveryTimeline(const EFFECT_RESOURCE_KEY& key, bool* savedSequenceFound)
{
	if (savedSequenceFound)
	{
		*savedSequenceFound = false;
	}

	if (!Can_OpenEffectTimeline(key))
	{
		return false;
	}

	if (Has_RecoveryTimeline(key) && (!Has_EffectTimelineSourceError() || Has_EffectTimelineEdits()))
	{
		if (savedSequenceFound)
		{
			*savedSequenceFound = m_SequenceExisted;
		}

		return true;
	}

	std::filesystem::path path;

	// 판단 1. CEffectSequenceDataParser::Read_File도 path를 사용하므로 먼저 Resolve_Path의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!CEffectSequenceDataParser::Resolve_Path(key.strStableId, path, m_Status))
	{
		return false;
	}

	string text;
	bool exists = false;
	const bool read = CEffectSequenceDataParser::Read_File(path, text, exists, m_Status);

	if (savedSequenceFound)
	{
		*savedSequenceFound = exists;
	}

	if (!read)
	{
		return false;
	}

	if (!exists)
	{
		m_Status.clear();
		return false;
	}

	DATA_JSON_VALUE document;
	string kind, asset;

	if (!CDataJson::Parse(text, document, m_Status))
	{
		return false;
	}

	const auto* model = document.Find("model");

	if (!model || !CEffectSequenceDataParser::Read_Text(*model, "kind", kind) ||
		!CEffectSequenceDataParser::Read_Text(*model, "assetName", asset))
	{
		m_Status = "Saved sequence model is invalid.";
		return false;
	}

	if (key.strStableId.ends_with(".restore"))
	{
		EFFECT_RECOVERY_CAMERA_DOCUMENT recovery;

		if (!CEffectRecoveryCamera::Load(key.strStableId, recovery, m_Status))
		{
			return false;
		}
	}

	if (kind == "MODEL_SEQUENCE" && !asset.empty())
	{
		// 판단 2. m_Panel의 멤버 Is_PreviewActive에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!m_Panel)
		{
			m_Status = "Model preview is unavailable.";
			return false;
		}

		if ((!m_Panel->Is_PreviewActive() || CAnimationTargetService::Resolve_AssetName() != asset) &&
			!m_Panel->Select_TargetAsset(asset))
		{
			m_Status = m_Panel->Get_Status();
			return false;
		}

		if (m_AssetName != asset || m_InventoryGeneration != CAnimationTargetService::Resolve_TargetGeneration() ||
			m_Sequences.empty())
		{
			if (!Reload_ModelSequences(true))
			{
				return false;
			}
		}
	}

	const string previousId = m_SequenceId;
	std::snprintf(m_SequenceId, sizeof(m_SequenceId), "%s", key.strStableId.c_str());

	if (!Load_Sequence())
	{
		std::snprintf(m_SequenceId, sizeof(m_SequenceId), "%s", previousId.c_str());
		return false;
	}

	m_EditorEffectId = key.strStableId;
	m_EditorTimelineSourceError.clear();
	m_RecoveryCameraDraft.reset();
	m_RecoveryCameraOpen = false;
	m_DragEffect.clear();

	if (const auto* sequence = Selected_Sequence())
	{
		m_CharacterActionSkillId = sequence->skillId;
	}

	if (key.strStableId.ends_with(".restore"))
	{
		for (auto& camera : m_CameraRows)
		{
			camera.sourceEffectId = key.strStableId;
			camera.sourceCameraId = camera.id;
			camera.sourceClockAtStartMs = camera.startMs;
			camera.sourcePlayRate = 1.f;
		}
	}

	m_Status = "Opened " + key.strStableId;

	return true;
}

// 저장 파일이 없는 문서도 자기 Effect 행을 가진다. 준비된 Product/Valtan clip만 복사하고
// 이전 owner의 Camera/Animation/selection/runtime은 한 번에 정리한다. 새로운 runtime은 Play가 만든다.
// 직접 호출 · CEffect_Tool::Refresh_OpenEffectTimeline(Effect_Tool_CatalogPreview.cpp)
bool CEffectAuthoringSequencer::Initialize_EffectTimeline(
	const EFFECT_RESOURCE_KEY& key, const uint32_t durationMs, const bool preparedTarget)
{
	if (!Can_OpenEffectTimeline(key))
	{
		return false;
	}

	if (Has_RecoveryTimeline(key) && Has_EffectTimelineEdits())
	{
		return true;
	}

	vector<CLIP> animations;
	vector<CAMERA_ROW> cameras;
	string asset, sequence;
	uint32_t skill = 0u;
	optional<CEffectCompositionModelPreview> sceneModel;
	float4x4_t world;

	XMStoreFloat4x4(&world, XMMatrixIdentity());

	if (preparedTarget)
	{
		if (m_ValtanEffectPreview && m_ValtanEffectPreview->assetId == key.strStableId)
		{
			animations = m_ValtanEffectPreview->clips;
			asset = "Valtan";
		}
		else if (m_PendingKoukuEffectPreview && m_PendingKoukuEffectPreview->assetId == key.strStableId)
		{
			world = m_PendingKoukuEffectPreview->playerRoot;
			sceneModel = std::move(m_PendingKoukuEffectPreview->model);
		}
		else if (m_WaterGunEffectId == key.strStableId)
		{
			animations = m_WaterGunClips;
			asset = m_AssetName;
		}
		else if (m_PendingWorldEffectPreview && m_PendingWorldEffectPreview->assetId == key.strStableId)
		{
			// 판단 1. 월드 actor의 typed preview는 명시 Play 때 재준비한다. 이전 직업 clip은 복사하지 않는다.
		}
		else if (const auto* selected = Selected_Sequence())
		{
			animations = selected->clips;
			asset = m_AssetName;
			sequence = selected->id;
			skill = selected->skillId;
		}

		vector<CLIP> recoveryAnimations;

		if (key.strStableId.ends_with(".restore") && !key.strStableId.starts_with("effect.valtan.") &&
			!key.strStableId.starts_with("effect.maharaka.") && !Read_RecoveryCameras(key, cameras, recoveryAnimations))
		{
			return false;
		}

		if (!recoveryAnimations.empty())
		{
			animations = std::move(recoveryAnimations);
		}
	}

	EFFECT_ROW effect;
	effect.id = "effect.occurrence.1";
	effect.key = key;
	effect.durationMs = (std::clamp)(durationMs, 1u, MAX_SEQUENCE_MS);
	effect.anchorSlotId = "root";

	if (preparedTarget && asset == "Valtan")
	{
		effect.productScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE;
	}

	EFFECT_DOCUMENT_DESC document;
	string error;

	if (m_pEffectTool && m_pEffectTool->Resolve_AuthoringOccurrenceDocument(key, document, error))
	{
		effect.draftDocument = !CEffectDocumentCodec::Validate_Drawable(document, error);
	}

	Stop();
	m_BoxDetailDraft.reset();
	m_SelectedCamera.clear();
	m_SelectedEffect.clear();
	m_SelectedRowId.clear();
	m_Effects.clear();
	m_Effects.push_back(std::move(effect));
	m_CameraRows = std::move(cameras);
	m_AnimationRows = std::move(animations);
	m_CustomAnimation = !m_AnimationRows.empty();
	m_Sounds.clear();
	m_Colliders.clear();
	m_ClockMs = 0.0;
	m_NextEffectOrdinal = 2u;

	if (m_AssetName != asset)
	{
		m_Sequences.clear();
	}

	m_AssetName = std::move(asset);
	m_SelectedSequence = std::move(sequence);
	m_CharacterActionSkillId = skill;
	m_RecoveryCameraDraft.reset();
	m_RecoveryCameraOpen = false;
	m_DragEffect.clear();
	m_InventoryGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	m_ModelRoot = !m_AssetName.empty();
	m_DefaultAnchorSlotId = "root";
	m_AnchorMember.clear();
	m_WorldRoot = world;
	m_UseKouku = sceneModel.has_value();
	m_SourceModelEffectId.clear();

	if (sceneModel)
	{
		m_Kouku = std::move(*sceneModel);
		m_ModelRoot = true;

		if (m_Kouku.Selected_Id().starts_with("effect.model."))
		{
			m_SourceModelEffectId = key.strStableId;
		}

		if (!m_Kouku.Actors().empty())
		{
			m_AnchorMember = m_Kouku.Actors().front().memberId;
		}
	}

	std::snprintf(m_SequenceId, sizeof(m_SequenceId), "%s", key.strStableId.c_str());
	m_EditorEffectId = key.strStableId;
	m_EditorTimelineSourceError.clear();
	m_SequenceBaseline.clear();
	m_SequenceExisted = false;
	m_PersistedSequenceId.clear();
	m_Dirty = false;
	m_Interaction = true;
	Reset_TimelineHistory();
	m_Status = "Opened " + key.strStableId;

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Can_OpenEffectTimeline
// key.eOwnerKind 값을 조건식에서 대조해 조건 충족 여부를 반환한다.
bool CEffectAuthoringSequencer::Has_RecoveryTimeline(const EFFECT_RESOURCE_KEY& key, const bool savedOnly) const
{
	return key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT && key.Is_Valid() &&
		   m_EditorEffectId == key.strStableId && string_view(m_SequenceId) == key.strStableId &&
		   (!savedOnly || (m_SequenceExisted && m_PersistedSequenceId == key.strStableId));
}

// Has_RecoveryTimeline(key) 검사를 통과하지 못한 경우 false를 반환한다. 0.0 값을 m_ClockMs에 대응시켜 기록한다.
bool CEffectAuthoringSequencer::Restart_RecoveryTimeline(const EFFECT_RESOURCE_KEY& key)
{
	if (!Has_RecoveryTimeline(key))
	{
		m_Status = "Open this recovery timeline before restarting it.";
		return false;
	}

	if (Has_EffectTimelineSourceError())
	{
		m_Status = m_EditorTimelineSourceError;
		return false;
	}

	// 판단 1. 적용하지 않은 박스 편집과 복구 카메라의 저장 상태를 먼저 확인한다. 준비가 끝나기 전에 재생을 처음으로 되돌려 편집 중 값을 잃지 않게 한다.
	if (Has_PendingBoxEdit())
	{
		m_Status = "Apply or Revert Box Detail before Play All.";
		return false;
	}

	if (!Ensure_RecoveryCameraSaved(m_Status))
	{
		return false;
	}

	Stop();
	m_ClockMs = 0.0;

	return Play(false);
}

void CEffectAuthoringSequencer::Set_EffectTimelineSourceError(const EFFECT_RESOURCE_KEY& key, const string& error)
{
	if (Has_RecoveryTimeline(key))
	{
		m_EditorTimelineSourceError = error;
	}
}

// 독립/전투 오브젝트 reference는 boss pose를 따라가지 않는 고정 world occurrence다.
// 직접 호출 · CEffect_Tool::Refresh_OpenEffectTimeline(Effect_Tool_CatalogPreview.cpp)
bool CEffectAuthoringSequencer::Set_WorldEffectTimelineOccurrence(
	const EFFECT_RESOURCE_KEY& key,
	const uint32_t startMs,
	const uint32_t naturalSourceDurationMs,
	const float4x4_t& world)
{
	if (!Has_RecoveryTimeline(key))
	{
		m_Status = "Open the matching world Effect timeline first.";
		return false;
	}

	if (Has_RecoveryTimeline(key, true) || Has_EffectTimelineEdits())
	{
		return true;
	}

	if (m_Effects.size() != 1u || m_Effects.front().key.strStableId != key.strStableId || !naturalSourceDurationMs ||
		naturalSourceDurationMs > MAX_SEQUENCE_MS || startMs > MAX_SEQUENCE_MS - naturalSourceDurationMs)
	{
		m_Status = "World Effect reference timing is invalid.";
		return false;
	}

	vector_t scale, rotation, translation;

	// 판단 1. 기존 TRS 저장 필드로 내려 저장 후에도 같은 회전/위치를 복원한다.
	if (!XMMatrixDecompose(&scale, &rotation, &translation, XMLoadFloat4x4(&world)))
	{
		m_Status = "World Effect reference transform is singular.";
		return false;
	}

	auto row = Authoring_EffectRow(m_Effects.front());
	row.startMs = startMs;
	row.durationMs = naturalSourceDurationMs;
	row.productNaturalDuration = true;
	row.productStopDuration.reset();
	row.worldAnchor = true;
	row.anchorSlotId = "root";
	XMStoreFloat3(&row.offset, translation);
	XMStoreFloat3(&row.scale, scale);
	float4x4_t basis;

	XMStoreFloat4x4(&basis, XMMatrixRotationQuaternion(XMQuaternionNormalize(rotation)));

	const float sine = (std::clamp)(-basis._32, -1.f, 1.f);
	row.rotation.x = XMConvertToDegrees(std::asin(sine));
	row.rotation.y = XMConvertToDegrees(
		std::abs(sine) < .999999f ? std::atan2(basis._31, basis._33) : std::atan2(-basis._13, basis._11));
	row.rotation.z = std::abs(sine) < .999999f ? XMConvertToDegrees(std::atan2(basis._12, basis._22)) : 0.f;
	row.productSourcePlayRate = 1.f;
	row.productSourceOffsetMs = 0u;
	row.productScalePolicy.reset();
	row.productSnapshot = false;
	row.productActionFacing = false;

	if (!Validate_EffectPlacement(row))
	{
		return false;
	}

	m_Effects.front() = std::move(row);

	return true;
}

// All Effects의 Play All은 열린 행의 timing/편집을 사용한다. Product sequence를 다시 선택하면
// custom Animation이 사라지므로 기존 재생 owner만 정리한 뒤 같은 sequence를 처음부터 시작한다.
// Valtan Open의 owner 후처리만 호출한다. 저장/수정된 행은 덮지 않으며,
// source clock과 scale을 기존 row 소비자에 전달한다. Product 파일은 변경하지 않는다.
// 직접 호출 · CEffect_Tool::Refresh_OpenEffectTimeline(Effect_Tool_CatalogPreview.cpp)
bool CEffectAuthoringSequencer::Set_ValtanEffectTimelineOccurrence(
	const EFFECT_RESOURCE_KEY& key,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue,
	const VALTAN_CLIP_OCCURRENCE_VIEW& clip,
	const uint32_t clipOffsetMs,
	const uint32_t stageOffsetMs,
	const uint32_t naturalSourceDurationMs)
{
	if (!Has_RecoveryTimeline(key))
	{
		m_Status = "Open the matching Valtan Effect timeline first.";
		return false;
	}

	if (Has_RecoveryTimeline(key, true) || Has_EffectTimelineEdits())
	{
		return true;
	}

	if ((!cue.bUsesStageClock && cue.iSourceStartMs < clip.iSourceStartMs) || cue.strEffectAssetId != key.strStableId ||
		m_Effects.size() != 1u || m_Effects.front().key.strStableId != key.strStableId ||
		(!cue.bUsesStageClock && cue.strClipOccurrenceId != clip.strClipOccurrenceId) || m_AssetName != "Valtan")
	{
		m_Status = "Valtan Effect occurrence owner is stale.";
		return false;
	}

	auto row = Authoring_EffectRow(m_Effects.front());
	row.productSourcePlayRate = cue.bUsesStageClock ? 1.f : clip.fPlayRate;

	// 판단 1. row.productSourcePlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(row.productSourcePlayRate) || row.productSourcePlayRate <= 0.f ||
		row.productSourcePlayRate > 1000.f)
	{
		m_Status = "Valtan Effect source rate is invalid.";
		return false;
	}

	row.productSourceOffsetMs =
		cue.bHasPlaybackOffset ? cue.iPlaybackOffsetMs
							   : (!cue.bUsesStageClock && !cue.strBindingId.starts_with("cue.valtan.composition.") &&
										  key.strStableId.starts_with("effect.valtan.action.") &&
										  key.strStableId.ends_with(".full.restore")
									  ? cue.iSourceStartMs
									  : 0u);

	const double start =
		cue.bUsesStageClock
			? double(stageOffsetMs) + cue.iStageOffsetMs
			: double(clipOffsetMs) + (double(cue.iSourceStartMs) - clip.iSourceStartMs) / row.productSourcePlayRate;

	row.productNaturalDuration = cue.eStopPolicy == EFFECT_STOP_POLICY::NATURAL;

	const double sourceDuration = row.productNaturalDuration
									  ? double(naturalSourceDurationMs) - row.productSourceOffsetMs
									  : (cue.bHasSourceEnd && cue.iSourceEndMs > cue.iSourceStartMs
											 ? double(cue.iSourceEndMs - cue.iSourceStartMs)
											 : 0.0);
	const double duration = std::ceil(sourceDuration / row.productSourcePlayRate);

	if (!std::isfinite(start) || start < 0.0 || start > MAX_SEQUENCE_MS || !std::isfinite(duration) || duration < 1.0 ||
		duration > MAX_SEQUENCE_MS || std::llround(start) + duration > MAX_SEQUENCE_MS ||
		row.productSourceOffsetMs > MAX_SEQUENCE_MS)
	{
		m_Status = "Valtan Effect source window is outside the timeline limit.";
		return false;
	}

	row.startMs = static_cast<uint32_t>(std::llround(start));
	row.durationMs = static_cast<uint32_t>(duration);
	row.productStopDuration = row.productNaturalDuration ? nullopt : optional<uint32_t>{row.durationMs};
	row.anchorSlotId = cue.strAnchorSlotId;
	row.offset = cue.LocalTransform.vPosition;
	row.rotation = cue.LocalTransform.vRotationDegrees;
	row.scale = cue.LocalTransform.vScale;
	row.productSnapshot = cue.eFollowPolicy == EFFECT_FOLLOW_POLICY::SNAPSHOT;
	row.productScalePolicy = cue.eScalePolicy;
	row.productWorldScale = cue.vWorldScale;

	if (!Validate_EffectPlacement(row))
	{
		return false;
	}

	m_Effects.front() = std::move(row);

	return true;
}

// Play All과 Solo 모두 새 행을 샘플링하기 전까지 이전 대상의 모델을 살려 둔다.
bool CEffectAuthoringSequencer::Stage_PreviewTarget(const EFFECT_RESOURCE_KEY& key, PREVIEW_TRANSITION& transition)
{
	transition.replacedTarget = m_PendingKoukuEffectPreview.has_value() ||
								(m_KoukuEffectPreview && m_KoukuEffectPreview->assetId != key.strStableId);

	if (m_PendingKoukuEffectPreview && m_PendingKoukuEffectPreview->assetId != key.strStableId)
	{
		m_Status = "The staged scene player anchor belongs to another Effect.";
		return false;
	}

	if (transition.replacedTarget)
	{
		transition.previousTarget = std::move(m_KoukuEffectPreview);
		m_KoukuEffectPreview = std::move(m_PendingKoukuEffectPreview);
		m_PendingKoukuEffectPreview.reset();
	}

	return true;
}

// Solo는 루트와 행을 준비한 뒤에만 시계를 바꾼다. 그 전의 실패는 재생 중인 클립에 손대지 않는다.
void CEffectAuthoringSequencer::Save_PreviewPlayback(PREVIEW_TRANSITION& transition)
{
	transition.wasActive = m_Active;
	transition.previousClock = m_ClockMs;
	transition.previousAnimations = std::move(m_TransientAnimationRows);
}

void CEffectAuthoringSequencer::Restore_PreviewTarget(PREVIEW_TRANSITION& transition)
{
	if (!transition.replacedTarget)
	{
		return;
	}

	if (m_KoukuEffectPreview && m_KoukuEffectPreview->model)
	{
		m_KoukuEffectPreview->model->Stop();
	}

	m_KoukuEffectPreview = std::move(transition.previousTarget);
}

bool CEffectAuthoringSequencer::Resume_PreviewModel()
{
	float4x4_t root;

	return Begin_Model() && Resolve_Root(root) && Sample_Camera(ClockMs(), root);
}

// 복구 과정의 상태 메시지보다 처음 미리보기를 중단한 원인을 우선 표시한다.
void CEffectAuthoringSequencer::Restore_PreviewPlayback(PREVIEW_TRANSITION& transition)
{
	const string failure = m_Status;

	Restore_PreviewTarget(transition);
	m_ClockMs = transition.previousClock;
	m_TransientAnimationRows = std::move(transition.previousAnimations);

	if (!transition.wasActive || !Resume_PreviewModel())
	{
		Stop();
	}

	m_Status = failure;
}

void CEffectAuthoringSequencer::Release_StagedPreview(
	EFFECT_ROW& staged, PREVIEW_TRANSITION& transition, const bool startedKoukuModel)
{
	const string failure = m_Status;

	Release_Row(staged);
	Restore_PreviewTarget(transition);

	if (m_Active)
	{
		// 판단 1. 새 미리보기를 준비하다 실패했으면 이전에 사용한 모델을 다시 가동한다. 그 모델을 복구할 수 없을 때는 해당 상태를 별도로 처리한다.
		if (!Resume_PreviewModel())
		{
			Stop();
		}
	}
	else if (startedKoukuModel || transition.replacedTarget)
	{
		Stop();
	}

	m_Status = failure;
}

void CEffectAuthoringSequencer::Commit_PreviewRow(EFFECT_ROW& staged, PREVIEW_TRANSITION& transition)
{
	// 판단 1. 새 행의 첫 표본이 준비된 뒤에만 이전 행과 모델을 해제한다.
	for (auto& row : m_Effects)
	{
		Release_Row(row);
	}

	if (m_Transient)
	{
		Release_Row(*m_Transient);
	}

	if (transition.previousTarget && transition.previousTarget->model)
	{
		transition.previousTarget->model->Stop();
	}

	if (m_KoukuEffectPreview)
	{
		m_Kouku.Stop();

		if (!m_KoukuEffectPreview->model)
		{
			Release_EffectPreviewModelClock();
		}
	}

	m_Transient = std::move(staged);
}

// 직접 호출 · CEffectAuthoringSequencer::Render_CompositionResources(EffectAuthoringSequencer_Resources.cpp)
bool CEffectAuthoringSequencer::Preview(const EFFECT_RESOURCE_KEY& key, const uint32_t durationMs)
{
	if (!m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
	{
		Stop();
	}

	if (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
		key.strStableId.starts_with("effect.maharaka.waterpang."))
	{
		return Preview_MaharakaWorldEffect(key);
	}

	if (key.strStableId != m_RecoveryCameraSession.EffectId() && !Ensure_RecoveryCameraSaved(m_Status))
	{
		return false;
	}

	if (m_ValtanEffectPreview && m_ValtanEffectPreview->assetId != key.strStableId)
	{
		auto pending = std::move(m_PendingKoukuEffectPreview);

		Stop();
		m_PendingKoukuEffectPreview = std::move(pending);
	}

	// V2 독립 미리보기에는 반환하거나 교체해야 할 원본 캐릭터의 시계가 없다.
	if (key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
		(m_ScenePreviewWorldRoot ||
		 (m_KoukuEffectPreview && m_KoukuEffectPreview->placementRevision != m_PreviewPlacementRevision)) &&
		!Select_SceneEffectTarget(key.strStableId, false, false, nullopt))
	{
		return false;
	}

	// Resources 트리에서는 활성 도구 문서 없이도 이 항목에 진입할 수 있다.
	if (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT && key.strStableId.starts_with("effect.world.") &&
		(!m_PendingKoukuEffectPreview || m_PendingKoukuEffectPreview->assetId != key.strStableId) &&
		!Select_WorldEffect(key.strStableId))
	{
		return false;
	}

	vector<CAMERA_ROW> cameras;
	vector<CLIP> animations;

	if (!Read_RecoveryCameras(key, cameras, animations))
	{
		return false;
	}

	if (m_ValtanEffectPreview && m_ValtanEffectPreview->assetId != key.strStableId)
	{
		m_Status = "The selected Valtan animation belongs to another Effect.";
		return false;
	}

	if (m_ValtanEffectPreview)
	{
		animations = m_ValtanEffectPreview->clips;
	}

	if (m_WaterGunEffectId == key.strStableId)
	{
		animations = m_WaterGunClips;
	}

	const bool cameraOnlyV4 = m_Status.starts_with("Recovery camera preview uses");
	PREVIEW_TRANSITION transition;

	if (!Stage_PreviewTarget(key, transition))
	{
		return false;
	}

	Save_PreviewPlayback(transition);

	if (m_KoukuEffectPreview || m_ValtanEffectPreview)
	{
		m_ClockMs = 0.0;
	}

	for (auto& row : cameras)
	{
		if (ClockMs() > MAX_SEQUENCE_MS - row.startMs - row.cue.iDurationMs)
		{
			m_Status = "Recovery camera rows exceed the sequence duration at this cursor.";
			Restore_PreviewPlayback(transition);
			return false;
		}

		row.startMs += ClockMs();
	}

	for (auto& row : animations)
	{
		if (ClockMs() > MAX_SEQUENCE_MS - row.startMs - row.durationMs)
		{
			m_Status = "Recovery animation exceeds the sequence duration at this cursor.";
			Restore_PreviewPlayback(transition);
			return false;
		}

		row.startMs += ClockMs();
	}

	EFFECT_ROW staged;
	staged.id = "effect.preview";
	staged.key = key;
	staged.startMs = ClockMs();
	staged.durationMs = durationMs;
	staged.previewLoop = m_KoukuEffectPreview ? m_KoukuEffectPreview->loopPolicy.value_or(m_Loop) : m_Loop;
	staged.anchorSlotId = m_KoukuEffectPreview || m_ValtanEffectPreview ? "root" : m_DefaultAnchorSlotId;
	m_TransientAnimationRows = std::move(animations);

	if (!Begin_Model())
	{
		Restore_PreviewPlayback(transition);
		return false;
	}

	float4x4_t root;

	// 판단 1. Stage_Row도 root를 사용하므로 먼저 Resolve_Root의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Resolve_Root(root))
	{
		Restore_PreviewPlayback(transition);
		return false;
	}

	if (!Sample_Camera(ClockMs(), root, &cameras) || !Stage_Row(staged, root))
	{
		Release_Row(staged);
		Restore_PreviewPlayback(transition);
		return false;
	}

	if (m_KoukuEffectPreview && m_KoukuEffectPreview->loopPolicy.has_value() && staged.v1)
	{
		// 지속 표식은 원본 방출 구간을 반복하고 제한된 재생 시간이
		// 끝나면 남은 표현이 사라진다. 원본 시뮬레이션은 유지한다.
		const double actualDuration =
			m_KoukuEffectPreview->previewDurationMs
				? static_cast<double>(*m_KoukuEffectPreview->previewDurationMs)
				: std::ceil(static_cast<double>(staged.v1->Get_PreviewDurationSeconds()) * 1000.0);

		// 판단 2. actualDuration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(actualDuration) || actualDuration < 1.0 || actualDuration > MAX_SEQUENCE_MS)
		{
			m_Status = "The World Effect has no valid playback duration.";
			Release_Row(staged);
			Restore_PreviewPlayback(transition);
			return false;
		}

		staged.durationMs = static_cast<uint32_t>(actualDuration);
	}

	if (!Sample_Row(staged, root))
	{
		Release_Row(staged);
		Restore_PreviewPlayback(transition);
		return false;
	}

	Commit_PreviewRow(staged, transition);
	m_TransientCameraRows = std::move(cameras);
	Stop_Sounds();
	m_SelectedCamera.clear();
	m_Active = true;
	m_Paused = false;
	m_SkipNextPlaybackDelta = true;
	m_Interaction = true;

	if (!Sample_Camera(ClockMs(), root))
	{
		Stop();
		return false;
	}

	m_Status = m_KoukuEffectPreview ? "Playing all Elements at the selected anchor: " + key.strStableId
									: "Previewing " + key.strStableId + ". Append adds it to the saved sequence.";
	Select_EffectPreviewBox();

	if (cameraOnlyV4)
	{
		m_Status += " Load sequence restores its additional Sound and Collider tracks.";
	}

	return true;
}

// 직접 호출 · CEffect_Tool::Try_PreviewElementsTimeline(Effect_Tool_CatalogPreview.cpp)
// key, label, durationMs를 Preview_Elements에 넘긴다.
bool CEffectAuthoringSequencer::Preview_Element(
	const EFFECT_RESOURCE_KEY& key,
	const string& elementId,
	const string& label,
	const uint32_t durationMs,
	const uint32_t focusMs)
{
	return Preview_Elements(key, {elementId}, label, durationMs, focusMs, m_Loop);
}

// 호출 위치 · CEffectAuthoringSequencer::Preview_Element
bool CEffectAuthoringSequencer::Preview_Elements(
	const EFFECT_RESOURCE_KEY& key,
	const vector<string>& elementIds,
	const string& label,
	const uint32_t durationMs,
	const uint32_t focusMs,
	const bool loop)
{
	if (!m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
	{
		Stop();
	}

	Preserve_ClockDuringAuthoring();

	if (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
		key.strStableId.starts_with("effect.maharaka.waterpang."))
	{
		return Preview_MaharakaWorldEffect(key, elementIds, focusMs, loop);
	}

	if (m_ValtanEffectPreview && m_ValtanEffectPreview->assetId != key.strStableId)
	{
		auto pending = std::move(m_PendingKoukuEffectPreview);

		Stop();
		m_PendingKoukuEffectPreview = std::move(pending);
	}

	// 판단 1. elementIds에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT || elementIds.empty() ||
		std::ranges::any_of(elementIds, &string::empty) || !durationMs || durationMs > MAX_SEQUENCE_MS ||
		focusMs >= durationMs)
	{
		m_Status = "Select a document element and a focus time inside its preview duration.";
		return false;
	}

	PREVIEW_TRANSITION transition;

	if (!Stage_PreviewTarget(key, transition))
	{
		return false;
	}

	EFFECT_ROW staged;
	staged.id = "effect.preview.element";
	staged.key = key;
	staged.previewElementIds = elementIds;
	staged.previewElementLabel = label;
	staged.previewStartMs = focusMs;
	staged.previewLoop = m_KoukuEffectPreview ? m_KoukuEffectPreview->loopPolicy.value_or(loop) : loop;
	staged.startMs = 0u;
	staged.durationMs =
		m_KoukuEffectPreview ? m_KoukuEffectPreview->previewDurationMs.value_or(durationMs) : durationMs;
	staged.anchorSlotId = m_KoukuEffectPreview || m_ValtanEffectPreview ? "root" : m_DefaultAnchorSlotId;
	float4x4_t root;

	// 쿠크 Solo 첫 재생은 루트를 찾기 전에 대상 타입에 맞는 모델이
	// 필요하다. 기존 캐릭터 대상과 진행 중인 쿠크 미리보기의 순서는 유지한다.
	const bool startedKoukuModel =
		Uses_KoukuSourceModel() &&
		(m_KoukuEffectPreview ? !m_KoukuEffectPreview->model->Is_Active() : !m_Kouku.Is_Active());

	if (startedKoukuModel && !Begin_Model())
	{
		Release_StagedPreview(staged, transition, startedKoukuModel);
		return false;
	}

	// 판단 2. 리소스 준비 중에는 이전 미리보기의 소유권과 재생 시각을 유지한다.
	if (!Resolve_Root(root) || !Stage_Row(staged, root))
	{
		Release_StagedPreview(staged, transition, startedKoukuModel);
		return false;
	}

	if (focusMs >= staged.durationMs)
	{
		m_Status = "The selected focus time exceeds the staged element duration.";
		Release_StagedPreview(staged, transition, startedKoukuModel);
		return false;
	}

	const bool previousPaused = m_Paused, previousSkipDelta = m_SkipNextPlaybackDelta;
	const bool previousInteraction = m_Interaction;
	const vector<CAMERA_ROW> cameras;

	Save_PreviewPlayback(transition);
	m_TransientAnimationRows = m_WaterGunEffectId == key.strStableId ? m_WaterGunClips
							   : m_ValtanEffectPreview               ? m_ValtanEffectPreview->clips
																	 : vector<CLIP>{};
	m_ClockMs = focusMs;

	// 판단 3. 행은 원본 시작 지연을 포함한 문서의 시간 원점을 보존한다. 복구 카메라 행은
	// 문서 전체 Preview에 속하므로 개별 요소 Solo에서는 사용하지 않는다.
	if (!Begin_Model() || !Resolve_Root(root) || !Sample_Camera(focusMs, root, &cameras) || !Sample_Row(staged, root))
	{
		const auto failure = m_Status;

		Release_Row(staged);
		m_ClockMs = transition.previousClock;
		Restore_PreviewTarget(transition);
		m_TransientAnimationRows = std::move(transition.previousAnimations);

		if (!transition.wasActive)
		{
			Stop();
		}
		else if (!Resume_PreviewModel())
		{
			const auto restoreFailure = m_Status;

			Stop();
			m_Status = failure + " Previous preview could not be restored: " + restoreFailure;
			return false;
		}

		m_Paused = previousPaused;
		m_SkipNextPlaybackDelta = previousSkipDelta;
		m_Interaction = previousInteraction;
		m_Status = failure;
		return false;
	}

	Commit_PreviewRow(staged, transition);
	m_TransientCameraRows.clear();
	Stop_Sounds();
	m_Active = true;
	m_Paused = false;
	m_SkipNextPlaybackDelta = true;
	m_Interaction = true;
	Select_EffectPreviewBox();
	m_Status = (loop ? "Looping selected elements: " : "Playing element: ") +
			   (label.empty() ? elementIds.front() : label) + " from " + std::to_string(focusMs) +
			   " ms of the original document. Stop returns to the saved sequence.";

	return true;
}

// 직접 호출 · CEffectAuthoringSequencer::Render_CompositionResources(EffectAuthoringSequencer_Resources.cpp)
// row를 m_Effects의 끝에 추가한다. key.strStableId 값을 m_SourceModelEffectId에 대응시켜 기록한다.
bool CEffectAuthoringSequencer::Append(const EFFECT_RESOURCE_KEY& key, const uint32_t durationMs, const bool screenPost)
{
	if (!m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
	{
		Stop();
	}

	optional<CEffectCompositionModelPreview> appendedModel;

	if (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT && key.strStableId.starts_with("effect.kouku."))
	{
		if (!key.Is_Valid())
		{
			m_Status = "Select an Effect with a stable ID.";
			return false;
		}

		EFFECT_DOCUMENT_DESC document;
		const auto path = CEffectCatalog::Get_DirectAuthoredPath(key.strStableId);

		if (!CEffectDocumentCodec::Load(path, document, m_Status))
		{
			return false;
		}

		if (document.SourceModelPreview)
		{
			appendedModel.emplace();
			appendedModel->Set_Player(m_Player);

			if (!appendedModel->Select_SourceEffect(document))
			{
				m_Status = appendedModel->Status();
				return false;
			}

			if (m_UseKouku && !m_Effects.empty() && !m_Kouku.Actors().empty() &&
				m_Kouku.Actors().front().actorProfileId != appendedModel->Actors().front().actorProfileId)
			{
				m_Status = "This group needs a different model. Use a separate benchmark sequence for that actor.";
				return false;
			}
		}
	}

	const bool scenePreview = m_KoukuEffectPreview.has_value();
	const bool selectedPreview = Is_ElementPreview();
	const auto appendClock = scenePreview || selectedPreview ? 0u : ClockMs();

	if (m_Effects.size() + (m_Transient ? 1u : 0u) >= MAX_TRACK_ROWS)
	{
		m_Status = "A sequence supports at most 256 Effect occurrences.";
		return false;
	}

	while ((Find_TimelineRow(m_Effects, "effect.occurrence." + std::to_string(m_NextEffectOrdinal)) != m_Effects.end()))
	{
		++m_NextEffectOrdinal;
	}

	EFFECT_ROW row;
	row.id = "effect.occurrence." + std::to_string(m_NextEffectOrdinal);
	row.key = key;
	row.startMs = appendClock;
	row.durationMs = durationMs ? durationMs : 1u;
	row.screenPost = screenPost;
	row.anchorSlotId = m_DefaultAnchorSlotId;

	if (m_ScenePreviewWorldRoot)
	{
		float4x4_t world;

		// 판단 1. std::atan2도 world를 사용하므로 먼저 Resolve_ScenePreviewPlacement의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Resolve_ScenePreviewPlacement(world))
		{
			return false;
		}

		row.worldAnchor = true;
		row.anchorSlotId = "root";
		row.offset = {world._41, world._42, world._43};
		row.rotation.y = XMConvertToDegrees(std::atan2(world._31, world._33));
	}
	else if (scenePreview && m_KoukuEffectPreview->placementRevision == m_PreviewPlacementRevision)
	{
		const auto& world = m_KoukuEffectPreview->playerRoot;
		row.worldAnchor = true;
		row.anchorSlotId = "root";
		row.offset = {world._41, world._42, world._43};
		row.rotation.y = XMConvertToDegrees(std::atan2(world._31, world._33));
	}

	if (!row.worldAnchor &&
		(scenePreview || key.strStableId.starts_with("effect.kouku.") || key.strStableId.starts_with("effect.world.")))
	{
		float4x4_t world;

		if (!Resolve_ScenePreviewPlacement(world))
		{
			return false;
		}

		row.worldAnchor = true;
		row.anchorSlotId = "root";
		row.offset = {world._41, world._42, world._43};
		row.rotation.y = XMConvertToDegrees(std::atan2(world._31, world._33));
	}

	float4x4_t root = m_WorldRoot;

	if (m_Active && !Resolve_Root(root))
	{
		return false;
	}

	if (!Stage_Row(row, root))
	{
		Release_Row(row);
		return false;
	}

	if (!durationMs)
	{
		const double resolved =
			row.v1 ? std::ceil(static_cast<double>(row.v1->Get_PreviewDurationSeconds()) * 1000.0) : 0.0;

		// 판단 2. resolved가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(resolved) || resolved < 1.0 || resolved > MAX_SEQUENCE_MS ||
			row.startMs > MAX_SEQUENCE_MS - resolved)
		{
			m_Status = "The Effect owner did not provide a valid occurrence duration.";
			Release_Row(row);
			return false;
		}

		row.durationMs = static_cast<uint32_t>(resolved);
	}

	if (m_Active && !scenePreview && !selectedPreview && !appendedModel && !Sample_Row(row, root))
	{
		Release_Row(row);
		return false;
	}

	TIMELINE_EDIT edit(*this);

	if (scenePreview || selectedPreview)
	{
		optional<CEffectCompositionModelPreview> sourceModel;
		string sourceEffect;

		if (scenePreview && m_KoukuEffectPreview->model)
		{
			sourceModel = std::move(m_KoukuEffectPreview->model);
			sourceEffect = m_KoukuEffectPreview->assetId;
		}

		Stop();

		if (sourceModel)
		{
			m_Kouku = std::move(*sourceModel);
			m_SourceModelEffectId =
				m_Kouku.Selected_Id().starts_with("effect.model.") ? std::move(sourceEffect) : string{};
			m_UseKouku = true;
			m_CustomAnimation = false;
			m_AnimationRows.clear();
			m_AnchorMember = m_Kouku.Actors().front().memberId;
		}

		m_ClockMs = appendClock;
	}
	else if (!Commit_TransientPreview())
	{
		Release_Row(row);
		return false;
	}

	if (appendedModel)
	{
		Stop();
		m_Kouku = std::move(*appendedModel);
		m_SourceModelEffectId = key.strStableId;
		m_UseKouku = true;
		m_CustomAnimation = false;
		m_AnimationRows.clear();
		m_AnchorMember = m_Kouku.Actors().front().memberId;
		m_ClockMs = appendClock;
	}

	Select_TimelineRow(screenPost ? TRACK_KIND::SCREEN_POST : TRACK_KIND::EFFECT, row.id);
	m_Effects.push_back(std::move(row));
	++m_NextEffectOrdinal;
	m_Dirty = true;
	m_Status = "Appended " + key.strStableId + " at " + std::to_string(ClockMs()) + " ms.";

	return true;
}

bool CEffectAuthoringSequencer::Append_DraftEffect(const EFFECT_RESOURCE_KEY& key)
{
	if (!key.Is_Valid() || key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
	{
		m_Status = "Create an authored Effect before adding its draft row.";
		return false;
	}

	if (!Can_AppendDraftEffect())
	{
		return false;
	}

	while ((Find_TimelineRow(m_Effects, "effect.occurrence." + std::to_string(m_NextEffectOrdinal)) != m_Effects.end()))
	{
		++m_NextEffectOrdinal;
	}

	EFFECT_ROW row;
	row.id = "effect.occurrence." + std::to_string(m_NextEffectOrdinal);
	row.key = key;
	row.startMs = ClockMs();
	row.anchorSlotId = "root";
	row.draftDocument = true;

	// 판단 1. 새 문서가 비어 있을 때도 재생 가능한 기존 Animation/Camera 행은 유지한다.
	// 임시 Preview만 해제하여 새 Effect 행이 실제 sequence에 바로 보이도록 한다.
	if (m_Transient || !m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
	{
		Stop();
	}

	TIMELINE_EDIT edit(*this);

	Select_TimelineRow(TRACK_KIND::EFFECT, row.id);
	m_Effects.push_back(std::move(row));
	++m_NextEffectOrdinal;
	m_Dirty = true;
	m_Interaction = true;
	m_Status = "Created Effect row. Add Elements and save the Effect before saving the sequence.";

	return true;
}

// Has_PendingBoxEdit 검사를 통과한 경우 false를 반환한다.
bool CEffectAuthoringSequencer::Can_AppendDraftEffect()
{
	if (Has_PendingBoxEdit())
	{
		m_Status = "Apply or reset the pending Box Detail edit before creating an Effect.";
		return false;
	}

	if (m_Effects.size() >= MAX_TRACK_ROWS)
	{
		m_Status = "A sequence supports at most 256 Effect occurrences.";
		return false;
	}

	// 판단 1. 새 행의 기본 길이가 3초이므로 현재 커서 뒤에 3초 전체가 들어가는지 먼저 확인한다. 추가 뒤에 최대 편집 시간을 넘기지 않는다.
	if (ClockMs() > MAX_SEQUENCE_MS - 3000u)
	{
		m_Status = "Move the cursor before 597000 ms to create an Effect row.";
		return false;
	}

	return true;
}

// m_Effects의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
bool CEffectAuthoringSequencer::Uses_DraftEffect(const EFFECT_RESOURCE_KEY& key) const
{
	// 판단 1. m_Effects에서 key에 대응하는 항목을 찾기 위해 row를 하나씩 대조한다.
	for (const auto& row : m_Effects)
	{
		if (row.draftDocument && row.key == key)
		{
			return true;
		}
	}

	return false;
}

void CEffectAuthoringSequencer::Preserve_ClockDuringAuthoring()
{
	if (m_Active)
	{
		m_SkipNextPlaybackDelta = true;
	}
}

// m_Effects의 원소를 검사해 한 원소 이상이 주어진 조건을 충족할 때 true다.
bool CEffectAuthoringSequencer::Uses_Resource(const EFFECT_RESOURCE_KEY& key) const
{
	if (m_WorldEffectPreview)
	{
		return key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT &&
			   key.strStableId == m_WorldEffectPreview->assetId;
	}

	if (m_Transient)
	{
		return m_Transient->key == key;
	}

	return (std::ranges::find(m_Effects, key, &EFFECT_ROW::key) != m_Effects.end());
}

bool CEffectAuthoringSequencer::Refresh_Effects(
	const EFFECT_RESOURCE_KEY* key, const vector<string>* availableElementIds)
{
	Preserve_ClockDuringAuthoring();

	if (key && !Uses_Resource(*key))
	{
		return true;
	}

	if (m_WorldEffectPreview)
	{
		EFFECT_DOCUMENT_DESC document;
		const EFFECT_RESOURCE_KEY selected{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, m_WorldEffectPreview->assetId};

		if (!m_pEffectTool || !m_pEffectTool->Resolve_AuthoringOccurrenceDocument(selected, document, m_Status) ||
			!m_WorldEffectPreview->player->Preview_EffectDocument(document, m_WorldEffectPreview->targets, m_Status))
		{
			return false;
		}

		return Sample(true);
	}

	float4x4_t root = m_WorldRoot;

	if (m_Active && !Resolve_Root(root))
	{
		return false;
	}

	if (m_Transient)
	{
		auto staged = *m_Transient;
		staged.v1.reset();
		staged.v2 = 0u;
		staged.playback.Reset_Sample();
		staged.snapshot.reset();
		staged.anchorHistory.reset();

		// 판단 1. 명시적으로 문서를 편집할 때 준비된 임시 항목만 동기화한다.
		// 새로 고침이 실패하면 기존 선택과 재생을 보존한다.
		if (availableElementIds && key && staged.key == *key)
		{
			vector<string> available;
			available.reserve(staged.previewElementIds.size());

			// 판단 1-1. available에 넣을 값은 staged.previewElementIds의 각 항목에서 가져온다.
			for (const string& id : staged.previewElementIds)
			{
				if (std::ranges::find(*availableElementIds, id) != availableElementIds->end())
				{
					available.push_back(id);
				}
			}

			staged.previewElementIds = std::move(available);

			if (staged.previewElementIds.empty())
			{
				staged.previewStartMs = 0u;
				staged.previewElementLabel.clear();
			}
			else
			{
				staged.previewElementLabel = std::to_string(staged.previewElementIds.size()) + " selected elements";
			}
		}

		staged.bloomIntensityOverride.reset(); // Reload와 Revert는 새로 준비한 문서의 값을 사용한다.
		if (staged.history)
		{
			staged.history = std::make_shared<EFFECT_V2_PIVOT_HISTORY>(*staged.history);
		}

		if (!Stage_Row(staged, root))
		{
			Release_Row(staged);
			return false;
		}

		if (staged.v1 && m_Transient->v1)
		{
			staged.v1->Preserve_StartingSceneCapture(*m_Transient->v1);
		}

		if (m_Active && !Sample_Row(staged, root))
		{
			Release_Row(staged);
			return false;
		}

		Release_Row(*m_Transient);
		m_Transient = std::move(staged);
		m_SkipNextPlaybackDelta = true;
		return true;
	}

	vector<pair<size_t, EFFECT_ROW>> staged;

	for (size_t index = 0u; index < m_Effects.size(); ++index)
	{
		if (key && !(m_Effects[index].key == *key))
		{
			continue;
		}

		auto row = m_Effects[index];
		row.v1.reset();
		row.v2 = 0u;
		row.playback.Reset_Sample();
		row.snapshot.reset();
		row.anchorHistory.reset();
		row.bloomIntensityOverride.reset();

		if (row.history)
		{
			row.history = std::make_shared<EFFECT_V2_PIVOT_HISTORY>(*row.history);
		}

		staged.emplace_back(index, std::move(row));
	}

	for (auto& [index, row] : staged)
	{
		if (!Stage_Row(row, root))
		{
			for (auto& [unused, rollback] : staged)
			{
				Release_Row(rollback);
			}

			m_Status = "Preview preserved: " + m_Status;
			return false;
		}

		if (row.v1 && m_Effects[index].v1)
		{
			row.v1->Preserve_StartingSceneCapture(*m_Effects[index].v1);
		}

		if (m_Active && !Sample_Row(row, root))
		{
			for (auto& [unused, rollback] : staged)
			{
				Release_Row(rollback);
			}

			m_Status = "Preview preserved: " + m_Status;
			return false;
		}
	}

	for (auto& [index, row] : staged)
	{
		Release_Row(m_Effects[index]);
		m_Effects[index] = std::move(row);
	}

	m_SkipNextPlaybackDelta = true;
	m_Status = "Effect edits applied at the current cursor.";

	return true;
}

// 원본 ID가 같은 배치만 갱신한다. 이미 재생 중인 입자의 나이는 유지한다.
bool CEffectAuthoringSequencer::Apply_RowBloom(
	EFFECT_ROW& row, const EFFECT_RESOURCE_KEY& key, float value, string& error)
{
	if (!(row.key == key))
	{
		return true;
	}

	if (row.v1 && !row.v1->Set_BloomIntensity(value, error))
	{
		return false;
	}

	row.bloomIntensityOverride = value;

	return true;
}

// 직접 호출 · CEffect_Tool::Try_SetDocumentBloomIntensity(Effect_Tool_Detail.cpp)
bool CEffectAuthoringSequencer::Set_BloomIntensity(const EFFECT_RESOURCE_KEY& key, const float value, string& error)
{
	if (key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT || !key.Is_Valid() ||
		!Is_ValidEffectBloomIntensity(value))
	{
		error = "Effect bloomIntensity requires a V1 document and a finite value from 0 to 16.";
		return false;
	}

	// 판단 1. 이 스칼라 값은 현재 그리기 상태만 바꾼다. 새로 준비하거나 탐색하거나 시계를 초기화하지 않는다.
	if (m_Transient && !Apply_RowBloom(*m_Transient, key, value, error))
	{
		return false;
	}

	for (auto& row : m_Effects)
	{
		if (!Apply_RowBloom(row, key, value, error))
		{
			return false;
		}
	}

	error.clear();

	return true;
}

// false 값을 m_Interaction에 기록한다.
bool CEffectAuthoringSequencer::Consume_InteractionRequest()
{
	const bool result = m_Interaction;

	m_Interaction = false;

	return result;
}

// m_WorldMotionRequest에 보관한 참조를 해제한다.
bool CEffectAuthoringSequencer::Consume_WorldMotionRequest(COMPOSITION_ANIMATION_RESOURCE& resource)
{
	if (!m_WorldMotionRequest)
	{
		return false;
	}

	resource = std::move(*m_WorldMotionRequest);
	m_WorldMotionRequest.reset();

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Draw_KoukuInventory
// name가 비어 있는 경우 id.c_str()를 선택하고 그 밖에는 name.c_str()를 반환한다.
const char* CEffectAuthoringSequencer::Label(const string& name, const string& id)
{
	return name.empty() ? id.c_str() : name.c_str();
}

// 좌표 성분에서 이동 행렬을 만든다. 계산 입력은 world._41, world._42, world._43이다.
bool CEffectAuthoringSequencer::Capture_ScenePlayerPreviewRoot(float4x4_t& root, string& error)
{
	const auto character = CAnimationTargetService::Resolve_SceneCharacter();
	const auto transform = character ? character->Get_Transform() : nullptr;

	// 판단 1. transform의 멤버 Get_WorldMatrixPtr에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!transform)
	{
		error = "Enter an arena with a scene player, or choose a fixed World anchor.";
		return false;
	}

	const auto& world = *transform->Get_WorldMatrixPtr();

	for (const auto& row : world.m)
	{
		for (const auto component : row)
		{
			// 판단 2. component가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(component))
			{
				error = "The scene player's Effect anchor is not finite.";
				return false;
			}
		}
	}

	const float forwardLength = world._31 * world._31 + world._33 * world._33;

	if (!std::isfinite(forwardLength) || forwardLength < 1e-12f || std::abs(world._41) > 100000.f ||
		std::abs(world._42) > 100000.f || std::abs(world._43) > 100000.f)
	{
		error = "The scene player's Effect anchor has no usable position or horizontal facing.";
		return false;
	}

	XMStoreFloat4x4(
		&root,
		XMMatrixRotationY(std::atan2(world._31, world._33)) * XMMatrixTranslation(world._41, world._42, world._43));

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Save_Sequence
// kind의 EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT 분기는 "V1_DOCUMENT"로 대응한다. 별도 분기가 없는 값은 ""를 반환한다.
const char* CEffectAuthoringSequencer::Owner_Key(const EFFECT_RESOURCE_OWNER_KIND kind)
{
	// 판단 1. kind의 각 값에 대응하는 문자열을 여기서 선택한다. EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT에는 "V1_DOCUMENT"이
	// 대응한다.
	switch (kind)
	{
	case EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT:
		return "V1_DOCUMENT";
	case EFFECT_RESOURCE_OWNER_KIND::V2_LEAF:
		return "V2_LEAF";
	case EFFECT_RESOURCE_OWNER_KIND::V2_GROUP:
		return "V2_GROUP";
	default:
		return "";
	}
}

// 행의 저작 값만 복사한다. 재생 중이던 FMOD 채널이나 GPU 객체는 Undo 이후 새 Play가 다시 준비한다.
CEffectAuthoringSequencer::HISTORY_STATE CEffectAuthoringSequencer::Capture_TimelineHistory() const
{
	auto state = std::make_shared<TIMELINE_HISTORY_STATE>();
	state->document = Serialize_Sequence();
	state->animations = m_AnimationRows;
	state->cameras = m_CameraRows;
	state->colliders = m_Colliders;
	state->sounds = m_Sounds;

	for (auto& sound : state->sounds)
	{
		sound.handle = 0u;
		sound.sampledAge = -1;
	}

	state->effects.reserve(m_Effects.size());

	// 판단 1. state->effects에 넣을 값은 m_Effects의 각 항목에서 가져온다.
	for (const auto& effect : m_Effects)
	{
		auto row = Authoring_EffectRow(effect);
		row.productFacingDegrees = effect.productFacingDegrees;
		state->effects.push_back(std::move(row));
	}

	state->selectedTrack = m_SelectedTrack;
	state->selectedRow = m_SelectedRowId;
	state->customAnimation = m_CustomAnimation;
	state->modelAsset = m_AssetName;
	state->sequence = m_SelectedSequence;
	state->skillId = m_CharacterActionSkillId;
	state->useKouku = m_UseKouku;
	state->bundle = m_Kouku.Selected_IsBundle();
	state->koukuId = m_Kouku.Selected_Id();
	state->sourceEffect = m_SourceModelEffectId;
	state->explicitPattern = m_ExplicitKoukuPatternId;
	state->anchor = m_AnchorMember;
	state->anchorSlot = m_DefaultAnchorSlotId;
	state->modelRoot = m_ModelRoot;
	state->worldRoot = m_WorldRoot;

	return state;
}

void CEffectAuthoringSequencer::Begin_TimelineEdit()
{
	if (m_TimelineHistory.Is_Pending())
	{
		return;
	}

	auto before = Capture_TimelineHistory();

	if (!m_Dirty)
	{
		m_CleanTimelineDocument = before->document;
	}

	m_TimelineHistory.Begin(std::move(before));
}

void CEffectAuthoringSequencer::Finish_TimelineEdit()
{
	if (!m_TimelineHistory.Is_Pending())
	{
		return;
	}

	m_TimelineHistory.Commit(Capture_TimelineHistory(), Is_SameTimelineState);
}

// 문서 교체는 이력의 경계다. 저장 기준과 외부 파일의 변경 검사는 Save/Load가 계속 소유한다.
void CEffectAuthoringSequencer::Reset_TimelineHistory()
{
	m_TimelineHistory.Clear();
	m_CleanTimelineDocument.reset();
}

bool CEffectAuthoringSequencer::Restore_TimelineHistory(const HISTORY_STATE& state, const HISTORY_STATE& expected)
{
	if (Serialize_Sequence() != expected->document || m_DefaultAnchorSlotId != expected->anchorSlot)
	{
		m_Status = "The timeline or model source has changed since this edit.";
		return false;
	}

	// 모델을 교체한 Append도 원래 참조를 복원한다. 참조 확인이 실패하면 현재 실행과 history 양쪽을 유지한다.
	optional<CEffectCompositionModelPreview> model;

	if (state->useKouku && !state->koukuId.empty() &&
		(state->koukuId != m_Kouku.Selected_Id() || state->bundle != m_Kouku.Selected_IsBundle() ||
		 state->sourceEffect != m_SourceModelEffectId))
	{
		model.emplace();

		if (!state->sourceEffect.empty())
		{
			EFFECT_DOCUMENT_DESC source;
			const auto path = CEffectCatalog::Get_DirectAuthoredPath(state->sourceEffect);

			// 판단 1. model->Select_SourceEffect도 source를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!CEffectDocumentCodec::Load(path, source, m_Status))
			{
				return false;
			}

			if (!model->Select_SourceEffect(source, state->explicitPattern))
			{
				m_Status = model->Status();
				return false;
			}
		}
		else if (
			!model->Reload() ||
			!(state->bundle ? model->Select_Bundle(state->koukuId) : model->Select_Pattern(state->koukuId)))
		{
			m_Status = model->Status();
			return false;
		}
	}

	Stop();

	if (model)
	{
		m_Kouku = std::move(*model);
		m_Kouku.Set_Player(m_Player);
	}
	else if (state->useKouku && state->koukuId.empty())
	{
		m_Kouku.Clear_Selection();
	}

	m_AnimationRows = state->animations;
	m_Effects = state->effects;
	m_Sounds = state->sounds;
	m_Colliders = state->colliders;
	m_CameraRows = state->cameras;
	m_CustomAnimation = state->customAnimation;
	m_SelectedSequence = state->sequence;
	m_AssetName = state->modelAsset;
	m_CharacterActionSkillId = state->skillId;
	m_UseKouku = state->useKouku;
	m_SourceModelEffectId = state->sourceEffect;
	m_ExplicitKoukuPatternId = state->explicitPattern;
	m_AnchorMember = state->anchor;
	m_DefaultAnchorSlotId = state->anchorSlot;
	m_ModelRoot = state->modelRoot;
	m_WorldRoot = state->worldRoot;
	m_BoxDetailDraft.reset();
	m_DragRowId.clear();
	Select_TimelineRow(state->selectedTrack, state->selectedRow);
	m_ClockMs = (std::min)(m_ClockMs, static_cast<double>(DurationMs()));
	m_Dirty = !m_CleanTimelineDocument || *m_CleanTimelineDocument != state->document;
	m_Status = "Restored timeline edit.";

	return true;
}

string CEffectAuthoringSequencer::Serialize_Sequence() const
{
	const string_view id = m_SequenceId;

	// 판단 1. 저장과 이력 비교는 같은 schema를 사용한다. 문자열 생성은 파일이나 실시간 장면을 조회하지 않는다.
	ostringstream out;
	out.imbue(std::locale::classic());
	out.precision(9);
	out << "{\n  \"schema\": \"lostark.effect-authoring-sequence\",\n  \"formatVersion\": 4,\n  \"sequenceId\": \""
		<< CDataJson::Escape(id) << "\",\n  \"model\": {\"kind\": \""
		<< (m_UseKouku
				? (!m_SourceModelEffectId.empty() ? "KOUKU_EFFECT"
												  : (m_Kouku.Selected_IsBundle() ? "KOUKU_BUNDLE" : "KOUKU_PATTERN"))
				: "MODEL_SEQUENCE")
		<< "\", \"assetName\": \"" << CDataJson::Escape(m_AssetName) << "\", \"sequenceId\": \""
		<< CDataJson::Escape(
			   m_UseKouku ? (!m_SourceModelEffectId.empty() ? m_SourceModelEffectId : m_Kouku.Selected_Id())
						  : m_SelectedSequence)
		<< "\", \"anchorMemberId\": \"" << CDataJson::Escape(m_AnchorMember) << "\"},\n  \"anchorMode\": \""
		<< (m_ModelRoot ? "MODEL_ROOT" : "WORLD") << "\",\n  \"worldPosition\": [" << m_WorldRoot._41 << ", "
		<< m_WorldRoot._42 << ", " << m_WorldRoot._43 << "],\n  \"effects\": [";

	for (size_t i = 0; i < m_Effects.size(); ++i)
	{
		const auto& row = m_Effects[i];
		out << (i ? ",\n" : "\n") << "    {\"occurrenceId\": \"" << CDataJson::Escape(row.id) << "\", \"owner\": \""
			<< Owner_Key(row.key.eOwnerKind) << "\", \"effectId\": \"" << CDataJson::Escape(row.key.strStableId)
			<< "\", \"anchorSlotId\": \"" << CDataJson::Escape(row.anchorSlotId) << "\", \"startMs\": " << row.startMs
			<< ", \"durationMs\": " << row.durationMs << ", \"offset\": [" << row.offset.x << ", " << row.offset.y
			<< ", " << row.offset.z << "], \"muted\": " << (row.muted ? "true" : "false")
			<< ", \"screenPost\": " << (row.screenPost ? "true" : "false")
			<< ", \"worldAnchor\": " << (row.worldAnchor ? "true" : "false")
			<< ", \"productNaturalDuration\": " << (row.productNaturalDuration ? "true" : "false")
			<< ", \"productSnapshot\": " << (row.productSnapshot ? "true" : "false")
			<< ", \"productActionFacing\": " << (row.productActionFacing ? "true" : "false")
			<< ", \"productExternalOwner\": " << (row.productExternalOwner ? "true" : "false")
			<< ", \"rotationDegrees\": [" << row.rotation.x << ", " << row.rotation.y << ", " << row.rotation.z << "]"
			<< ", \"scale\": [" << row.scale.x << ", " << row.scale.y << ", " << row.scale.z << "]";
		Write_ProductOccurrencePolicy(out, row);
		out << "}";
	}

	out << "\n  ]";
	Write_CameraRows(out);
	Write_AdditionalRows(out);
	out << "\n}\n";

	return out.str();
}

// 표시 시각과 과거 본 위치를 같은 속도와 오프셋으로 왕복한다.
CEffect_TimelinePlayback::SOURCE_TIMING CEffectAuthoringSequencer::Read_SourceTiming(const EFFECT_ROW& row)
{
	return {row.startMs, row.productSourcePlayRate, row.productSourceOffsetMs};
}

// 출력 문서에 productSourcePlayRate, productSourceOffsetMs, productScalePolicy 등을 정본 키 이름으로 기록한다.
void CEffectAuthoringSequencer::Write_ProductOccurrencePolicy(std::ostream& out, const EFFECT_ROW& row)
{
	out << ", \"productSourcePlayRate\": " << row.productSourcePlayRate
		<< ", \"productSourceOffsetMs\": " << row.productSourceOffsetMs;

	if (row.productScalePolicy)
	{
		const char* name =
			*row.productScalePolicy == VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE       ? "OWNER_RELATIVE"
			: *row.productScalePolicy == VALTAN_PATTERN_EFFECT_SCALE_POLICY::GAMEPLAY_FOOTPRINT ? "GAMEPLAY_FOOTPRINT"
																								: "ARENA_ABSOLUTE";

		out << ", \"productScalePolicy\": \"" << name << "\", \"productWorldScale\": [" << row.productWorldScale.x
			<< ", " << row.productWorldScale.y << ", " << row.productWorldScale.z << "]";
	}
}

// value의 "productSourcePlayRate", "productSourceOffsetMs", "productScalePolicy", "productWorldScale" 필드를 읽는다.
bool CEffectAuthoringSequencer::Read_ProductOccurrencePolicy(
	const DATA_JSON_VALUE& value, EFFECT_ROW& row, string& error)
{
	if (const auto* rate = value.Find("productSourcePlayRate"))
	{
		// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 rate의 JSON 형식을 먼저 확인한다.
		if (!rate->Is_Number() || !std::isfinite(rate->Get_Number()) || rate->Get_Number() <= 0.0 ||
			rate->Get_Number() > 1000.0)
		{
			error = "Invalid saved Effect source rate.";
			return false;
		}

		row.productSourcePlayRate = static_cast<float>(rate->Get_Number());

		if (row.productSourcePlayRate <= 0.f)
		{
			error = "Saved Effect source rate is too small.";
			return false;
		}
	}

	if (value.Find("productSourceOffsetMs") &&
		!CEffectSequenceDataParser::Read_Unsigned(value, "productSourceOffsetMs", row.productSourceOffsetMs))
	{
		error = "Invalid saved Effect source offset.";
		return false;
	}

	if (value.Find("productScalePolicy") || value.Find("productWorldScale"))
	{
		string name;

		if (!CEffectSequenceDataParser::Read_Text(value, "productScalePolicy", name) ||
			!CEffectSequenceDataParser::Read_Vector(value, "productWorldScale", row.productWorldScale))
		{
			error = "Incomplete saved Effect scale policy.";
			return false;
		}

		if (name == "OWNER_RELATIVE")
		{
			row.productScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
		}
		else if (name == "GAMEPLAY_FOOTPRINT")
		{
			row.productScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::GAMEPLAY_FOOTPRINT;
		}
		else if (name == "ARENA_ABSOLUTE")
		{
			row.productScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE;
		}
		else
		{
			error = "Unknown saved Effect scale policy.";
			return false;
		}

		const auto& scale = row.productWorldScale;

		if (scale.x <= 0.f || scale.y <= 0.f || scale.z <= 0.f || scale.x > 1000.f || scale.y > 1000.f ||
			scale.z > 1000.f)
		{
			error = "Saved Effect world scale is out of range.";
			return false;
		}
	}

	return true;
}

// rows.size() 값이 MAX_TRACK_ROWS 초과인 경우 false를 반환한다. enabled 항목을 정렬해 후속 작업에 넘긴다.
bool CEffectAuthoringSequencer::Validate_AnimationRows(const vector<CLIP>& rows)
{
	if (rows.size() > MAX_TRACK_ROWS)
	{
		m_Status = "A sequence supports at most 256 Animation occurrences.";
		return false;
	}

	const auto model = CAnimationTargetService::Resolve_Model();
	set<string> ids;
	vector<const CLIP*> enabled;

	// 판단 1. enabled에 넣을 값은 rows의 각 항목에서 가져온다.
	for (const auto& row : rows)
	{
		// 판단 1-1. row.playRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!CEffectV2Document::Is_ValidEffectId(row.id) || !ids.insert(row.id).second || row.label.size() > 1024u ||
			row.memberId.size() > 256u || row.clipName.empty() || row.clipName.size() > 256u || !row.durationMs ||
			row.durationMs > MAX_SEQUENCE_MS || row.startMs > MAX_SEQUENCE_MS - row.durationMs ||
			row.sourceStartMs > MAX_SEQUENCE_MS || row.sourcePlayMs > MAX_SEQUENCE_MS || !std::isfinite(row.playRate) ||
			row.playRate <= 0.f || row.playRate > 1000.f)
		{
			m_Status = "Animation occurrence has invalid identity or timing: " + row.id;
			return false;
		}

		uint32_t index = 0u;
		float native = 0.f, tickRate = 0.f;

		if (!CAnimation_Playback::Read_ClipMetadata(model, row.clipName, index, native, tickRate))
		{
			m_Status = "Animation source is missing or ambiguous on the selected model: " + row.clipName;
			return false;
		}

		const ACTION_PRESENTATION_CLIP_TIMING
			timing{native / tickRate, row.sourcePlayMs, row.playRate, row.loop, row.sourceStartMs * .001f};
		float sourceDuration = 0.f, wallDuration = 0.f;

		if (!CActionPresentationTimeline::Resolve_ClipDuration(timing, sourceDuration, wallDuration))
		{
			m_Status = "Animation source window is invalid: " + row.id;
			return false;
		}

		if (!row.muted)
		{
			enabled.push_back(&row);
		}
	}

	std::ranges::sort(enabled, {}, &CLIP::startMs);

	for (size_t i = 1u; i < enabled.size(); ++i)
	{
		if (enabled[i]->startMs < enabled[i - 1u]->startMs + enabled[i - 1u]->durationMs)
		{
			m_Status =
				"Animation occurrences overlap on the same model: " + enabled[i - 1u]->id + " / " + enabled[i]->id;
			return false;
		}
	}

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Append_CharacterAnimation
// Validate_AnimationRows(staged) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 m_AnimationRows로 이동해 보관한다. Select_TimelineRow에 TRACK_KIND::ANIMATION, row.id를 인자로 전달한다.
bool CEffectAuthoringSequencer::Append_Animation(const string& clipName, const bool atEnd)
{
	if (!m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
	{
		Stop();
	}

	if (m_UseKouku || !m_Panel || !m_Panel->Is_PreviewActive())
	{
		m_Status = "Select one preview model before appending an Animation clip.";
		return false;
	}

	const auto model = CAnimationTargetService::Resolve_Model();
	uint32_t index = 0u;
	float native = 0.f, tickRate = 0.f;

	if (!CAnimation_Playback::Read_ClipMetadata(model, clipName, index, native, tickRate))
	{
		m_Status = "Animation source is missing or ambiguous: " + clipName;
		return false;
	}

	const double duration = std::ceil(static_cast<double>(native) / tickRate * 1000.0);

	// 판단 1. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(duration) || duration < 1.0 || duration > MAX_SEQUENCE_MS)
	{
		m_Status = "Animation source exceeds the sequence time limit.";
		return false;
	}

	vector<CLIP> staged = m_AnimationRows;

	if (!m_CustomAnimation)
	{
		if (const auto* sequence = Selected_Sequence())
		{
			if (m_AssetName != CAnimationTargetService::Resolve_AssetName() ||
				m_InventoryGeneration != CAnimationTargetService::Resolve_TargetGeneration())
			{
				m_Status = "Reload the saved model sequence before editing its Animation rows.";
				return false;
			}

			staged = sequence->clips;
		}
	}

	uint32_t start = atEnd ? 0u : ClockMs();

	if (atEnd)
	{
		for (const auto& clip : staged)
		{
			start = (std::max)(start, clip.startMs + clip.durationMs);
		}
	}

	if (start > MAX_SEQUENCE_MS - duration)
	{
		m_Status = "Animation occurrence exceeds the sequence time limit.";
		return false;
	}

	CLIP row;
	row.id = CEffectEditingSession::New_Id("animation.occurrence.");
	row.label = row.clipName = clipName;
	row.startMs = start;
	row.durationMs = static_cast<uint32_t>(duration);
	staged.push_back(row);

	if (!Validate_AnimationRows(staged))
	{
		return false;
	}

	TIMELINE_EDIT edit(*this);
	const auto previousRows = m_AnimationRows;
	const auto previousSequence = m_SelectedSequence, previousAsset = m_AssetName;
	const auto previousGeneration = m_InventoryGeneration;
	const bool previousCustom = m_CustomAnimation, previousDirty = m_Dirty;

	m_AnimationRows = std::move(staged);
	m_CustomAnimation = true;
	m_SelectedSequence.clear();
	m_AssetName = CAnimationTargetService::Resolve_AssetName();
	m_InventoryGeneration = CAnimationTargetService::Resolve_TargetGeneration();

	if (!Refresh_AnimationTiming() || !Commit_TransientPreview())
	{
		const auto error = m_Status;

		m_AnimationRows = previousRows;
		m_CustomAnimation = previousCustom;
		m_SelectedSequence = previousSequence;
		m_AssetName = previousAsset;
		m_InventoryGeneration = previousGeneration;
		Refresh_AnimationTiming();
		m_Dirty = previousDirty;
		m_Status = error;
		return false;
	}

	Select_TimelineRow(TRACK_KIND::ANIMATION, row.id);
	m_Status =
		"Appended Animation at " + std::to_string(row.startMs) +
		" ms. Edit this selected row in Selected Group / Box Detail, or drag its timeline box. Save sequence keeps its timing.";

	return true;
}

// 모델을 교체하면 기존 본을 다시 찾을 수 없다. 월드 고정 이펙트와 루트 기준 배치는 허용한다.
bool CEffectAuthoringSequencer::Has_NamedAnchors() const
{
	for (const auto& row : m_Effects)
	{
		if (!row.worldAnchor && row.anchorSlotId != "root")
		{
			return true;
		}
	}

	// 판단 1. m_Colliders의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& row : m_Colliders)
	{
		if (row.anchorSlotId != "root")
		{
			return true;
		}
	}

	return false;
}

// Load는 모델 선택만 수행한다. 편집 중인 다른 골격의 Animation/본 anchor는 명시적으로 비우기 전까지 보존한다.
bool CEffectAuthoringSequencer::Load_AnimationResource(const COMPOSITION_ANIMATION_RESOURCE& resource)
{
	// 판단 1. m_Panel의 멤버 Matches_AnimationResource에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Panel || resource.Is_WorldMotion() || resource.strRuntimeClip.empty())
	{
		m_Status = "This resource opens through Object Motion, not native Animation playback.";
		return false;
	}

	const bool changesModel = !m_Panel->Matches_AnimationResource(resource);

	if (Has_PendingBoxEdit() || (changesModel && (Has_ModelSequence() || Has_NamedAnchors())))
	{
		m_Status =
			"Apply/Revert Box Detail and clear the previous model sequence or named anchors before changing its model. Existing rows are preserved.";
		return false;
	}

	// 판단 2. CAnimation_Playback::Read_ClipMetadata도 resource를 사용하므로 먼저 Select_AnimationResource의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!m_Panel->Select_AnimationResource(resource))
	{
		m_Status = m_Panel->Get_Status();
		return false;
	}

	const auto model = CAnimationTargetService::Resolve_Model();
	uint32_t index = 0u;
	float ticks = 0.f, rate = 0.f;

	if (!CAnimation_Playback::Read_ClipMetadata(model, resource.strRuntimeClip, index, ticks, rate))
	{
		m_Status = "The installed model does not expose this exact native clip: " + resource.strRuntimeClip;
		return false;
	}

	Stop();
	m_UseKouku = false;
	m_ModelRoot = true;
	m_AssetName = resource.strTargetAssetName;
	m_InventoryGeneration = CAnimationTargetService::Resolve_TargetGeneration();

	if (changesModel)
	{
		m_Sequences.clear();
		m_SelectedSequence.clear();
		m_DefaultAnchorSlotId = "root";
	}

	model->Set_AnimPaused(true);
	m_Status =
		"Loaded " + m_AssetName +
		". Append this Animation. New Effect rows use Root by default; choose a bone/socket only when attachment is needed.";

	return true;
}

// Resources의 Preview는 설치된 native clip만 임시로 샘플링한다. 기존 Animation/Effect 행과
// dirty 상태는 추가하지 않으며, Append가 호출될 때에만 별도의 occurrence를 만든다.
bool CEffectAuthoringSequencer::Preview_AnimationResource(const COMPOSITION_ANIMATION_RESOURCE& resource)
{
	if (!m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
	{
		Stop();
	}

	if (m_Panel && !m_Panel->Matches_AnimationResource(resource) &&
		(m_DefaultAnchorSlotId != "root" || (m_ModelRoot && Has_ModelBoundRows())))
	{
		m_Status =
			"This timeline uses its current model root or named anchor. Clear that selection and model-bound rows before previewing another model. Existing rows are preserved.";
		return false;
	}

	const ANIMATION_RESOURCE_PREVIEW_STATE previous{
		m_AssetName,
		m_DefaultAnchorSlotId,
		m_InventoryGeneration,
		m_ModelRoot,
		m_UseKouku,
		Has_ModelSequence()};

	// 판단 1. CAnimation_Playback::Read_ClipMetadata도 resource를 사용하므로 먼저 Load_AnimationResource의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!Load_AnimationResource(resource))
	{
		return false;
	}

	m_AnimationResourcePreviewState = previous;
	// 다른 편집기는 계속 실제 초안의 anchor/source 모드를 읽어야 한다. native test은
	// 아래 별도 행/clock으로만 선택하며 Load의 임시 Model root 전환을 외부에 노출하지 않는다.
	m_ModelRoot = previous.modelRoot;
	m_UseKouku = previous.useKouku;
	m_DefaultAnchorSlotId = previous.defaultAnchorSlotId;

	const auto model = CAnimationTargetService::Resolve_Model();
	uint32_t index = 0u;
	float ticks = 0.f, rate = 0.f;

	if (!CAnimation_Playback::Read_ClipMetadata(model, resource.strRuntimeClip, index, ticks, rate))
	{
		Stop();
		return false;
	}

	const double duration = std::ceil(static_cast<double>(ticks) / rate * 1000.0);

	// 판단 2. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(duration) || duration < 1.0 || duration > MAX_SEQUENCE_MS)
	{
		m_Status = "Animation source exceeds the preview time limit.";
		Stop();
		return false;
	}

	CLIP row;
	row.id = "animation.resource.preview";
	row.label = row.clipName = resource.strRuntimeClip;
	row.durationMs = static_cast<uint32_t>(duration);
	m_AnimationResourcePreviewRows = {std::move(row)};
	m_AnimationResourceClockMs = 0.0;

	if (!Validate_AnimationRows(m_AnimationResourcePreviewRows) || !Begin_Model())
	{
		Stop();
		return false;
	}

	m_Active = true;
	m_Paused = false;
	m_SkipNextPlaybackDelta = true;
	m_Interaction = true;
	m_Status = "Preview only: " + resource.strRuntimeClip + ". Append adds one Animation occurrence to the timeline.";

	return true;
}

void CEffectAuthoringSequencer::Append_ModelClip(
	const shared_ptr<Engine::CModel>& model, MODEL_SEQUENCE& sequence, CLIP clip, const uint32_t wallMs)
{
	uint32_t index = 0u;
	float native = 0.f, rate = 0.f;

	if (!CAnimation_Playback::Read_ClipMetadata(model, clip.clipName, index, native, rate))
	{
		sequence.error = "Missing/ambiguous model clip: " + clip.clipName;
		return;
	}

	const ACTION_PRESENTATION_CLIP_TIMING
		timing{native / rate, clip.sourcePlayMs, clip.playRate, clip.loop, clip.sourceStartMs * .001f};
	float sourceDuration = 0.f, wallDuration = 0.f;

	if (!CActionPresentationTimeline::Resolve_ClipDuration(timing, sourceDuration, wallDuration))
	{
		sequence.error = "Invalid source window: " + clip.clipName;
		return;
	}

	// 판단 1. 같은 모델의 클립을 순서대로 검사한다. 저작 시간이 있으면 원래 재생 길이 대신 해당 구간을 사용한다.
	const auto duration = wallMs ? wallMs : static_cast<uint32_t>(std::ceil(wallDuration * 1000.f));

	if (!duration || duration > MAX_SEQUENCE_MS || sequence.durationMs > MAX_SEQUENCE_MS - duration)
	{
		sequence.error = "Animation sequence exceeds 600 seconds.";
		return;
	}

	clip.startMs = sequence.durationMs;
	clip.durationMs = duration;
	sequence.durationMs += duration;
	sequence.clips.push_back(std::move(clip));
}

// 호출 위치 · CEffectAuthoringSequencer::Select_CharacterSkill
bool CEffectAuthoringSequencer::Reload_ModelSequences(const bool replaceEditorTarget)
{
	const auto model = CAnimationTargetService::Resolve_Model();

	// 판단 1. model의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!model || !m_Panel || !m_Panel->Is_PreviewActive())
	{
		m_Status = "Load a character or boss from Composition Resources > Animation first.";
		return false;
	}

	const auto asset = CAnimationTargetService::Resolve_AssetName();
	const auto generation = CAnimationTargetService::Resolve_TargetGeneration();

	// 판단 2. 명시 Open의 clean owner 교체만 이전 custom 행을 넘긴다. 일반 모델 선택은 기존 보호를 유지한다.
	if (!replaceEditorTarget && m_CustomAnimation && !m_AnimationRows.empty() && asset != m_AssetName)
	{
		m_Status = "The custom Animation draft belongs to " + m_AssetName +
				   ". Restore that model or clear its Animation rows first.";
		return false;
	}

	vector<string> names;

	for (uint32_t i = 0; i < model->Get_NumAnimations(); ++i)
	{
		if (const auto* name = model->Get_AnimationName(i))
		{
			names.emplace_back(name);
		}
	}

	vector<MODEL_SEQUENCE> staged;

	if (asset == "Valtan")
	{
		VALTAN_PATTERN_TREE_VIEW view;

		if (!CValtanPatternTree::Load(view, m_Status))
		{
			return false;
		}

		// 판단 3. staged에 넣을 값은 {&view.Rotation, &view.Gimmicks}의 각 항목에서 가져온다.
		for (const auto* collection : {&view.Rotation, &view.Gimmicks})
		{
			// 판단 3-1. staged에 넣을 값은 *collection의 각 항목에서 가져온다.
			for (const auto& pattern : *collection)
			{
				MODEL_SEQUENCE sequence;
				sequence.id = pattern.strPatternId;
				sequence.label = pattern.strDisplayName;
				vector<const VALTAN_STAGE_VIEW*> stages;

				if (!CValtanPatternTree::Build_PreviewStagePath(
						pattern,
						VALTAN_PATTERN_PREVIEW_PATH::NORMAL,
						stages,
						sequence.error))
				{
					staged.push_back(std::move(sequence));
					continue;
				}

				// 판단 3-1-1. sequence.clips에 넣을 값은 stages의 각 항목에서 가져온다.
				for (const auto* stage : stages)
				{
					const auto stageStart = sequence.durationMs;

					if (stage->bSuppressAnimation)
					{
						CLIP hold;
						hold.id = stage->strActionId;
						hold.label = stage->strStageId + " (hold pose)";
						hold.startMs = stageStart;
						hold.durationMs = stage->iDurationMs;
						sequence.clips.push_back(std::move(hold));
						sequence.durationMs += stage->iDurationMs;
					}
					else
					{
						for (const auto& authored : stage->ClipOccurrences)
						{
							CLIP clip;
							clip.id = authored.strClipOccurrenceId;
							clip.label = authored.strClipName;
							clip.clipName = authored.strClipName;
							clip.sourceStartMs = authored.iSourceStartMs;
							clip.sourcePlayMs = authored.iPlayMs;
							clip.playRate = authored.fPlayRate;
							clip.loop = authored.bLoop;
							Append_ModelClip(model, sequence, std::move(clip), authored.iAuthoringWallMs);
						}
					}

					if (sequence.durationMs - stageStart != stage->iDurationMs)
					{
						sequence.error = "Product clip wall durations do not cover stage " + stage->strStageId;
					}

					if (sequence.durationMs > MAX_SEQUENCE_MS)
					{
						sequence.error = "Pattern exceeds 600 seconds.";
						break;
					}
				}

				staged.push_back(std::move(sequence));
			}
		}
	}
	else if (
		const auto character = CAnimationTargetService::Resolve_Character();
		character && character->Get_Spec() && asset == character->Get_Spec()->pAssetName)
	{
		if (!CPlayerSkillCatalog::Load(m_Status))
		{
			return false;
		}

		ANIMATION_SKILL_BINDING_DOCUMENT bindings;

		if (!CAnimationSkillBindingDocument::Load(
				asset,
				character->Get_Spec()->eCharacterClass,
				CPlayerSkillCatalog::Get_Skills(),
				names,
				bindings,
				m_Status))
		{
			return false;
		}

		for (const auto& binding : bindings.Bindings)
		{
			const auto* skill = CPlayerSkillCatalog::Find_ById(binding.iSkillId);
			MODEL_SEQUENCE sequence;
			sequence.id = "skill." + std::to_string(binding.iSkillId);
			sequence.skillId = binding.iSkillId;
			sequence.label = skill ? skill->strInputSlot + " / " + skill->strDisplayName : sequence.id;

			const bool combo = skill && skill->eSkillKind == LostArk::Shared::PLAYER_SKILL_KIND::COMBO;
			vector<MODEL_SEQUENCE> stageSequences;
			uint32_t stageOrdinal = 0u;

			for (const auto& stage : binding.Stages)
			{
				MODEL_SEQUENCE stageSequence;
				stageSequence.skillId = binding.iSkillId;
				stageSequence.id = sequence.id + ".stage." + std::to_string(stageOrdinal);
				stageSequence.label = sequence.label + " / Stage " + std::to_string(stageOrdinal + 1u);
				uint32_t clipOrdinal = 0u;

				for (const auto& authored : stage.Clips)
				{
					// 부분집합은 원본 바인딩 ID를 유지하고 해당 구간의 로컬 시계만 0에서 시작한다.
					CLIP clip;
					clip.id = sequence.id + ".stage." + std::to_string(stageOrdinal) + ".clip." +
							  std::to_string(clipOrdinal++);
					clip.label = authored.strClipName;
					clip.clipName = authored.strClipName;
					clip.sourceStartMs = authored.iSourceStartMs;
					clip.sourcePlayMs = authored.iPlayMs;
					clip.playRate = authored.fPlayRate;

					if (combo)
					{
						Append_ModelClip(model, stageSequence, clip, 0u);
					}

					Append_ModelClip(model, sequence, std::move(clip), 0u);
				}

				if (combo)
				{
					if (stageSequence.clips.empty() && stageSequence.error.empty())
					{
						stageSequence.error = "The saved combo stage has no model clips.";
					}

					stageSequences.push_back(std::move(stageSequence));
				}

				++stageOrdinal;
			}

			staged.push_back(std::move(sequence));

			for (auto& stageSequence : stageSequences)
			{
				staged.push_back(std::move(stageSequence));
			}
		}
	}
	else
	{
		m_Status =
			"This preview model has no Product skill/pattern binding. Its native clip controls remain available.";
		return false;
	}

	if (generation != CAnimationTargetService::Resolve_TargetGeneration())
	{
		m_Status = "Model target changed while reading its animation bindings.";
		return false;
	}

	Stop();
	m_BoxDetailDraft.reset();
	m_Sequences = std::move(staged);
	m_AssetName = asset;
	m_InventoryGeneration = generation;

	if (!Selected_Sequence())
	{
		m_SelectedSequence.clear();
	}

	m_Status = "Loaded saved Product animation order. Model rows are read-only.";

	return true;
}

// found 값이 m_Sequences.end()와 같은 경우 또는 found->error가 비어 있지 않은 경우 false를 반환한다. id 값을 m_SelectedSequence에 기록한다.
bool CEffectAuthoringSequencer::Select_ModelSequence(const string& id)
{
	const auto found = Find_TimelineRow(m_Sequences, id);

	if (found == m_Sequences.end() || !found->error.empty())
	{
		m_Status = found == m_Sequences.end() ? "Saved animation sequence is unavailable." : found->error;
		return false;
	}

	Stop();
	m_BoxDetailDraft.reset();
	m_UseKouku = false;
	m_CustomAnimation = false;
	m_AnimationRows.clear();
	m_SelectedSequence = id;
	m_AnchorMember.clear();
	m_ClockMs = 0;
	m_CharacterActionSkillId = found->skillId;
	m_SourceModelEffectId.clear();
	m_Dirty = true;
	m_Status = "Selected " + found->label;

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Draw_KoukuInventory
// true 값을 m_UseKouku에 기록한다. 입력 id를 m_Kouku.Select_Bundle에 전달한다.
bool CEffectAuthoringSequencer::Select_Kouku(const string& id, const bool bundle)
{
	TIMELINE_EDIT edit(*this);

	Stop();

	// 판단 1. 패턴과 번들은 서로 다른 선택 상태를 가진다. 쿠크 편집기가 해당 대상을 실제로 선택한 뒤에만 명시적 패턴 ID와 첫 배우 앵커를 갱신한다.
	if (!(bundle ? m_Kouku.Select_Bundle(id) : m_Kouku.Select_Pattern(id)))
	{
		m_Status = m_Kouku.Status();
		return false;
	}

	m_ExplicitKoukuPatternId = bundle ? string{} : id;
	m_BoxDetailDraft.reset();
	m_UseKouku = true;
	m_CustomAnimation = false;
	m_AnimationRows.clear();
	m_ClockMs = 0;
	m_AnchorMember = m_Kouku.Actors().empty() ? "" : m_Kouku.Actors().front().memberId;
	m_SourceModelEffectId.clear();
	m_Dirty = true;
	m_Status = m_Kouku.Status();

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Select_KoukuEffect
bool CEffectAuthoringSequencer::Select_SceneEffectTarget(
	const string& assetId,
	const bool requiresSourceModel,
	const bool reusePlayerAnchor,
	const optional<bool> loopPolicy,
	const optional<uint32_t> previewDurationMs,
	const EFFECT_DOCUMENT_DESC* sourceDocument,
	const uint32_t modelStartMs,
	const bool loopEffectToDuration)
{
	m_PendingKoukuEffectPreview.reset();

	if ((loopEffectToDuration && !previewDurationMs) || modelStartMs > 600000u ||
		(previewDurationMs && (*previewDurationMs == 0u || *previewDurationMs > 600000u - modelStartMs)))
	{
		m_Status = "Current Pattern preview exceeds the supported animation window.";
		return false;
	}

	const optional<EFFECT_SOURCE_MODEL_PREVIEW> sourceModelPreview =
		sourceDocument ? sourceDocument->SourceModelPreview : nullopt;
	const bool sourceModel = requiresSourceModel || (sourceDocument && sourceDocument->SourceModelPreview);
	const bool useProps = m_UseKouku && m_PreviewSavedHandProps && assetId.starts_with("effect.kouku.");
	string worldContext = useProps ? m_ExplicitKoukuPatternId : string{};

	// 별도 대상 없는 WORLD 미리보기에서 내부 본 부착으로 넘어올 때는
	// 액터 루트를 유지한다. 직전에 선택한 총을 부착 부모로 쓰지 않는다.
	const string worldOccurrence = useProps && !sourceModel ? m_PreviewWorldOccurrenceId : string{};

	if (useProps && worldContext.empty())
	{
		m_Status = "Select one saved Kouku Pattern for the prop reference, then Play All or Play Group.";
		return false;
	}

	if (!worldOccurrence.empty() && m_PreviewPropPatternId != worldContext)
	{
		m_Status = "Object anchors belong to another Pattern. Load its saved Object anchors first.";
		return false;
	}

	if (useProps && !sourceModel && worldOccurrence.empty())
	{
		m_Status = "For this neutral WORLD Effect, load saved Object anchors and choose the left or right gun.";
		return false;
	}

	if (!useProps && sourceDocument && sourceDocument->SourceModelPreview &&
		!CEffectCompositionModelPreview::Resolve_SourcePropPattern(*sourceDocument, worldContext, m_Status))
	{
		return false;
	}

	const bool reuseTarget =
		reusePlayerAnchor && m_KoukuEffectPreview && m_KoukuEffectPreview->assetId == assetId &&
		m_KoukuEffectPreview->placementRevision == m_PreviewPlacementRevision &&
		m_KoukuEffectPreview->worldContextPatternId == worldContext &&
		m_KoukuEffectPreview->worldOccurrenceId == worldOccurrence &&
		(!useProps || m_KoukuEffectPreview->propReferenceRevision == m_PreviewPropReferenceRevision);

	// 저장된 원본 모델이나 외부 본 부착이 모델 재생을 소유한다.
	// 독립 월드·맵 이펙트는 선택한 배치를 쓰며 에셋
	// 이름에 보스가 들어갔다는 이유로 보스 패턴을 요구하지 않는다.
	const bool needsModel = sourceModel || !worldOccurrence.empty();

	if (reuseTarget && m_KoukuEffectPreview->model.has_value() == needsModel &&
		m_KoukuEffectPreview->loopPolicy == loopPolicy &&
		m_KoukuEffectPreview->previewDurationMs == previewDurationMs &&
		m_KoukuEffectPreview->modelStartMs == modelStartMs &&
		m_KoukuEffectPreview->loopEffectToDuration == loopEffectToDuration &&
		m_KoukuEffectPreview->sourceModelPreview == sourceModelPreview)
	{
		return true;
	}

	KOUKU_EFFECT_PREVIEW_TARGET target;
	target.assetId = assetId;
	target.worldContextPatternId = worldContext;
	target.worldOccurrenceId = worldOccurrence;
	target.propReferenceRevision = m_PreviewPropReferenceRevision;
	target.loopPolicy = loopPolicy;
	target.previewDurationMs = previewDurationMs;
	target.modelStartMs = modelStartMs;
	target.loopEffectToDuration = loopEffectToDuration;
	target.sourceModelPreview = sourceModelPreview;
	target.placementRevision = m_PreviewPlacementRevision;

	if (reuseTarget)
	{
		target.playerRoot = m_KoukuEffectPreview->playerRoot;
	}
	else if (!Resolve_ScenePreviewPlacement(target.playerRoot))
	{
		return false;
	}

	if (needsModel)
	{
		// 쿠크 이펙트는 자체 원본 모델 또는 명시적으로 저장된 보스 정보를
		// 사용한다. 장면 플레이어는 미리보기 위치만 제공한다.
		target.model.emplace();
		auto& staged = *target.model;
		staged.Set_Player(m_Player);

		if (!worldOccurrence.empty())
		{
			// 판단 1. staged.Select_SourceEffect도 worldContext를 사용하므로 먼저 Select_WorldEffectContext의 결과를 확인한다. 이
			// 경우에는 false를 반환한다.
			if (!staged.Select_WorldEffectContext(worldContext))
			{
				m_Status = staged.Status();
				return false;
			}

			if ((std::ranges::find(staged.Props(), worldOccurrence, &EFFECT_COMPOSITION_MODEL_PROP::occurrenceId) ==
				 staged.Props().end()))
			{
				m_Status = "The selected Object anchor is no longer available in this saved Pattern.";
				return false;
			}
		}
		else if (sourceDocument && sourceDocument->SourceModelPreview)
		{
			if (!staged.Select_SourceEffect(*sourceDocument, worldContext))
			{
				m_Status = staged.Status();
				return false;
			}
		}
		else
		{
			if (!staged.Reload())
			{
				m_Status = staged.Status();
				return false;
			}

			const auto& document = staged.Get_Document();
			set<string> resources;

			for (const auto& resource : document.PresentationResources)
			{
				if (resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT && resource.strAssetId == assetId &&
					(resource.strResourceKind == "V1_EFFECT" || resource.strResourceKind == "V1_ELEMENT"))
				{
					resources.insert(resource.strResourceId);
				}
			}

			vector<string> candidates;

			// 판단 2. candidates에 넣을 값은 document.Patterns의 각 항목에서 가져온다.
			for (const auto& pattern : document.Patterns)
			{
				if (!pattern.strLoadError.empty())
				{
					continue;
				}

				// 판단 2-1. candidates에 넣을 값은 pattern.PresentationOccurrences의 각 항목에서 가져온다.
				for (const auto& occurrence : pattern.PresentationOccurrences)
				{
					if (resources.contains(occurrence.strResourceId))
					{
						candidates.push_back(pattern.strPatternId);
						break;
					}
				}
			}

			string selected = candidates.size() == 1u ? candidates.front() : string{};

			// 공유 이펙트는 특정 보스를 전제로 하지 않는다. 배치가 없거나
			// 대상이 모호하면 기존 Model View 선택을 명시적인 저작 기준으로 사용한다.
			if (selected.empty() && m_UseKouku && !m_Kouku.Selected_IsBundle() &&
				m_ExplicitKoukuPatternId == m_Kouku.Selected_Id() && !m_Kouku.Selected_Id().empty() &&
				m_Kouku.Actors().size() == 1u && m_Kouku.Actors().front().status.empty() && !m_Kouku.Rows().empty())
			{
				for (const auto& pattern : document.Patterns)
				{
					if (pattern.strPatternId == m_Kouku.Selected_Id() && pattern.strLoadError.empty())
					{
						selected = m_Kouku.Selected_Id();
						break;
					}
				}
			}

			// 판단 3. selected에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
			if (selected.empty())
			{
				m_Status =
					(candidates.empty() ? "This Kouku Effect has no connected boss pattern. "
										: "This shared Kouku Effect has several connected boss patterns. ") +
					string(
						"In Composition Resources > Animation > Advanced Model / Anchor Options, choose Pattern source > KoukuSaydon Patterns and select one boss pattern, then Play All.");
				return false;
			}

			if (!staged.Select_Pattern(selected))
			{
				m_Status = staged.Status();
				return false;
			}
		}

		if (staged.Actors().size() != 1u || !staged.Actors().front().status.empty() || staged.Rows().empty())
		{
			m_Status = "Kouku Effect has no valid saved model/animation target: " + staged.Status();
			return false;
		}
	}

	if (m_WorldEffectPreview)
	{
		auto pending = std::move(m_PendingWorldEffectPreview);

		Stop();
		m_PendingWorldEffectPreview = std::move(pending);
	}

	m_PendingKoukuEffectPreview = std::move(target);
	m_Status = m_ScenePreviewWorldRoot ? "Prepared Effect preview at the fixed World anchor."
									   : "Prepared Effect preview at the scene player's position and facing.";

	return true;
}

// m_WorldRoot 값을 인자 root에 기록한다. 입력 root와 VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE, owner를 CEffectPresentationService::Build_CueScalePolicyAnchor에 전달한다.
bool CEffectAuthoringSequencer::Resolve_Root(float4x4_t& root)
{
	if (m_ValtanEffectPreview)
	{
		float4x4_t owner;

		return CAnimationTargetService::Resolve_RootTransform(&owner) &&
			   CEffectPresentationService::Build_CueScalePolicyAnchor(
				   VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE,
				   {1.f, 1.f, 1.f},
				   owner,
				   root);
	}

	if (m_KoukuEffectPreview)
	{
		if (!m_KoukuEffectPreview->worldOccurrenceId.empty())
		{
			// 판단 1. CEffectV2Object::Resolve_TargetPivot도 root를 사용하므로 먼저 Resolve_WorldPropPivot의 결과를 확인한다. 이
			// 경우에는 false를 반환한다.
			if (!m_KoukuEffectPreview->model ||
				!m_KoukuEffectPreview->model->Resolve_WorldPropPivot(m_KoukuEffectPreview->worldOccurrenceId, root))
			{
				m_Status = "The selected saved Object is not active at this preview time: " +
						   m_KoukuEffectPreview->worldOccurrenceId;
				return false;
			}

			return true;
		}

		root = m_KoukuEffectPreview->playerRoot;
		return true;
	}

	if (m_UseKouku)
	{
		EFFECT_V2_TARGET target;
		EFFECT_V2_TARGET_VIEW view;

		if (!m_Kouku.Resolve_Target(m_AnchorMember, target, view) ||
			!CEffectV2Object::Resolve_TargetPivot(view, "", CEffectV2Object::PIVOT_ROTATION::TARGET_YAW, root))
		{
			m_Status = "Select an available model member for the Effect anchor.";
			return false;
		}

		return true;
	}

	if (m_ModelRoot && m_Panel && m_Panel->Is_PreviewActive())
	{
		if (CAnimationTargetService::Resolve_RootTransform(&root))
		{
			return true;
		}

		m_Status = "The selected preview model has no valid root transform.";
		return false;
	}

	root = m_WorldRoot;

	return true;
}

// 저장된 월드 앵커가 없으면 장면 플레이어의 현재 기준을 캡처한다. 지정 앵커가 다른 레벨에 속하면 실패하고 현재 레벨일 때만 root에 반환한다.
bool CEffectAuthoringSequencer::Resolve_ScenePreviewPlacement(float4x4_t& root)
{
	if (!m_ScenePreviewWorldRoot)
	{
		return Capture_ScenePlayerPreviewRoot(root, m_Status);
	}

	if (m_ScenePreviewWorldLevel != CGameInstance::Get().Get_CurrentLevelID())
	{
		m_Status = "The World anchor belongs to another Level. Pick or enter a position in this Level.";
		return false;
	}

	root = *m_ScenePreviewWorldRoot;

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Render_PreviewPlacementControls
// yawDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool CEffectAuthoringSequencer::Set_WorldPreviewPlacement(const float3_t& position, const float yawDegrees)
{
	// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
		std::abs(position.x) > 100000.f || std::abs(position.y) > 100000.f || std::abs(position.z) > 100000.f ||
		!std::isfinite(yawDegrees) || std::abs(yawDegrees) > 36000.f)
	{
		m_Status = "World placement requires finite positions within 100000 m and yaw within 36000 degrees.";
		return false;
	}

	float4x4_t staged;

	XMStoreFloat4x4(
		&staged,
		XMMatrixRotationY(XMConvertToRadians(yawDegrees)) * XMMatrixTranslation(position.x, position.y, position.z));
	m_ScenePreviewWorldRoot = staged;
	m_ScenePreviewWorldLevel = CGameInstance::Get().Get_CurrentLevelID();
	++m_PreviewPlacementRevision;
	m_PreviewPlacementPickPending = false;
	m_Interaction = true;
	m_Status = "World anchor selected. Play All replays here; Append keeps this position in the new occurrence.";

	return true;
}

// Validate_EffectPlacement에서 row를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool CEffectAuthoringSequencer::Resolve_RowPivot(const EFFECT_ROW& row, const float4x4_t& root, float4x4_t& pivot)
{
	if (!Validate_EffectPlacement(row))
	{
		return false;
	}

	matrix_t anchor = row.worldAnchor ? XMMatrixIdentity() : XMLoadFloat4x4(&root);

	if (row.anchorSlotId != "root")
	{
		float4x4_t modelRoot, boneWorld;

		if (!CAnimationTargetService::Resolve_RootTransform(&modelRoot) ||
			!CAnimationTargetService::Resolve_AnchorTransform(row.anchorSlotId.c_str(), &boneWorld))
		{
			m_Status = "The selected Effect bone/socket is unavailable.";
			return false;
		}

		vector_t determinant;
		const matrix_t inverse = XMMatrixInverse(&determinant, XMLoadFloat4x4(&modelRoot));

		// 판단 1. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
		if (!std::isfinite(XMVectorGetX(determinant)) || std::fabs(XMVectorGetX(determinant)) < 1e-12f)
		{
			m_Status = "The selected model root is singular.";
			return false;
		}

		anchor = XMLoadFloat4x4(&boneWorld) * inverse * anchor;
	}

	if (row.productScalePolicy)
	{
		EFFECT_TRANSFORM_DESC local;
		local.vPosition = row.offset;
		local.vRotationDegrees = row.rotation;
		local.vScale = row.scale;
		float4x4_t sampled;

		XMStoreFloat4x4(&sampled, anchor);

		// 판단 2. XMStoreFloat4x4도 sampled를 사용하므로 먼저 Build_CueScalePolicyRoot의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CEffectPresentationService::Build_CueScalePolicyRoot(
				local,
				*row.productScalePolicy,
				row.productWorldScale,
				sampled,
				pivot))
		{
			m_Status = "Effect scale policy rejected the current owner anchor.";
			return false;
		}

		return true;
	}

	if (row.productActionFacing)
	{
		EFFECT_TRANSFORM_DESC local;
		local.vPosition = row.offset;
		local.vRotationDegrees = row.rotation;
		local.vScale = row.scale;
		float4x4_t sampled;

		XMStoreFloat4x4(&sampled, anchor);
		return CAnimationEffectCueDocument::Try_ComposeRootTransform(
			local,
			sampled,
			EFFECT_ORIENTATION_POLICY::ACTION_FACING,
			row.productFacingDegrees,
			pivot);
	}

	XMStoreFloat4x4(
		&pivot,
		XMMatrixScaling(row.scale.x, row.scale.y, row.scale.z) *
			XMMatrixRotationRollPitchYaw(
				XMConvertToRadians(row.rotation.x),
				XMConvertToRadians(row.rotation.y),
				XMConvertToRadians(row.rotation.z)) *
			XMMatrixTranslation(row.offset.x, row.offset.y, row.offset.z) * anchor);

	return true;
}

// 인접 표본이 50 월드 단위보다 멀리 떨어지면 순간 이동 구간을 보간하지 않는다.
bool CEffectAuthoringSequencer::Record_PivotSample(EFFECT_ROW& row, float seconds, const float4x4_t& world)
{
	const float dx = world._41 - row.recordedRoot._41;
	const float dy = world._42 - row.recordedRoot._42;
	const float dz = world._43 - row.recordedRoot._43;
	const bool discontinuity = row.recordedAge >= 0.f && dx * dx + dy * dy + dz * dz > 2500.f;

	if (!row.history->Record(seconds, world, discontinuity, m_Status))
	{
		return false;
	}

	row.recordedAge = seconds;
	row.recordedRoot = world;

	return true;
}

bool CEffectAuthoringSequencer::Record_RowPivot(EFFECT_ROW& row, const float4x4_t& pivot, const float age)
{
	if (!row.history)
	{
		row.history = std::make_shared<EFFECT_V2_PIVOT_HISTORY>();
	}

	if (age < row.recordedAge)
	{
		return true;
	}

	const bool objectRoot = m_KoukuEffectPreview && !m_KoukuEffectPreview->worldOccurrenceId.empty();

	if (row.anchorSlotId == "root" && !objectRoot)
	{
		if (row.recordedAge < 0.f && age > 0.f && !Record_PivotSample(row, 0.f, pivot))
		{
			return false;
		}

		return Record_PivotSample(row, age, pivot);
	}

	// 본과 Object 피벗은 애니메이션에 따라 움직인다. 앞서 생성된 입자에 현재
	// 자세를 대입하지 않고 원본 기준점의 60 Hz 자세 샘플을 재사용한다.
	const bool ownsSequence = Has_ModelSequence() || m_KoukuEffectPreview.has_value();

	if (age > 0.f && row.recordedAge < 0.f && !ownsSequence)
	{
		m_Status = "Bone-anchor seek requires recorded history or a selected saved animation sequence.";
		return false;
	}

	bool moved = false, success = true;

	if (ownsSequence)
	{
		const auto first =
			row.recordedAge < 0.f ? 0u : static_cast<uint32_t>(std::floor(double(row.recordedAge) * 60.0)) + 1u;

		for (auto step = first; double(step) / 60.0 < double(age) - 0.000001; ++step)
		{
			const float seconds = static_cast<float>(double(step) / 60.0);

			if (seconds <= row.recordedAge)
			{
				continue;
			}

			moved = true;
			float4x4_t root, past;

			// 판단 1. Record_PivotSample도 row를 사용하므로 먼저 Resolve_RowPivot의 결과를 확인한다. 여기서 반복 또는 분기 처리를 마친다.
			if (!Sample_Model(Read_SourceTiming(row).Timeline_Milliseconds(seconds, MAX_SEQUENCE_MS)) ||
				!Resolve_Root(root) || !Resolve_RowPivot(row, root, past) || !Record_PivotSample(row, seconds, past))
			{
				success = false;
				break;
			}
		}
	}

	const auto failure = m_Status;

	if (moved && !Sample_Model(ClockMs()))
	{
		return false;
	}

	if (!success)
	{
		m_Status = failure;
		return false;
	}

	return Record_PivotSample(row, age, pivot);
}

static bool Is_SameBoneLetter(const unsigned char left, const unsigned char right)
{
	return std::tolower(left) == std::tolower(right);
}

// 부착 기준을 고르는 콤보에 root와 검색 조건에 맞는 모델 본을 표시한다. 선택하면 anchor를 바꾸고 변경 여부를 반환한다.
bool CEffectAuthoringSequencer::Render_AnchorChoice(const char* label, string& anchor)
{
	bool changed = false;

	if (ImGui::BeginCombo(label, anchor.c_str()))
	{
		ImGui::InputTextWithHint(
			"##BoneSearch",
			"Search hand / weapon / bone...",
			m_AnchorSearch.data(),
			m_AnchorSearch.size());

		// 판단 1. ‘root’에 선택 입력이 들어온 프레임에만 changed에 true 값을 저장한다.
		if (ImGui::Selectable("root", anchor == "root"))
		{
			anchor = "root";
			changed = true;
		}

		const auto model = CAnimationTargetService::Resolve_Model();
		const string_view query(m_AnchorSearch.data());

		if ((m_ModelRoot || !m_AnimationResourcePreviewRows.empty()) && !m_UseKouku && m_Panel &&
			m_Panel->Is_PreviewActive() && model)
		{
			for (const auto& bone : model->Get_BoneNames())
			{
				if (bone == "root")
				{
					continue;
				}

				if (!query.empty() &&
					std::search(bone.begin(), bone.end(), query.begin(), query.end(), Is_SameBoneLetter) == bone.end())
				{
					continue;
				}

				if (ImGui::Selectable(bone.c_str(), anchor == bone))
				{
					anchor = bone;
					changed = true;
				}
			}
		}

		ImGui::EndCombo();
	}

	return changed;
}

// Validate_Anchor에 row.anchorSlotId, m_ModelRoot, m_UseKouku를 인자로 전달한다.
bool CEffectAuthoringSequencer::Validate_EffectPlacement(const EFFECT_ROW& row)
{

	if (!Is_ValidAnchorVector(row.offset) || !Is_ValidAnchorVector(row.rotation) || !Is_ValidAnchorVector(row.scale) ||
		row.scale.x <= 0.f || row.scale.y <= 0.f || row.scale.z <= 0.f || row.scale.x > 1000.f ||
		row.scale.y > 1000.f || row.scale.z > 1000.f || (row.worldAnchor && row.anchorSlotId != "root"))
	{
		m_Status = "Group placement needs finite coordinates, positive scale and a matching anchor.";
		return false;
	}

	// 판단 1. row.productSourcePlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(row.productSourcePlayRate) || row.productSourcePlayRate <= 0.f ||
		row.productSourcePlayRate > 1000.f || row.productSourceOffsetMs > MAX_SEQUENCE_MS ||
		(row.productScalePolicy &&
		 (*row.productScalePolicy >= VALTAN_PATTERN_EFFECT_SCALE_POLICY::END ||
		  !Is_ValidAnchorVector(row.productWorldScale) || row.productWorldScale.x <= 0.f ||
		  row.productWorldScale.y <= 0.f || row.productWorldScale.z <= 0.f || row.productWorldScale.x > 1000.f ||
		  row.productWorldScale.y > 1000.f || row.productWorldScale.z > 1000.f)))
	{
		m_Status = "Effect source clock or world scale policy is invalid.";
		return false;
	}

	return row.worldAnchor || Validate_Anchor(row.anchorSlotId, m_ModelRoot, m_UseKouku);
}

// 호출 위치 · CEffectAuthoringSequencer::Stage_CharacterAction
// anchor가 "root"이면 true로 대응한다.
bool CEffectAuthoringSequencer::Validate_Anchor(const string& anchor, const bool modelRoot, const bool useKouku)
{
	if (anchor == "root")
	{
		return true;
	}

	float4x4_t world;

	if (anchor.empty() || anchor.size() > 128u || !modelRoot || useKouku || !m_Panel || !m_Panel->Is_PreviewActive() ||
		!CAnimationTargetService::Resolve_AnchorTransform(anchor.c_str(), &world))
	{
		m_Status =
			"Named Effect anchor '" + anchor + "' requires its loaded character bone/socket and Model root mode.";
		return false;
	}

	return true;
}

bool CEffectAuthoringSequencer::Stage_Row(EFFECT_ROW& row, const float4x4_t& root)
{
	if (!row.key.Is_Valid() || !row.durationMs || row.durationMs > MAX_SEQUENCE_MS ||
		row.startMs > MAX_SEQUENCE_MS - row.durationMs)
	{
		m_Status = "Invalid Effect resource or occurrence timing.";
		return false;
	}

	if (!Validate_EffectPlacement(row))
	{
		return false;
	}

	if (!row.previewElementIds.empty() &&
		(row.key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT || row.startMs != 0u))
	{
		m_Status = "Element preview requires a V1 document at its original time origin.";
		return false;
	}

	if (row.screenPost && row.key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V2_LEAF)
	{
		m_Status = "Screen Post tracks require a saved Screen Post leaf.";
		return false;
	}

	if (row.muted)
	{
		return true;
	}

	if (row.key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
	{
		// Create Effect 직후의 빈 문서는 정상 저작 상태다. 첫 Element가 생기면 같은 row를 재준비한다.
		if (row.draftDocument)
		{
			EFFECT_DOCUMENT_DESC document;

			// 판단 1. CEffectDocumentCodec::Validate도 document를 사용하므로 먼저 Resolve_AuthoringOccurrenceDocument의 결과를
			// 확인한다. 이 경우에는 false를 반환한다.
			if (!m_pEffectTool || !m_pEffectTool->Resolve_AuthoringOccurrenceDocument(row.key, document, m_Status))
			{
				return false;
			}

			if (!CEffectDocumentCodec::Validate(document, m_Status))
			{
				return false;
			}

			string drawableError;

			if (!CEffectDocumentCodec::Validate_Drawable(document, drawableError))
			{
				return true;
			}
		}

		// 판단 2. m_pEffectTool의 멤버 Create_AuthoringOccurrence에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!m_pEffectTool)
		{
			m_Status = "Effect document playback owner is unavailable.";
			return false;
		}

		m_Status.clear();

		if (!m_pEffectTool->Create_AuthoringOccurrence(
				row.key,
				row.previewElementIds,
				root,
				row.v1,
				row.previewStartMs,
				row.durationMs,
				m_Status) ||
			!row.v1)
		{
			if (m_Status.empty())
			{
				m_Status = "Effect playback could not stage document: " + row.key.strStableId;
			}

			Release_Row(row);
			return false;
		}

		if (row.bloomIntensityOverride && !row.v1->Set_BloomIntensity(*row.bloomIntensityOverride, m_Status))
		{
			Release_Row(row);
			return false;
		}

		if (row.productNaturalDuration)
		{
			const double duration = std::ceil(
				(static_cast<double>(row.v1->Get_PreviewDurationSeconds()) * 1000.0 - row.productSourceOffsetMs) /
				row.productSourcePlayRate);

			// 판단 3. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(duration) || duration < 1.0 || duration > MAX_SEQUENCE_MS ||
				row.startMs > MAX_SEQUENCE_MS - duration)
			{
				m_Status = "Product cue has no valid Effect owner duration.";
				Release_Row(row);
				return false;
			}

			row.durationMs = static_cast<uint32_t>(duration);
		}

		if (row.productStopDuration)
		{
			row.durationMs = *row.productStopDuration;
		}

		// 판단 4. Play·Refresh 때 팩터리도 선택한 요소의 잔여 시간을 다시
		// 계산한다. 그 뒤 이 임시 대상의 제한된 원본 주기만 다시 적용한다.
		if (m_KoukuEffectPreview && m_KoukuEffectPreview->assetId == row.key.strStableId &&
			m_KoukuEffectPreview->previewDurationMs)
		{
			row.durationMs = *m_KoukuEffectPreview->previewDurationMs;

			if (m_KoukuEffectPreview->loopEffectToDuration)
			{
				if (row.v1->Has_InfiniteSourceEmitters())
				{
					if (!row.v1->Set_SourceLoopEndSeconds(static_cast<float>(row.durationMs) * .001f, m_Status))
					{
						Release_Row(row);
						return false;
					}
				}
				else
				{
					// 판단 4-1. Composition 재생과 같이 유한한 원본은 본래
					// 속도로 반복하고 소유자·본의 재생 시계는 계속 진행한다.
					if (!row.playback.Set_LoopDuration(row.v1->Get_PreviewDurationSeconds()))
					{
						m_Status = "Finite Effect loop needs a valid source duration.";
						Release_Row(row);
						return false;
					}
				}
			}
		}

		if (!row.previewElementIds.empty() &&
			(!row.durationMs || row.durationMs > MAX_SEQUENCE_MS || row.previewStartMs >= row.durationMs))
		{
			m_Status = "The selected elements have no valid preview window.";
			Release_Row(row);
			return false;
		}

		row.v1->Set_Playing(false);
		row.v1->Set_Visible(false);
		return true;
	}

	// 판단 5. row.snapshot의 멤버 Is_Ready에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!row.snapshot && !Load_SequenceSnapshot(row))
	{
		return false;
	}

	if (!row.snapshot || !row.snapshot->Is_Ready())
	{
		m_Status = "Effect resource snapshot is unavailable.";
		return false;
	}

	if (row.screenPost)
	{
		const auto* document = row.snapshot->Find_Document(row.key.strStableId);

		if (!document || document->eType != EFFECT_V2_TYPE::SCREEN_POST)
		{
			m_Status = "The selected Screen Post resource has a different Effect type.";
			return false;
		}
	}

	EFFECT_V2_GROUP leafGroup;
	const EFFECT_V2_GROUP* group = nullptr;

	if (row.key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V2_GROUP)
	{
		group = row.snapshot->Find_Group(row.key.strStableId);
	}
	else if (row.snapshot->Find_Document(row.key.strStableId))
	{
		leafGroup.strGroupId = "effect.sequencer.preview";
		auto& child = leafGroup.Children.emplace_back();
		child.strChildId = "effect.sequencer.preview.child";
		child.strResourceId = child.strEffectId = row.key.strStableId;
		group = &leafGroup;
	}

	if (!group)
	{
		m_Status = "Typed Effect snapshot does not contain " + row.key.strStableId;
		return false;
	}

	if (!CEffectV2Runtime::Prewarm_Group(*group, row.snapshot, m_Device, m_Context))
	{
		m_Status = CEffectV2Runtime::Last_Error();
		return false;
	}

	return true;
}

bool CEffectAuthoringSequencer::Sample_Row(EFFECT_ROW& row, const float4x4_t& root)
{
	const bool visible = !row.muted && CTimeline_Playback::Is_Active(m_ClockMs, row.startMs, row.durationMs);

	if (!visible)
	{
		if (row.v1)
		{
			row.v1->Set_Visible(false);
		}

		if (row.v2)
		{
			CEffectV2Runtime::Stop_Group(row.v2);
			row.v2 = 0u;
		}

		return true;
	}

	float4x4_t pivot;

	if (row.productSnapshot)
	{
		if (!row.productSpawnPivot)
		{
			float4x4_t spawnRoot, spawnPivot;

			// 판단 1. Resolve_RowPivot도 row를 사용하므로 먼저 Resolve_RowPivot의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!Sample_Model(row.startMs) || !Resolve_Root(spawnRoot) || !Resolve_RowPivot(row, spawnRoot, spawnPivot))
			{
				Sample_Model(ClockMs());
				return false;
			}

			row.productSpawnPivot = spawnPivot;
			row.productSpawnOwner = spawnRoot;

			if (!Sample_Model(ClockMs()))
			{
				return false;
			}
		}

		pivot = *row.productSpawnPivot;
	}
	else if (!Resolve_RowPivot(row, root, pivot))
	{
		return false;
	}

	const float age = Read_SourceTiming(row).Source_Seconds(m_ClockMs);

	if (row.productSnapshot)
	{
		if (!row.history)
		{
			row.history = std::make_shared<EFFECT_V2_PIVOT_HISTORY>();
		}

		if (row.recordedAge < 0.f && !row.history->Record(0.f, pivot, false, m_Status))
		{
			return false;
		}

		if (age >= row.recordedAge && !row.history->Record(age, pivot, false, m_Status))
		{
			return false;
		}

		row.recordedAge = (std::max)(age, row.recordedAge);
	}
	else if (!Record_RowPivot(row, pivot, age))
	{
		return false;
	}

	// 판단 2. EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT 상태에 들어온 경우의 동작은 XMStoreFloat4x4 호출로 처리한다.
	if (row.key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT)
	{
		if (!row.v1 && !Stage_Row(row, pivot))
		{
			return false;
		}

		if (row.draftDocument && !row.v1)
		{
			return true;
		}

		// SourceRecipe 소켓은 소유자 기준 절대 부착 위치를
		// 유지한다. 사용자가 지정한 occurrence 본은 자유·루트 요소에만
		// 적용해 원본 소켓의 월드 변환에 본이 두 번 곱해지지 않게 한다.
		float4x4_t sourceOwner;

		XMStoreFloat4x4(
			&sourceOwner,
			XMMatrixTranslation(row.offset.x, row.offset.y, row.offset.z) *
				XMLoadFloat4x4(row.productSpawnOwner ? &*row.productSpawnOwner : &root));

		if (!Record_V1Anchors(row, sourceOwner, age))
		{
			return false;
		}

		return row.playback.Sample_V1(*row.v1, age, row.key.strStableId, row.history, row.anchorHistory, m_Status);
	}

	if (!row.v2)
	{
		// 판단 3. row.snapshot의 멤버 Find_Group에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!row.snapshot && !Stage_Row(row, pivot))
		{
			return false;
		}

		const auto playback = CEffect_TimelinePlayback::Make_V2Playback(pivot, age, row.history);
		row.v2 = row.key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V2_GROUP
					 ? CEffectV2Runtime::Play_Group(
						   *row.snapshot->Find_Group(row.key.strStableId),
						   row.snapshot,
						   playback,
						   m_Device,
						   m_Context)
					 : CEffectV2Runtime::Play_Leaf(row.key.strStableId, row.snapshot, playback, m_Device, m_Context);

		if (!row.v2)
		{
			m_Status = CEffectV2Runtime::Last_Error();
			return false;
		}
	}

	const bool sampled = CEffectV2Runtime::Sample_Group(row.v2, age, true, m_Device, m_Context);
	string error;

	if (CEffectV2Runtime::Consume_GroupFailure(row.v2, error) || !sampled)
	{
		m_Status = error.empty() ? CEffectV2Runtime::Last_Error() : error;
		return false;
	}

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Sample_Row
bool CEffectAuthoringSequencer::Record_V1Anchors(EFFECT_ROW& row, const float4x4_t& pivot, const float age)
{
	// 판단 1. m_pEffectTool의 멤버 Resolve_AuthoringSourceAnchors에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pEffectTool)
	{
		m_Status = "V1 source-anchor provider is unavailable.";
		return false;
	}

	unordered_map<string, float4x4_t> current;

	if (!m_pEffectTool->Resolve_AuthoringSourceAnchors(row.v1, pivot, Uses_KoukuSourceModel(), age, current, m_Status))
	{
		return false;
	}

	if (current.empty())
	{
		if (row.anchorHistory && !row.anchorHistory->slots.empty())
		{
			m_Status = "V1 source anchor slots changed during playback; refresh the Effect snapshot.";
			return false;
		}

		row.v1->Set_SourceAnchorWorlds(current);
		return true;
	}

	if (!row.anchorHistory)
	{
		row.anchorHistory = std::make_shared<V1_ANCHOR_HISTORY>();
	}

	auto& history = *row.anchorHistory;

	if (age >= history.recordedAge)
	{
		// 기존 V1 시뮬레이션과 같은 60 Hz 단계로 과거 샘플을
		// 채운다. 저장된 모델 클립의 해당 시점을 샘플한 뒤 커서를 복원해
		// 과거 입자 생성에 현재 손 자세가 들어가지 않게 한다.
		const bool needsPast = age > 0.f && history.recordedAge < 0.f;
		const bool ownsSequence = Has_ModelSequence() || m_KoukuEffectPreview.has_value();

		if (needsPast && !ownsSequence)
		{
			m_Status =
				"Source-anchor seek requires recorded pose history or a selected saved model animation sequence.";
			return false;
		}

		bool movedModel = false, success = true;

		if (ownsSequence)
		{
			const auto first = history.recordedAge < 0.f
								   ? 0u
								   : static_cast<uint32_t>(std::floor(double(history.recordedAge) * 60.0)) + 1u;

			for (auto step = first; double(step) / 60.0 < double(age) - 0.000001; ++step)
			{
				const float seconds = static_cast<float>(double(step) / 60.0);

				if (seconds <= history.recordedAge)
				{
					continue;
				}

				movedModel = true;

				if (!Sample_Model(Read_SourceTiming(row).Timeline_Milliseconds(seconds, MAX_SEQUENCE_MS)))
				{
					success = false;
					break;
				}

				float4x4_t owner, historicalPivot;

				// 판단 2. XMLoadFloat4x4도 owner를 사용하므로 먼저 Resolve_Root의 결과를 확인한다. 여기서 반복 또는 분기 처리를 마친다.
				if (!Resolve_Root(owner) ||
					!Sample_Camera(Read_SourceTiming(row).Timeline_Milliseconds(seconds, MAX_SEQUENCE_MS), owner))
				{
					success = false;
					break;
				}

				XMStoreFloat4x4(
					&historicalPivot,
					XMMatrixTranslation(row.offset.x, row.offset.y, row.offset.z) * XMLoadFloat4x4(&owner));
				unordered_map<string, float4x4_t> worlds;

				if (!m_pEffectTool->Resolve_AuthoringSourceAnchors(
						row.v1,
						historicalPivot,
						Uses_KoukuSourceModel(),
						seconds,
						worlds,
						m_Status) ||
					!history.Record(seconds, worlds, m_Status))
				{
					success = false;
					break;
				}
			}
		}

		const auto failure = m_Status;

		if (movedModel)
		{
			float4x4_t currentRoot;

			if (!Sample_Model(ClockMs()) || !Resolve_Root(currentRoot) || !Sample_Camera(ClockMs(), currentRoot))
			{
				return false;
			}
		}

		if (!success)
		{
			m_Status = failure;
			return false;
		}

		if (!history.Record(age, current, m_Status))
		{
			return false;
		}
	}

	unordered_map<string, float4x4_t> sampled;

	for (const auto& [slot, values] : history.slots)
	{
		float4x4_t world;

		if (!values.Sample(age, world, m_Status))
		{
			return false;
		}

		sampled.emplace(slot, world);
	}

	row.v1->Set_SourceAnchorWorlds(std::move(sampled));

	return true;
}

void CEffectAuthoringSequencer::Release_Row(EFFECT_ROW& row)
{
	if (row.v2)
	{
		CEffectV2Runtime::Stop_Group(row.v2);
	}

	row.v2 = 0u;
	// 판단 1. 편집 행을 놓을 때 반복 길이와 직전 표본을 같이 폐기한다.
	row.playback = {};

	if (row.v1)
	{
		row.v1->Set_Playing(false);
		row.v1->Set_Visible(false);

		if (m_pEffectTool)
		{
			m_pEffectTool->Release_AuthoringOccurrence(row.v1);
		}

		row.v1.reset();
	}
}

// 호출 위치 · CEffectAuthoringSequencer::Begin_Model
bool CEffectAuthoringSequencer::Apply_CharacterPreviewStance(const uint32_t skillId)
{
	const auto* skill = CPlayerSkillCatalog::Find_ById(skillId);

	// 판단 1. skill의 멤버 eCharacterClass에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!skill || skill->eRequiredStance == LostArk::Shared::PLAYER_STANCE_ID::NONE)
	{
		return true;
	}

	const auto character = CAnimationTargetService::Resolve_Character();

	if (!m_Panel || !m_Panel->Is_PreviewActive() || !character || !character->Get_Spec() ||
		character == CAnimationTargetService::Resolve_SceneCharacter() ||
		character->Get_BodyModel() != CAnimationTargetService::Resolve_Model() ||
		character->Get_Spec()->eCharacterClass != skill->eCharacterClass)
	{
		m_Status = "Skill stance requires its admitted Character preview.";
		return false;
	}

	if (m_StancePreviewCharacter.lock() != character)
	{
		Restore_CharacterPreviewStance();

		if (!character->Try_Get_PresentationStance(m_PreviousPreviewStance))
		{
			m_Status = "The Character preview has no restorable stance.";
			return false;
		}

		m_StancePreviewCharacter = character;
	}

	// 편집기 복제본에만 바인딩한다. 실제 플레이어의 스탠스는 서버 상태를 유지한다.
	character->Apply_NetworkStance(skill->eRequiredStance);

	return true;
}

// LostArk::Shared::PLAYER_STANCE_ID::NONE 값을 m_PreviousPreviewStance에 기록한다. m_StancePreviewCharacter에 lock를 전달한다.
void CEffectAuthoringSequencer::Restore_CharacterPreviewStance()
{
	// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
	if (const auto character = m_StancePreviewCharacter.lock())
	{
		character->Apply_NetworkStance(m_PreviousPreviewStance);
	}

	m_StancePreviewCharacter.reset();
	m_PreviousPreviewStance = LostArk::Shared::PLAYER_STANCE_ID::NONE;
}

// 월드 이펙트 미리보기가 있으면 해당 지속 시간을 쓰고 그 밖에는 계산한 타임라인 길이를 허용 범위로 제한한다.
uint32_t CEffectAuthoringSequencer::DurationMs() const
{
	// 판단 1. 월드 미리보기처럼 이미 길이가 확정된 자료는 그 자체의 시간을 사용한다. 여러 트랙을 조합하는 편집에서는 각 행의 끝 시각을 비교해 시퀀스의 종료를 정한다.
	if (m_WorldEffectPreview)
	{
		return m_WorldEffectPreview->durationMs;
	}

	if (Is_ElementPreview())
	{
		return (std::clamp)(m_Transient->durationMs, 1u, MAX_SEQUENCE_MS);
	}

	if (m_ValtanEffectPreview)
	{
		uint32_t end = 1u;

		for (const auto& row : m_ValtanEffectPreview->clips)
		{
			end = (std::max)(end, row.startMs + row.durationMs);
		}

		if (m_Transient)
		{
			end = (std::max)(end, m_Transient->startMs + m_Transient->durationMs);
		}

		return (std::clamp)(end, 1u, MAX_SEQUENCE_MS);
	}

	uint32_t result = !m_KoukuEffectPreview && m_UseKouku ? m_Kouku.DurationMs() : 0u;

	if (const auto* sequence = Selected_Sequence();
		!m_KoukuEffectPreview && !m_UseKouku && !m_CustomAnimation && sequence)
	{
		result = sequence->durationMs;
	}

	if (!m_KoukuEffectPreview && m_CustomAnimation)
	{
		for (const auto& row : m_AnimationRows)
		{
			result = (std::max)(result, row.startMs + row.durationMs);
		}
	}

	for (const auto& row : m_TransientAnimationRows)
	{
		result = (std::max)(result, row.startMs + row.durationMs);
	}

	if (!m_Transient)
	{
		for (const auto& row : m_Sounds)
		{
			result = (std::max)(result, row.startMs + row.durationMs);
		}

		for (const auto& row : m_Colliders)
		{
			result = (std::max)(result, row.startMs + row.durationMs);
		}
	}

	if (m_Transient)
	{
		result = (std::max)(result, m_Transient->startMs + m_Transient->durationMs);
	}
	else
	{
		for (const auto& row : m_Effects)
		{
			result = (std::max)(result, row.startMs + row.durationMs);
		}
	}

	const auto& cameras = m_Transient ? m_TransientCameraRows : m_CameraRows;

	for (const auto& row : cameras)
	{
		result = (std::max)(result, row.startMs + row.cue.iDurationMs);
	}

	return (std::clamp)(result, 1u, MAX_SEQUENCE_MS);
}

// 호출 위치 · CEffectAuthoringSequencer::DurationMs
// m_Sequences에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const CEffectAuthoringSequencer::MODEL_SEQUENCE* CEffectAuthoringSequencer::Selected_Sequence() const
{
	const auto found = Find_TimelineRow(m_Sequences, m_SelectedSequence);

	return found == m_Sequences.end() ? nullptr : &*found;
}

// 화면의 “Reload saved Patterns” 항목의 입력 분기에서 m_Kouku.Reload를 호출해 편집 명령을 적용한다.
void CEffectAuthoringSequencer::Draw_KoukuInventory()
{
	// 판단 1. ‘Reload saved Patterns’에 선택 입력이 들어온 프레임에만 m_Kouku.Reload을 호출한다.
	if (ImGui::Button("Reload saved Patterns##EffectSequencer"))
	{
		m_Kouku.Reload();
	}

	if (!m_Kouku.Is_Loaded())
	{
		ImGui::TextWrapped("Reload saved Patterns to list their complete animation order.");
		return;
	}

	const auto& document = m_Kouku.Get_Document();
	set<string> members;

	for (const auto& bundle : document.Bundles)
	{
		for (const auto& member : bundle.Members)
		{
			members.insert(member.strPatternId);
		}
	}

	for (const char* gate : {"GATE1", "GATE2", "GATE3"})
	{
		if (ImGui::TreeNode(gate))
		{
			set<string> shownBundles;

			for (const auto& folder : document.Folders)
			{
				// 판단 2. 이번 순회의 ID 기준은 gate이다. folder.strGateId 값이 다르면 이 항목을 건너뛴다.
				if (folder.strGateId != gate)
				{
					continue;
				}

				ImGui::PushID(folder.strFolderId.c_str());

				if (ImGui::TreeNodeEx(
						"Folder",
						ImGuiTreeNodeFlags_None,
						"%s",
						Label(folder.strDisplayName, folder.strFolderId)))
				{
					for (const auto& bundle : document.Bundles)
					{
						if (bundle.strGateId == gate && bundle.strFolderId == folder.strFolderId &&
							shownBundles.insert(bundle.strBundleId).second)
						{
							Render_InventoryBundle(bundle);
						}
					}

					for (const auto& pattern : document.Patterns)
					{
						if (pattern.strGateId == gate && pattern.strFolderId == folder.strFolderId)
						{
							Render_InventoryPattern(pattern);
						}
					}

					ImGui::TreePop();
				}
				else
				{
					for (const auto& bundle : document.Bundles)
					{
						if (bundle.strGateId == gate && bundle.strFolderId == folder.strFolderId)
						{
							shownBundles.insert(bundle.strBundleId);
						}
					}
				}

				ImGui::PopID();
			}

			for (const auto& bundle : document.Bundles)
			{
				if (bundle.strGateId == gate && !shownBundles.contains(bundle.strBundleId))
				{
					ImGui::TextWrapped("Saved folder unavailable: %s", bundle.strFolderId.c_str());
					Render_InventoryBundle(bundle);
				}
			}

			for (const auto& pattern : document.Patterns)
			{
				if (pattern.strGateId != gate || members.contains(pattern.strPatternId))
				{
					continue;
				}

				bool parented = false;

				for (const auto& folder : document.Folders)
				{
					if (folder.strFolderId == pattern.strFolderId && folder.strGateId == gate)
					{
						parented = true;
						break;
					}
				}

				if (parented)
				{
					continue;
				}

				if (!pattern.strFolderId.empty())
				{
					ImGui::TextWrapped("Saved folder unavailable: %s", pattern.strFolderId.c_str());
				}

				Render_InventoryPattern(pattern);
			}

			ImGui::TreePop();
		}
	}

	ImGui::TextWrapped("%s", m_Kouku.Status().c_str());

	if (ImGui::BeginCombo("Effect anchor member", m_AnchorMember.empty() ? "Select member" : m_AnchorMember.c_str()))
	{
		for (const auto& actor : m_Kouku.Actors())
		{
			ImGui::PushID(actor.memberId.c_str());

			const string label = string(Label(actor.displayName, actor.patternId)) + "##AnchorMember";

			if (ImGui::Selectable(label.c_str(), actor.memberId == m_AnchorMember))
			{
				TIMELINE_EDIT edit(*this);

				Stop();
				m_AnchorMember = actor.memberId;
				m_Dirty = true;
			}

			ImGui::PopID();
		}

		ImGui::EndCombo();
	}
}

// text를 JSON 값 parsed으로 해석한다. 해석 오류는 m_Status에 전달한다.
bool CEffectAuthoringSequencer::Save_Sequence()
{
	if (Has_EffectTimelineSourceError())
	{
		m_Status = m_EditorTimelineSourceError;
		return false;
	}

	if (!m_AnimationResourcePreviewRows.empty() || !m_CameraResourcePreviewRows.empty())
	{
		m_Status = "Resource preview is temporary. Stop it or Append before saving the sequence.";
		return false;
	}

	if (!Ensure_RecoveryCameraSaved(m_Status))
	{
		return false;
	}

	if (m_Transient)
	{
		m_Status = m_Transient->previewElementIds.empty()
					   ? "Append the preview and camera rows before saving the sequence."
					   : "Element preview is temporary. Stop it before saving the existing sequence.";
		return false;
	}

	if (!Validate_CameraRows(m_CameraRows))
	{
		return false;
	}

	if ((m_CustomAnimation && m_UseKouku) || (!m_CustomAnimation && !m_AnimationRows.empty()))
	{
		m_Status = "Custom Animation rows need their single model sequence owner.";
		return false;
	}

	if (m_CustomAnimation &&
		(m_AssetName != CAnimationTargetService::Resolve_AssetName() || !m_Panel || !m_Panel->Is_PreviewActive()))
	{
		m_Status = "Restore the custom Animation draft's model before saving its source windows.";
		return false;
	}

	if (!Validate_AnimationRows(m_AnimationRows) || !Validate_SoundRows(m_Sounds) ||
		!Validate_ColliderRows(m_Colliders))
	{
		return false;
	}

	for (const auto& row : m_Colliders)
	{
		if (!Validate_Anchor(row.anchorSlotId, m_ModelRoot, m_UseKouku))
		{
			return false;
		}
	}

	const string id = m_SequenceId;

	if (!CEffectV2Document::Is_ValidEffectId(id) || id.size() >= sizeof(m_SequenceId))
	{
		m_Status = "Use a stable sequence ID containing letters, digits, dots, underscores or hyphens.";
		return false;
	}

	std::filesystem::path path;

	// 판단 1. CEffectSequenceDataParser::Read_File도 path를 사용하므로 먼저 Resolve_Path의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!CEffectSequenceDataParser::Resolve_Path(id, path, m_Status))
	{
		return false;
	}

	string current;
	bool exists = false;

	if (!CEffectSequenceDataParser::Read_File(path, current, exists, m_Status))
	{
		return false;
	}

	if ((id == m_PersistedSequenceId && (exists != m_SequenceExisted || (exists && current != m_SequenceBaseline))) ||
		(id != m_PersistedSequenceId && exists))
	{
		m_Status =
			"Sequence file changed or already exists. Load it before replacing it; the current timeline is preserved.";
		return false;
	}

	// 판단 2. m_WorldRoot._41가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(m_WorldRoot._41) || !std::isfinite(m_WorldRoot._42) || !std::isfinite(m_WorldRoot._43) ||
		std::abs(m_WorldRoot._41) > 100000.f || std::abs(m_WorldRoot._42) > 100000.f ||
		std::abs(m_WorldRoot._43) > 100000.f || (m_UseKouku && m_Kouku.Selected_Id().empty()))
	{
		m_Status = "Select a saved model Pattern/Bundle and use finite world coordinates within 100000 m.";
		return false;
	}

	if (!Validate_Anchor(m_DefaultAnchorSlotId, m_ModelRoot, m_UseKouku))
	{
		return false;
	}

	set<string> ids;

	for (const auto& row : m_Effects)
	{
		if (row.draftDocument)
		{
			EFFECT_DOCUMENT_DESC saved;
			const auto effectPath = CEffectCatalog::Get_DirectAuthoredPath(row.key.strStableId);
			string error;

			if (!CEffectDocumentCodec::Load(effectPath, saved, error) ||
				saved.strEffectAssetId != row.key.strStableId || !CEffectDocumentCodec::Validate_Drawable(saved, error))
			{
				m_Status =
					"Save the created Effect with drawable Elements before saving its sequence: " + row.key.strStableId;
				return false;
			}
		}

		if (!Validate_EffectPlacement(row))
		{
			return false;
		}

		if (!row.key.Is_Valid() || (row.screenPost && row.key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V2_LEAF) ||
			!ids.insert(row.id).second || !CEffectV2Document::Is_ValidEffectId(row.id) || !row.durationMs ||
			row.durationMs > MAX_SEQUENCE_MS || row.startMs > MAX_SEQUENCE_MS - row.durationMs ||
			!std::isfinite(row.offset.x) || !std::isfinite(row.offset.y) || !std::isfinite(row.offset.z) ||
			std::abs(row.offset.x) > 100000.f || std::abs(row.offset.y) > 100000.f || std::abs(row.offset.z) > 100000.f)
		{
			m_Status = "Sequence contains an invalid Effect occurrence.";
			return false;
		}
	}

	const auto text = Serialize_Sequence();
	DATA_JSON_VALUE parsed;

	if (text.size() > 1024u * 1024u)
	{
		m_Status = "Sequence exceeds the 1 MiB authoring limit; the saved file is preserved.";
		return false;
	}

	if (!CDataJson::Parse(text, parsed, m_Status))
	{
		return false;
	}

	if (!CEffectV2Document::Write_AtomicFile(path, text, m_Status))
	{
		return false;
	}

	m_SequenceBaseline = text;
	m_CleanTimelineDocument = text;
	m_SequenceExisted = true;
	m_PersistedSequenceId = id;
	m_Dirty = false;
	m_Status = "Saved sequence timing and stable references. Effect assets were not changed.";

	return true;
}

// 호출 위치 · CEffectAuthoringSequencer::Open_CharacterModelSequence
bool CEffectAuthoringSequencer::Load_Sequence(const bool discard)
{
	if (!Ensure_RecoveryCameraSaved(m_Status))
	{
		return false;
	}

	if (m_Dirty && !discard)
	{
		m_Status = "Save the current timeline or use Revert sequence to discard its edits.";
		return false;
	}

	const string id = m_SequenceId;

	if (!CEffectV2Document::Is_ValidEffectId(id))
	{
		m_Status = "Invalid sequence ID.";
		return false;
	}

	std::filesystem::path path;

	// 판단 1. CEffectSequenceDataParser::Read_File도 path를 사용하므로 먼저 Resolve_Path의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!CEffectSequenceDataParser::Resolve_Path(id, path, m_Status))
	{
		return false;
	}

	string text;
	bool exists = false;

	if (!CEffectSequenceDataParser::Read_File(path, text, exists, m_Status))
	{
		return false;
	}

	if (!exists)
	{
		m_Status = "Saved sequence does not exist. The current timeline is preserved.";
		return false;
	}

	DATA_JSON_VALUE root;
	string schema, storedId, kind, asset, sequenceId, anchor;
	uint32_t version = 0u;

	if (!CDataJson::Parse(text, root, m_Status) || !CEffectSequenceDataParser::Read_Text(root, "schema", schema) ||
		schema != "lostark.effect-authoring-sequence" ||
		!CEffectSequenceDataParser::Read_Unsigned(root, "formatVersion", version, 4u) || version < 1u ||
		!CEffectSequenceDataParser::Read_Text(root, "sequenceId", storedId) || storedId != id)
	{
		m_Status = "Invalid Effect sequence header; current timeline preserved.";
		return false;
	}

	const auto* model = root.Find("model");
	const auto* effects = root.Find("effects");
	float3_t world;

	// 판단 2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!model || !model->Is_Object() || !CEffectSequenceDataParser::Read_Text(*model, "kind", kind) ||
		!CEffectSequenceDataParser::Read_Text(*model, "assetName", asset) ||
		!CEffectSequenceDataParser::Read_Text(*model, "sequenceId", sequenceId) ||
		!CEffectSequenceDataParser::Read_Text(*model, "anchorMemberId", anchor) ||
		(kind != "MODEL_SEQUENCE" && kind != "KOUKU_PATTERN" && kind != "KOUKU_BUNDLE" && kind != "KOUKU_EFFECT") ||
		!CEffectSequenceDataParser::Read_Vector(root, "worldPosition", world) || !effects || !effects->Is_Array() ||
		effects->Get_Array().size() > MAX_TRACK_ROWS)
	{
		m_Status = "Invalid Effect sequence model or occurrence list; current timeline preserved.";
		return false;
	}

	bool modelRoot = true;

	if (const auto* mode = root.Find("anchorMode"))
	{
		// 판단 3. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 mode의 JSON 형식을 먼저 확인한다.
		if (!mode->Is_String() || (mode->Get_String() != "MODEL_ROOT" && mode->Get_String() != "WORLD"))
		{
			m_Status = "Invalid saved Effect anchor mode; current timeline preserved.";
			return false;
		}

		modelRoot = mode->Get_String() == "MODEL_ROOT";
	}

	vector<CAMERA_ROW> cameras;

	if (!Parse_CameraRows(root, version >= 3u, cameras))
	{
		return false;
	}

	CEffectRecoveryCamera::Restore_AuthoringProvenance(cameras, m_CameraRows);
	vector<CLIP> animations;
	vector<SOUND_ROW> sounds;
	vector<COLLIDER_ROW> colliders;
	bool customAnimation = false;

	if (!Parse_AdditionalRows(root, version, animations, customAnimation, sounds, colliders))
	{
		return false;
	}

	if (customAnimation && kind != "MODEL_SEQUENCE")
	{
		m_Status = "Custom Animation rows require a single model owner; current timeline preserved.";
		return false;
	}

	for (const auto& row : colliders)
	{
		if (!Validate_Anchor(row.anchorSlotId, modelRoot, kind != "MODEL_SEQUENCE"))
		{
			return false;
		}

		if (row.anchorSlotId != "root" && asset != CAnimationTargetService::Resolve_AssetName())
		{
			m_Status = "Load the saved character before resolving its Collider bones; current timeline preserved.";
			return false;
		}
	}

	vector<EFFECT_ROW> staged;
	set<string> ids;

	// 판단 4. effects->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& value : effects->Get_Array())
	{
		EFFECT_ROW row;
		string owner;
		const auto* muted = value.Find("muted");

		// 판단 4-1. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!CEffectSequenceDataParser::Read_Text(value, "occurrenceId", row.id) ||
			!CEffectV2Document::Is_ValidEffectId(row.id) || !ids.insert(row.id).second ||
			!CEffectSequenceDataParser::Read_Text(value, "owner", owner) ||
			!CEffectSequenceDataParser::Read_Text(value, "effectId", row.key.strStableId) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "startMs", row.startMs) ||
			!CEffectSequenceDataParser::Read_Unsigned(value, "durationMs", row.durationMs) || !row.durationMs ||
			row.startMs > MAX_SEQUENCE_MS - row.durationMs ||
			!CEffectSequenceDataParser::Read_Vector(value, "offset", row.offset) || !muted || !muted->Is_Boolean())
		{
			m_Status = "Invalid saved Effect occurrence; current timeline preserved.";
			return false;
		}

		if (value.Find("worldAnchor") || value.Find("rotationDegrees") || value.Find("scale"))
		{
			const auto* worldAnchor = value.Find("worldAnchor");

			// 판단 4-2. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 worldAnchor의 JSON 형식을 먼저 확인한다.
			if (!worldAnchor || !worldAnchor->Is_Boolean() ||
				!CEffectSequenceDataParser::Read_Vector(value, "rotationDegrees", row.rotation) ||
				!CEffectSequenceDataParser::Read_Vector(value, "scale", row.scale))
			{
				m_Status = "Saved group placement is incomplete; current timeline preserved.";
				return false;
			}

			row.worldAnchor = worldAnchor->Get_Boolean();
		}

		if (version >= 2u && !CEffectSequenceDataParser::Read_Text(value, "anchorSlotId", row.anchorSlotId))
		{
			m_Status = "Saved v2 Effect occurrence is missing its anchor; current timeline preserved.";
			return false;
		}

		if (version >= 4u)
		{
			const auto* post = value.Find("screenPost");

			if (!post || !post->Is_Boolean())
			{
				m_Status = "Saved v4 Effect occurrence is missing its track kind; current timeline preserved.";
				return false;
			}

			row.screenPost = post->Get_Boolean();
		}

		if (!Is_BoundedVector(row.offset, 100000.f) || !Is_BoundedVector(row.rotation, 100000.f) ||
			!Is_BoundedVector(row.scale, 1000.f) || row.scale.x <= 0.f || row.scale.y <= 0.f || row.scale.z <= 0.f ||
			(row.worldAnchor && row.anchorSlotId != "root"))
		{
			m_Status = "Saved group placement is out of range; current timeline preserved.";
			return false;
		}

		if (!row.worldAnchor && !Validate_Anchor(row.anchorSlotId, modelRoot, kind != "MODEL_SEQUENCE"))
		{
			return false;
		}

		if (row.anchorSlotId != "root" && asset != CAnimationTargetService::Resolve_AssetName())
		{
			m_Status = "Load the saved character before resolving its occurrence bones; current timeline preserved.";
			return false;
		}

		if (owner == "V1_DOCUMENT")
		{
			row.key.eOwnerKind = EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT;
		}
		else if (owner == "V2_LEAF")
		{
			row.key.eOwnerKind = EFFECT_RESOURCE_OWNER_KIND::V2_LEAF;
		}
		else if (owner == "V2_GROUP")
		{
			row.key.eOwnerKind = EFFECT_RESOURCE_OWNER_KIND::V2_GROUP;
		}
		else
		{
			m_Status = "Unknown saved Effect owner; current timeline preserved.";
			return false;
		}

		if (!row.key.Is_Valid() || (row.screenPost && row.key.eOwnerKind != EFFECT_RESOURCE_OWNER_KIND::V2_LEAF))
		{
			m_Status = "Invalid typed Effect ID or Screen Post owner; current timeline preserved.";
			return false;
		}

		for (const auto& field :
			 {pair<const char*, bool*>{"productNaturalDuration", &row.productNaturalDuration},
			  {"productSnapshot", &row.productSnapshot},
			  {"productActionFacing", &row.productActionFacing},
			  {"productExternalOwner", &row.productExternalOwner}})
		{
			if (const auto* policy = value.Find(field.first))
			{
				if (!policy->Is_Boolean())
				{
					m_Status = "Invalid saved Product cue policy";
					return false;
				}

				*field.second = policy->Get_Boolean();
			}
		}

		if (!Read_ProductOccurrencePolicy(value, row, m_Status))
		{
			return false;
		}

		if (!row.productNaturalDuration)
		{
			row.productStopDuration = row.durationMs;
		}

		if (row.productActionFacing)
		{
			float4x4_t owner;

			if (!CAnimationTargetService::Resolve_RootTransform(&owner))
			{
				m_Status = "Restore the Character root before loading action-facing Effect cues.";
				return false;
			}

			row.productFacingDegrees = XMConvertToDegrees(std::atan2(owner._31, owner._33));
		}

		row.muted = muted->Get_Boolean();
		staged.push_back(std::move(row));
	}

	if (kind == "MODEL_SEQUENCE" && (customAnimation || !sequenceId.empty()))
	{
		if (asset != CAnimationTargetService::Resolve_AssetName() || !m_Panel || !m_Panel->Is_PreviewActive())
		{
			m_Status = "In Composition Resources > Animation > Advanced Model / Anchor Options, select " + asset +
					   ", reload its ordered clips, then load this sequence. Current timeline preserved.";
			return false;
		}

		if (!customAnimation && m_InventoryGeneration != CAnimationTargetService::Resolve_TargetGeneration())
		{
			m_Status = "Reload saved ordered clips before loading this model sequence.";
			return false;
		}

		if (!customAnimation)
		{
			const auto found = Find_TimelineRow(m_Sequences, sequenceId);

			if (found == m_Sequences.end() || !found->error.empty())
			{
				m_Status = "Saved model sequence reference is unavailable.";
				return false;
			}
		}
	}

	optional<CEffectCompositionModelPreview> sourceModel;

	if (kind == "KOUKU_EFFECT")
	{
		if (!CEffectV2Document::Is_ValidEffectId(sequenceId))
		{
			m_Status = "Saved source Effect identity is malformed; current timeline preserved.";
			return false;
		}

		EFFECT_DOCUMENT_DESC effect;
		const auto effectPath = CEffectCatalog::Get_DirectAuthoredPath(sequenceId);

		if (!CEffectDocumentCodec::Load(effectPath, effect, m_Status) || effect.strEffectAssetId != sequenceId)
		{
			return false;
		}

		sourceModel.emplace();
		sourceModel->Set_Player(m_Player);

		if (!sourceModel->Select_SourceEffect(effect))
		{
			m_Status = sourceModel->Status();
			return false;
		}

		if (sourceModel->Actors().empty() || sourceModel->Actors().front().memberId != anchor)
		{
			m_Status = "Saved source Effect actor changed; current timeline preserved.";
			return false;
		}
	}
	else if (kind != "MODEL_SEQUENCE")
	{
		// 판단 5. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
		if (!m_Kouku.Is_Loaded() && !m_Kouku.Reload())
		{
			m_Status = m_Kouku.Status();
			return false;
		}

		const auto& document = m_Kouku.Get_Document();
		const bool found =
			kind == "KOUKU_BUNDLE"
				? (std::ranges::find(document.Bundles, sequenceId, &KOUKU_SAYDON_COMPOSITION_BUNDLE::strBundleId) !=
				   document.Bundles.end())
				: (std::ranges::find(document.Patterns, sequenceId, &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId) !=
				   document.Patterns.end());

		if (!found)
		{
			m_Status = "Saved Kouku Pattern/Bundle reference is unavailable.";
			return false;
		}

		bool validAnchor = kind == "KOUKU_PATTERN" && anchor == sequenceId;

		if (kind == "KOUKU_BUNDLE")
		{
			for (const auto& bundle : document.Bundles)
			{
				if (bundle.strBundleId == sequenceId)
				{
					validAnchor =
						(std::ranges::find(
							 bundle.Members,
							 anchor,
							 &KOUKU_SAYDON_COMPOSITION_BUNDLE_MEMBER::strMemberId) != bundle.Members.end());
				}
			}
		}

		if (!validAnchor)
		{
			m_Status = "Saved Effect anchor is not a member of its Kouku Pattern/Bundle.";
			return false;
		}
	}

	Stop();
	m_BoxDetailDraft.reset();
	m_Effects = std::move(staged);
	m_CameraRows = std::move(cameras);
	m_SelectedCamera.clear();
	m_ClockMs = 0;
	m_SelectedEffect.clear();
	m_UseKouku = kind != "MODEL_SEQUENCE";
	m_AnimationRows = std::move(animations);
	m_CustomAnimation = customAnimation;
	m_CharacterActionSkillId = 0u; // 새로 연 초안이 다른 스킬에 속하면 이전 스킬의 스탠스를 물려주지 않는다.
	m_Sounds = std::move(sounds);
	m_Colliders = std::move(colliders);
	m_SelectedRowId.clear();

	if (m_CustomAnimation)
	{
		m_InventoryGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	}

	m_SourceModelEffectId = sourceModel ? sequenceId : string{};

	if (sourceModel)
	{
		m_Kouku = std::move(*sourceModel);
	}
	else if (m_UseKouku)
	{
		if (kind == "KOUKU_BUNDLE")
		{
			m_Kouku.Select_Bundle(sequenceId);
		}
		else
		{
			m_Kouku.Select_Pattern(sequenceId);
		}
	}
	else
	{
		m_SelectedSequence = sequenceId;
	}

	m_AssetName = asset;
	m_AnchorMember = anchor;
	m_ModelRoot = modelRoot;
	m_DefaultAnchorSlotId = "root";
	XMStoreFloat4x4(&m_WorldRoot, XMMatrixTranslation(world.x, world.y, world.z));
	m_NextEffectOrdinal = 1u;

	while (ids.contains("effect.occurrence." + std::to_string(m_NextEffectOrdinal)))
	{
		++m_NextEffectOrdinal;
	}

	Reset_TimelineHistory();
	m_SequenceBaseline = text;
	m_SequenceExisted = true;
	m_PersistedSequenceId = id;
	m_Dirty = false;
	m_Status = "Loaded sequence references and timing. Press Play to prepare their existing Effect runtimes.";

	return true;
}

bool CEffectAuthoringSequencer::Select_MaharakaWorldEffect(const string& assetId)
{
#ifdef _DEBUG
	auto* level = CLevel_Development::Get_Active(LEVEL::MAHARAKA);
	// 판단 1. level의 멤버 Get_AuthoringMapAssetManager에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!level || !m_pEffectTool)
	{
		m_Status = "Enter Maharaka before replaying its saved World actors and Effects.";
		return false;
	}
	WORLD_EFFECT_PREVIEW staged;
	staged.assetId = assetId;
	staged.level = level;
	staged.player = std::make_shared<CWorldSequencePlayer>();
	auto& targets = staged.targets;
	targets.levelIndex = ETOUI(LEVEL::MAHARAKA);
	targets.pCatalog = &level->Get_AuthoringMapAssetManager().Get_Catalog();
	targets.pPlacements = &level->Get_AuthoringMapAssetManager().Get_MutablePlacements();
	targets.pDeployRuntime = &level->Get_MapAuthoringDeploy();
	targets.device = m_Device;
	targets.context = m_Context;
	targets.objectPreparationOwner = staged.player.get();
	targets.bCommitWorldRootEffectsAfterSpawn = true;
	targets.previewNpcSource = &level->Get_Replication();
	WORLD_SEQUENCE_PLACEMENT_MAP placements;
	WORLD_SEQUENCE_DEPLOY_MAP deploy;
	CWorldSequencePlayer::Collect_ValidationTargets(targets, placements, deploy);
	constexpr const char* area = "LV_OCN_EVENTIS_MHP";
	CWorldSequenceDocument sequences;
	const auto path = CProjectDataRoot::Resolve(
		std::filesystem::path("Maps/Authoring") / area / (string(area) + ".worldsequences.json"));
	if (!sequences.Load(path, area, placements, deploy, m_Status))
	{
		return false;
	}
	// 판단 2. 배치·애니메이션·소켓 값을 모두 보존한다. 이 로컬 사본에서만 기존
	// 공격 인스턴스 중 선택한 Effect의 occurrence를 그린다.
	for (auto& sequence : sequences.Get_Templates())
	{
		vector<WORLD_SEQUENCE_EFFECT_TRACK> selectedTracks;

		// 판단 2-1. selectedTracks에 넣을 값은 sequence.effectTracks의 각 항목에서 가져온다.
		for (auto& track : sequence.effectTracks)
		{
			if (track.resourceKind == "V1_EFFECT" && track.resourceId == assetId)
			{
				selectedTracks.push_back(std::move(track));
			}
		}

		sequence.effectTracks = std::move(selectedTracks);
		sequence.soundTracks.clear();
		sequence.subtitleTracks.clear();
		sequence.colliderTracks.clear();
	}
	for (auto& instance : sequences.Get_Instances())
	{
		const auto* sequence = sequences.Find_Template(instance.templateId);

		if (!sequence || sequence->effectTracks.empty() || !instance.enabled)
		{
			continue;
		}

		if (!staged.instanceId.empty() && !instance.instanceId.ends_with(".loop.cw"))
		{
			continue;
		}

		staged.instanceId = instance.instanceId;
		staged.durationMs = sequence->PresentationSpanMs();

		if (instance.instanceId.ends_with(".loop.cw") || instance.instanceId.ends_with(".loop.ccw"))
		{
			// 판단 3. sequence->tracks에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
			if (sequence->tracks.empty() || sequence->tracks.front().keys.empty())
			{
				m_Status = "The saved water cannon has no held object pose.";
				return false;
			}

			const auto& pose = sequence->tracks.front().keys.front();
			const float objectYaw =
				XMConvertToDegrees(2.f * std::atan2(pose.rotationQuaternion.y, pose.rotationQuaternion.w));
			const float direction = instance.instanceId.ends_with(".loop.cw") ? 1.f : -1.f;
			targets.effectRotation = CWorldSequencePlayer::TARGET_SET::EFFECT_ROTATION{
				instance.instanceId,
				pose.positionOffset,
				LostArk::Shared::MAHARAKA_WATERPANG_CANNON_YAW_DEGREES + 180.f - objectYaw,
				direction,
				LostArk::Shared::MAHARAKA_WATERPANG_CANNON_SECONDS_PER_TURN};
		}
	}
	// 판단 4. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (staged.instanceId.empty())
	{
		m_Status = "This Maharaka Effect has no saved World Sequence occurrence; previous preview preserved.";
		return false;
	}
	EFFECT_DOCUMENT_DESC document;
	const EFFECT_RESOURCE_KEY effectKey{EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT, assetId};
	if (!m_pEffectTool->Resolve_AuthoringOccurrenceDocument(effectKey, document, m_Status) ||
		!staged.player->Set_Document(sequences, targets, m_Status) ||
		!staged.player->Preview_EffectDocument(document, targets, m_Status) ||
		!staged.player->Prepare_InstanceResources(staged.instanceId, targets))
	{
		if (m_Status.empty())
		{
			m_Status = staged.player->Get_Status();
		}

		return false;
	}
	m_PendingWorldEffectPreview = std::move(staged);
	m_Status = "Prepared the saved Maharaka actor, animation, source sockets and Effect tracks.";
	return true;
#else
	(void)assetId;
	m_Status = "World Effect authoring is available in the Debug Client.";
	return false;
#endif
}

// assetId 값을 m_WaterGunEffectId에 기록한다. character의 Is_WaterGunPreviewForced 결과를 m_PreviousWaterGunPreviewForced에 기록한다.
bool CEffectAuthoringSequencer::Select_MaharakaWaterGunEffect(const string& assetId)
{
#ifdef _DEBUG
	const auto scene = CAnimationTargetService::Resolve_SceneCharacter();
	// 판단 1. 현재 활성 레벨과 MAHARAKA의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (!scene || !scene->Get_Spec() || !m_Panel || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::MAHARAKA))
	{
		m_Status = "Enter Maharaka with a playable character before previewing the water gun's source bones.";
		return false;
	}
	const string asset = scene->Get_Spec()->pAssetName;
	if ((!m_Panel->Is_PreviewActive() || CAnimationTargetService::Resolve_AssetName() != asset) &&
		!m_Panel->Select_TargetAsset(asset))
	{
		m_Status = m_Panel->Get_Status();
		return false;
	}
	const auto character = CAnimationTargetService::Resolve_Character();
	const auto model = CAnimationTargetService::Resolve_Model();
	// 판단 2. character의 멤버 Is_WaterGunPreviewForced에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!character || !model)
	{
		m_Status = "The exact character preview model is unavailable.";
		return false;
	}
	string clip = "watergun_idle";
	constexpr string_view prefix = "effect.maharaka.watergun.watergun_att_";
	if (assetId.starts_with(prefix))
	{
		const auto suffix = assetId.substr(prefix.size());

		if (suffix.size() != string("1.full.restore").size() || suffix.front() < '1' || suffix.front() > '4' ||
			suffix.substr(1) != ".full.restore")
		{
			m_Status = "Unknown source water-gun animation identity.";
			return false;
		}

		clip = "watergun_att_" + suffix.substr(0, 1);
	}
	uint32_t index = 0u;
	float native = 0.f, tickRate = 0.f;
	// 판단 3. std::ceil도 tickRate를 사용하므로 먼저 Read_ClipMetadata의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CAnimation_Playback::Read_ClipMetadata(model, clip, index, native, tickRate))
	{
		m_Status = "The installed Maharaka character is missing its source clip: " + clip;
		return false;
	}
	Stop();
	m_PreviousWaterGunPreviewForced = character->Is_WaterGunPreviewForced();
	if (!character->Set_WaterGunPreviewForced(true))
	{
		character->Set_WaterGunPreviewForced(m_PreviousWaterGunPreviewForced);
		m_Status = "The installed source water-gun model/socket could not be prepared.";
		return false;
	}
	m_WaterGunPreviewCharacter = character;
	m_WaterGunEffectId = assetId;
	CLIP row;
	row.id = "watergun.source.animation";
	row.label = row.clipName = clip;
	row.durationMs = assetId == "effect.maharaka.watergun.e.speed"
						 ? 5000u
						 : static_cast<uint32_t>(std::ceil(native / tickRate * 1000.f));
	row.loop = assetId == "effect.maharaka.watergun.e.speed";
	m_WaterGunClips = {row};
	m_UseKouku = false;
	m_CustomAnimation = false;
	m_SelectedSequence.clear();
	m_AssetName = asset;
	m_InventoryGeneration = CAnimationTargetService::Resolve_TargetGeneration();
	m_ModelRoot = true;
	m_DefaultAnchorSlotId = "root";
	m_ClockMs = 0.0;
	m_Status = "Prepared the installed character, water-gun socket and source animation: " + clip;
	return true;
#else
	(void)assetId;
	m_Status = "Water-gun Effect authoring is available in the Debug Client.";
	return false;
#endif
}

// 호출 위치 · CEffectAuthoringSequencer::Preview
bool CEffectAuthoringSequencer::Preview_MaharakaWorldEffect(
	const EFFECT_RESOURCE_KEY& key, const vector<string>& elements, const uint32_t focusMs, const bool loop)
{
	if ((!m_PendingWorldEffectPreview || m_PendingWorldEffectPreview->assetId != key.strStableId) &&
		!Select_MaharakaWorldEffect(key.strStableId))
	{
		return false;
	}

	auto staged = std::move(*m_PendingWorldEffectPreview);

	m_PendingWorldEffectPreview.reset();

	if (!elements.empty())
	{
		EFFECT_DOCUMENT_DESC full;

		// 판단 1. staged.player->Preview_EffectSelection도 full를 사용하므로 먼저 Resolve_AuthoringOccurrenceDocument의
		// 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!m_pEffectTool || !m_pEffectTool->Resolve_AuthoringOccurrenceDocument(key, full, m_Status))
		{
			return false;
		}

		EFFECT_DOCUMENT_DESC selected = full;

		// 판단 2. 표시 여부 변경은 미리보기 화면에만 적용한다. 저장 문서와
		// 모든 방출기 시계는 공용 월드 플레이어가 그대로 사용한다.
		for (auto& element : selected.Elements)
		{
			element.bVisible =
				element.bVisible && std::find(elements.begin(), elements.end(), element.strElementId) != elements.end();
		}

		if (!staged.player->Preview_EffectSelection(full, selected, elements, {}, staged.targets, m_Status))
		{
			return false;
		}
	}
#ifdef _DEBUG
	const bool previousWorldPreview = m_WorldEffectPreview.has_value();
	staged.level->Set_WaterpangEffectAuthoringActive(true);
#endif
	if (!staged.player->Play(staged.instanceId, staged.targets) ||
		!staged.player->Seek_InstanceToMs(staged.instanceId, static_cast<float>(focusMs), staged.targets, true))
	{
		m_Status = staged.player->Get_Status();
#ifdef _DEBUG
		staged.level->Set_WaterpangEffectAuthoringActive(previousWorldPreview);
#endif
		return false;
	}

	Stop();
#ifdef _DEBUG
	staged.level->Set_WaterpangEffectAuthoringActive(true);
#endif
	m_WorldEffectPreview = std::move(staged);
	EFFECT_ROW row;
	row.id = "effect.preview.world";
	row.key = key;
	row.durationMs = m_WorldEffectPreview->durationMs;
	row.previewElementIds = elements;
	row.previewStartMs = focusMs;
	row.previewLoop = loop;
	m_Transient = std::move(row);
	Select_EffectPreviewBox();
	m_ClockMs = focusMs;
	m_Active = true;
	m_Paused = false;
	m_SkipNextPlaybackDelta = true;
	m_Interaction = true;
	m_Status = "Playing the saved Maharaka World occurrence: " + m_WorldEffectPreview->instanceId;

	return true;
}

string CEffectAuthoringSequencer::Build_CueSignature(const ANIMATION_EFFECT_CUE& cue)
{
	ostringstream out;
	out.imbue(std::locale::classic());
	out.precision(9);
	out << "E " << cue.iStartMs << ' ' << (cue.eStopPolicy == EFFECT_STOP_POLICY::NATURAL ? 0u : cue.iEndMs) << ' '
		<< cue.strEffectAssetId << ' ' << cue.strAnchorSlotId << ' ' << static_cast<int>(cue.eFollowPolicy) << ' '
		<< static_cast<int>(cue.eStopPolicy) << ' ' << static_cast<int>(cue.eOrientationPolicy);

	for (const auto& value :
		 {cue.LocalTransform.vPosition, cue.LocalTransform.vRotationDegrees, cue.LocalTransform.vScale})
	{
		out << ' ' << value.x << ' ' << value.y << ' ' << value.z;
	}

	return out.str();
}

bool CEffectAuthoringSequencer::Is_SameTimelineState(const HISTORY_STATE& a, const HISTORY_STATE& b)
{
	return a->document == b->document && a->anchorSlot == b->anchorSlot;
}

bool CEffectAuthoringSequencer::Has_ModelBoundRows() const
{
	for (const auto& row : m_Effects)
	{
		if (Uses_CurrentModel(row))
		{
			return true;
		}
	}

	return !m_Colliders.empty() || !m_CameraRows.empty();
}

bool CEffectAuthoringSequencer::Uses_CurrentModel(const EFFECT_ROW& row) const
{
	if (row.worldAnchor)
	{
		return false;
	}

	// 판단 1. Create Effect 직후의 빈 Root 행은 아직 모델을 참조하지 않는다. 이 경우만
	// 다른 모델의 Preview를 허용하고, 내용/본/기존 저장 행의 소유권은 그대로 지킨다.
	if (row.draftDocument && row.anchorSlotId == "root" &&
		row.key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V1_DOCUMENT && m_pEffectTool)
	{
		EFFECT_DOCUMENT_DESC document;

		string error;

		if (m_pEffectTool->Resolve_AuthoringOccurrenceDocument(row.key, document, error) &&
			document.strEffectAssetId == row.key.strStableId && CEffectDocumentCodec::Validate(document, error) &&
			document.Elements.empty() && document.ModelCues.empty() && !document.SourceModelPreview)
		{
			return false;
		}
	}

	return true;
}

bool CEffectAuthoringSequencer::Is_ValidAnchorVector(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) &&
		   std::abs(value.x) <= 100000.f && std::abs(value.y) <= 100000.f && std::abs(value.z) <= 100000.f;
}

void CEffectAuthoringSequencer::Render_InventoryPattern(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	ImGui::PushID(pattern.strPatternId.c_str());

	const string label =
		string(Label(pattern.strDisplayName, pattern.strPatternId)) + " [" + pattern.strPatternId + "]##Pattern";

	if (ImGui::Selectable(
			label.c_str(),
			m_UseKouku && !m_Kouku.Selected_IsBundle() && m_Kouku.Selected_Id() == pattern.strPatternId))
	{
		Select_Kouku(pattern.strPatternId, false);
	}

	ImGui::PopID();
}

void CEffectAuthoringSequencer::Render_InventoryBundle(const KOUKU_SAYDON_COMPOSITION_BUNDLE& bundle)
{
	const auto& document = m_Kouku.Get_Document();
	ImGui::PushID(bundle.strBundleId.c_str());

	const bool open = ImGui::TreeNodeEx(
		"Bundle",
		ImGuiTreeNodeFlags_OpenOnArrow,
		"%s",
		Label(bundle.strDisplayName, bundle.strBundleId));

	// 판단 1. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Select_Kouku을 호출한다.
	if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
	{
		Select_Kouku(bundle.strBundleId, true);
	}

	if (open)
	{
		for (const auto& member : bundle.Members)
		{
			ImGui::PushID(member.strMemberId.c_str());

			const auto found = std::ranges::find(
				document.Patterns,
				member.strPatternId,
				&KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId);

			if (found != document.Patterns.end())
			{
				Render_InventoryPattern(*found);
			}
			else
			{
				ImGui::TextWrapped("Missing Pattern: %s", member.strPatternId.c_str());
			}

			ImGui::PopID();
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

bool CEffectAuthoringSequencer::Is_BoundedVector(const float3_t& v, const float limit)
{
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::abs(v.x) <= limit &&
		   std::abs(v.y) <= limit && std::abs(v.z) <= limit;
}

NS_END
