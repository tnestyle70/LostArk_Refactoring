// 선택한 캐릭터 스킬의 리소스·시간축·상세 창을 구성하고 편집·저장과 애니메이션·이펙트 미리보기를 연결한다.

#include "CompositionEditing.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "imgui.h"
#include "CharacterActionWorkbench.h"
#include "BoneAnimationWorkbench.h"
#include "Loading_CharacterBoneAnimation.h"
#include "CharacterModelWorkbench.h"
#include "ActionPresentationTimeline.h"
#include "AnimationTargetService.h"
#include "ActorCatalog.h"
#include "Animation.h"
#include "BinaryAsset/WModelDecoder.h"
#include "RuntimeAssetRoot.h"
#include "Animation_Tool.h"
#include "CharacterPreviewPanel.h"
#include "CompositionTimeline.h"
#include "DataJson.h"
#include "EffectAuthoringResourceTree.h"
#include "EffectAuthoringSequencer.h"
#include "EffectEditingSession.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "Model.h"
#include "PlayerSkillCatalog.h"
#include "ProjectDataRoot.h"
#include <cctype>
#include <cstdio>

NS_BEGIN(Client)

using CLASS = CHARACTER_CLASS_ID;
// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Load_Class에서 asset 값을 읽는다.
struct CLASS_ENTRY
{
	CLASS id;
	const char* asset;
	const char* label;
};
constexpr array<CLASS_ENTRY, 7> CLASSES{
	{{CLASS::LANCE_MASTER, "LanceMaster", "Lance Master"},
	 {CLASS::GUNSLINGER, "GunSlinger", "Gunslinger"},
	 {CLASS::SLAYER, "Slayer", "Slayer"},
	 {CLASS::ARTIST, "Artist", "Artist"},
	 {CLASS::DIMENSIONMASTER, "DimensionMaster", "Dimension Master"},
	 {CLASS::WARLORD, "Warlord", "Warlord"},
	 {CLASS::GUARDIANKNIGHT, "GuardianKnight", "Guardian Knight"}}};
// Stage 행의 열기 버튼은 스테이지에 넣을 Animation 리소스를 선택한다.
constexpr array CHARACTER_LANE_TRACKS{
	COMPOSITION_TRACK::STAGE,
	COMPOSITION_TRACK::ANIMATION,
	COMPOSITION_TRACK::LOGIC,
	COMPOSITION_TRACK::EFFECT,
	COMPOSITION_TRACK::COLLIDER,
	COMPOSITION_TRACK::SOUND,
	COMPOSITION_TRACK::CAMERA};
static constexpr uint32_t HIT_TICK_MS = 34u;
static constexpr uint32_t MAX_EDITOR_TIME_MS = 600000u;
static constexpr ImVec4 WARNING_TEXT{1.f, .6f, .45f, 1.f};

// 대표 호출 위치 · CCharacterActionWorkbench::Load_Class
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool Read_Source(const std::filesystem::path& path, string& text)
{
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		return false;
	}

	text.assign(std::istreambuf_iterator<char>(input), {});

	return !input.bad();
}

// 호출 위치 · CCharacterActionWorkbench::Render_Actions (slot에 skill.strInputSlot 전달)
// 미리 정한 입력 슬롯 배열에서 LMB·SPACE·스킬 슬롯 이름의 표시 순번을 조회한다.
static int Slot_Order(const string& slot)
{
	constexpr array<const char*, 17> slots{
		{"LMB", "SPACE", "Q", "W", "E", "R", "A", "S", "D", "F", "T", "Z", "X", "V", "ALT_V", "ALT_Q", "ALT_W"}};
	const auto found = std::find(slots.begin(), slots.end(), slot);

	return static_cast<int>(found - slots.begin());
}

// 대표 호출 위치 · CCharacterActionWorkbench::Render_CombatDetail
static bool Edit_U32(const char* label, uint32_t& value, int maximum = 600000)
{
	// 판단 1. 부호 없는 값을 도구의 정수 드래그 컨트롤에서 편집하고 허용한 결과만 원래 값에 반영한다.
	int edit = static_cast<int>(value);

	if (!ImGui::DragInt(label, &edit, 1.f, 0, maximum))
	{
		return false;
	}

	value = static_cast<uint32_t>((std::clamp)(edit, 0, maximum));

	return true;
}

// 호출 위치 · CCharacterActionWorkbench::Render_CombatDetail (value에 value.fRange 전달)
// edit가 유한하지 않은 경우 false를 반환한다.
static bool Edit_Double(const char* label, double& value, float minimum, float maximum)
{
	float edit = static_cast<float>(value);

	if (!ImGui::DragFloat(label, &edit, .01f, minimum, maximum, "%.3f"))
	{
		return false;
	}

	// 판단 1. edit가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(edit))
	{
		return false;
	}

	value = (std::clamp)(edit, minimum, maximum);

	return true;
}

// 호출 위치 · CCharacterActionWorkbench::Load_SkillTimings (value에 base.actionDurationMs 전달)
// 입력 숫자를 내림값과 비교해 소수 부분이 있는지 확인한다. 정수 조건을 통과한 값만 이후 처리에 사용한다.
static bool Read_U32Field(const DATA_JSON_VALUE& owner, const char* name, uint32_t& value)
{
	const auto* found = owner.Find(name);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 found의 JSON 형식을 먼저 확인한다.
	if (!found || !found->Is_Number() || !std::isfinite(found->Get_Number()))
	{
		return false;
	}

	const double number = found->Get_Number();

	if (number < 0.0 || number > 4294967295.0 || std::floor(number) != number)
	{
		return false;
	}

	value = static_cast<uint32_t>(number);

	return true;
}

// 호출 위치 · CCharacterActionWorkbench::Render_PatternResources (kind에 skill->eSkillKind 전달)
// kind의 LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE 분기는 "ACTIVE"로 대응한다.
static const char* Skill_KindLabel(const LostArk::Shared::PLAYER_SKILL_KIND kind)
{
	// 판단 1. 별도 분기가 없는 값은 "UNKNOWN"를 반환한다.
	switch (kind)
	{
	case LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE:
		return "ACTIVE";
	case LostArk::Shared::PLAYER_SKILL_KIND::COMBO:
		return "COMBO";
	case LostArk::Shared::PLAYER_SKILL_KIND::HOLD:
		return "HOLD";
	case LostArk::Shared::PLAYER_SKILL_KIND::COUNTER:
		return "COUNTER";
	case LostArk::Shared::PLAYER_SKILL_KIND::STANDUP:
		return "STANDUP";
	default:
		return "UNKNOWN";
	}
}

// Overlapping boxes inside one lane get extra display rows. Rows are display
// only; they never create or reorder saved tracks (same rule as the Boss lanes).
// CharacterActionWorkbench.cpp의 Allocate_TimelineDisplayRows에서 endMs 값을 읽는다.
struct LANE_INTERVAL final
{
	string id;
	uint64_t startMs = 0u, endMs = 0u;
};
// 호출 위치 · CCharacterActionWorkbench::Render_Timeline
// 타임라인 구간을 안정 정렬해 시간이 겹치는 항목들을 별도 표시 행에 배치한다.
static size_t Allocate_TimelineDisplayRows(vector<LANE_INTERVAL> intervals, unordered_map<string, size_t>& rows)
{
	std::stable_sort(
		intervals.begin(),
		intervals.end(),
		[](const auto& a, const auto& b)
		{
			return a.startMs < b.startMs;
		});
	vector<uint64_t> rowEnds;

	// 판단 1. rowEnds에 넣을 값은 intervals의 각 항목에서 가져온다.
	for (const auto& interval : intervals)
	{
		size_t row = 0u;

		while (row < rowEnds.size() && rowEnds[row] > interval.startMs)
		{
			++row;
		}

		if (row == rowEnds.size())
		{
			rowEnds.push_back(interval.endMs);
		}
		else
		{
			rowEnds[row] = interval.endMs;
		}

		rows.emplace(interval.id, row);
	}

	return (std::max)(size_t{1u}, rowEnds.size());
}

// 대표 호출 위치 · CCharacterActionWorkbench::Render_CombatDetail
// 도움말 기호를 같은 줄에 표시하고 포인터를 올린 경우에 설명을 보여 준다.
static void Help_Marker(const char* text)
{
	ImGui::SameLine();
	ImGui::TextDisabled("(?)");

	// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", text);
	}
}

// 캐릭터 액션 편집용 미리보기 패널과 시퀀서의 수명을 shared_ptr로 공유하고 기존 애니메이션 도구를 연결한다.
// 생성 위치 · CActionWorkbenchSessions::Ensure_Character(ActionWorkbenchSessions.cpp)에서 이 형식의 소유 객체를 생성한다.
CCharacterActionWorkbench::CCharacterActionWorkbench(
	shared_ptr<CCharacterPreviewPanel> panel,
	shared_ptr<CEffectAuthoringSequencer> sequencer,
	CAnimation_Tool* animationTool)
	: m_Panel(std::move(panel)), m_Sequencer(std::move(sequencer)), m_AnimationTool(animationTool),
	  m_BoneEditor(std::make_unique<CBoneAnimationWorkbench>()),
	  m_ModelEditor(std::make_unique<CCharacterModelWorkbench>(m_Panel, m_Sequencer))
{
}

CCharacterActionWorkbench::~CCharacterActionWorkbench()
{
	if (m_Sequencer)
	{
		m_Sequencer->Set_WorkbenchSaveCallback({});
	}

	On_WorkbenchDeactivated();

	if (m_Panel)
	{
		m_Panel->Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER::CHARACTER_ACTION_WORKBENCH, false, {});
	}
}

bool CCharacterActionWorkbench::Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status)
{
	// 판단 1. m_Sequencer의 멤버 Is_Active에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Sequencer)
	{
		status = m_Status = "Select a Character action first.";
		return false;
	}

	if (action == COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW)
	{
		if (m_Sequencer->Is_Active())
		{
			On_WorkbenchDeactivated();
		}
		else
		{
			Stop_SoundPreview();

			if (m_BoneEditor && m_BoneEditor->Is_Active())
			{
				m_BoneEditor->Stop();
			}
		}

		status = m_Status = "Character preview stopped.";
		return true;
	}

	if (m_ModelMode || (m_CompositionMode && m_CompositionReady))
	{
		return m_Sequencer->Execute_WorkbenchAction(action, status);
	}

	bool success = false;

	if (action == COMPOSITION_WORKBENCH_ACTION::PLAY_PREVIEW)
	{
		if (Prepare_Preview())
		{
			if (m_Sequencer->ClockMs() >= m_Sequencer->Preview_DurationMs())
			{
				m_Sequencer->Seek(0u);
			}

			success = m_Sequencer->Play();
			m_Status = m_Sequencer->Status();
		}
	}
	else if (action == COMPOSITION_WORKBENCH_ACTION::DELETE_SELECTION)
	{
		const auto selected = std::find_if(
			m_Rows.begin(),
			m_Rows.end(),
			[&](const ROW& row)
			{
				return row.id == m_SelectedRow;
			});

		if (selected == m_Rows.end() || !Target_IsCurrent() || m_CompositionResourcesFocused)
		{
			m_Status = "Select an editable box on the current Character model.";
		}
		else if (selected->kind == ROW_KIND::ANIMATION)
		{
			success = Remove_AnimationClip(selected->id);
		}
		else if (selected->kind == ROW_KIND::SOUND)
		{
			// Sound 삭제가 cue 목록을 갱신하므로 writer는 한 행의 값만 받는다.
			const ROW sound = *selected;
			success = Remove_Sound(sound);
		}
		else
		{
			const auto combat = std::find_if(
				m_CombatRows.begin(),
				m_CombatRows.end(),
				[&](const auto& value)
				{
					return value.strColliderId == selected->id || value.strLogicId == selected->id ||
						   value.strResultId == selected->id;
				});

			if (combat == m_CombatRows.end() || combat->iProjectileIndex != UINT32_MAX)
			{
				m_Status = "This row is edited by its source owner.";
			}
			else
			{
				const string colliderId = combat->strColliderId;
				success = Remove_Collider(colliderId);
			}
		}
	}

	status = m_Status;

	return success;
}

// false 값을 m_CompositionResourcesFocused에 기록한다.
void CCharacterActionWorkbench::Begin_WorkbenchFrame()
{
	m_CompositionResourcesFocused = false;

	if (!m_CatalogLoaded)
	{
		m_CatalogLoaded = CPlayerSkillCatalog::Load(m_Status);
	}

	// One read per session; Reload re-reads it. A failed read leaves timing rows out with a status.
	if (m_CatalogLoaded && !m_TimingsLoaded)
	{
		m_TimingsLoaded = true;
		Load_SkillTimings();
	}

	if (m_Panel)
	{
		m_Panel->Refresh_Level();
	}

	if (m_BoneEditor && m_Panel && m_Panel->Is_PreviewActive())
	{
		m_BoneEditor->Select(CAnimationTargetService::Resolve_AssetName(), CAnimationTargetService::Resolve_Model());
	}

	if (m_BoneEditor && m_BoneEditor->Consume_Installed())
	{
		m_AnimationResourcesDirty = true;
		m_ClipNames.clear();

		if (const auto model = CAnimationTargetService::Resolve_Model())
		{
			for (uint32_t index = 0u; index < model->Get_NumAnimations(); ++index)
			{
				// 판단 1. name 항목을 m_ClipNames 끝에 추가해 수집한 순서를 보존한다.
				if (const char* name = model->Get_AnimationName(index))
				{
					m_ClipNames.emplace_back(name);
				}
			}
		}

		if (m_Sequencer)
		{
			m_Sequencer->Refresh_ModelResources();
		}

		m_RowsDirty = m_PreviewDirty = true;
	}

	if (!m_ModelMode && m_RowsDirty && Target_IsCurrent())
	{
		Rebuild_Rows();
	}
}

void CCharacterActionWorkbench::Render_ContentPane(const COMPOSITION_WORKBENCH_PANE pane)
{
	Track_WorkbenchFocus(pane);

	if (m_ModelMode && pane != COMPOSITION_WORKBENCH_PANE::ACTIONS)
	{
		m_ModelEditor->Render(pane);
		return;
	}

	if (m_Sequencer)
	{
		m_Sequencer->Set_WorkbenchSaveCallback(
			[this]()
			{
				return Save_Composition();
			});
	}

	if (m_CompositionMode && m_CompositionReady && pane != COMPOSITION_WORKBENCH_PANE::ACTIONS)
	{
		switch (pane)
		{
		case COMPOSITION_WORKBENCH_PANE::SEQUENCER:
			m_Sequencer->Render_Sequencer("Character composition", false, true);
			break;
		case COMPOSITION_WORKBENCH_PANE::RESOURCES:
			m_Sequencer->Render_WorkbenchResources();
			break;
		case COMPOSITION_WORKBENCH_PANE::TOOLBAR:
		case COMPOSITION_WORKBENCH_PANE::PREVIEW:
			if (!Target_IsCurrent() && ImGui::Button("Restore selected Character"))
			{
				if (Restore_PreviewTarget())
				{
					m_Sequencer->Rebind_CharacterModel(m_Status);
				}
			}
			// 판단 1. ‘Save Character Composition’에 선택 입력이 들어온 프레임에만 Save_Composition을 호출한다.
			if (ImGui::Button("Save Character Composition"))
			{
				Save_Composition();
			}
			ImGui::SameLine();
			if (ImGui::Button("Play Character Composition"))
			{
				m_Sequencer->Play();
			}
			ImGui::SameLine();
			if (ImGui::Button("Stop Character Composition"))
			{
				m_Sequencer->Stop();
			}
			ImGui::TextWrapped("%s", m_Status.c_str());
			break;
		default:
			break;
		}

		return;
	}

	// 판단 2. COMPOSITION_WORKBENCH_PANE::ACTIONS은 Render_Actions, COMPOSITION_WORKBENCH_PANE::SEQUENCER은
	// Render_Timeline에서 처리한다.
	switch (pane)
	{
	case COMPOSITION_WORKBENCH_PANE::ACTIONS:
		Render_Actions();
		break;
	case COMPOSITION_WORKBENCH_PANE::SEQUENCER:
		Render_Timeline();
		break;
	case COMPOSITION_WORKBENCH_PANE::RESOURCES:
		Render_Resources();
		break;
	case COMPOSITION_WORKBENCH_PANE::PREVIEW:
		ImGui::Text("Character: %s", m_Asset.empty() ? "Select an action" : m_Asset.c_str());
		ImGui::TextWrapped(
			"The preview uses the complete character, equipment and weapon on the shared authoring target.");
		Render_Transport();
		ImGui::TextWrapped("%s", m_Status.c_str());
		// 판단 2-1. ‘Restore selected preview’에 선택 입력이 들어온 프레임에만 Restore_PreviewTarget을 호출한다.
		if (!Target_IsCurrent() && !m_Asset.empty() && ImGui::Button("Restore selected preview"))
		{
			Restore_PreviewTarget();
		}
		break;
	case COMPOSITION_WORKBENCH_PANE::TOOLBAR:
		Render_Transport();
		break;
	default:
		break;
	}
}

// 모델·캐릭터 조합·제품 스킬 편집은 현재 문서의 같은 선택과 기존 Apply 경로를 쓴다.
void CCharacterActionWorkbench::Render_SelectedBoxDetail(BOX_DETAIL_HOST)
{
	Track_WorkbenchFocus(COMPOSITION_WORKBENCH_PANE::DETAILS);

	if (m_ModelMode)
	{
		if (m_BoneEditor && ImGui::CollapsingHeader("Bone & Animation Edit", ImGuiTreeNodeFlags_DefaultOpen))
		{
			m_BoneEditor->Render();
		}

		m_ModelEditor->Render(COMPOSITION_WORKBENCH_PANE::DETAILS);
		return;
	}

	if (m_Sequencer)
	{
		m_Sequencer->Set_WorkbenchSaveCallback(
			[this]()
			{
				return Save_Composition();
			});
	}

	if (m_CompositionMode && m_CompositionReady)
	{
		m_Sequencer->Render_WorkbenchDetail();

		if (ImGui::Button("Edit Skill Binding / Combat"))
		{
			// 판단 1. m_Sequencer->Is_Dirty()에 따라 실행 대상이 갈린다. 이 조건이면 m_Status 갱신을 수행하고 반대쪽은 m_CompositionMode 갱신을
			// 수행한다.
			if (m_Sequencer->Is_Dirty())
			{
				m_Status = "Save the composition before editing its Product binding or combat rows.";
			}
			else
			{
				m_CompositionMode = false;
			}
		}

		return;
	}

	Render_Details();
}

void CCharacterActionWorkbench::End_WorkbenchFrame()
{
	// 판단 1. 프레임 동안 모인 본 미리보기·충돌체 추가/삭제·저장·재로드 요청을 한 번씩 처리하고 남은 초안에 맞춰 공유 미리보기를 잠근다.
	if (m_BoneEditor && m_BoneEditor->Consume_PreviewRequest() && m_Sequencer)
	{
		m_Sequencer->Stop();
	}

	if (m_AddCollider)
	{
		m_AddCollider = false;
		Add_Collider();
	}

	if (!m_RemoveCollider.empty())
	{
		const auto retired = m_RemoveCollider;

		m_RemoveCollider.clear();
		Remove_Collider(retired);
	}

	if (m_SaveBindings)
	{
		m_SaveBindings = false;
		Save_Bindings();
	}

	if (m_SaveCombat)
	{
		m_SaveCombat = false;
		Save_Combat();
	}

	if (m_Reload)
	{
		m_Reload = false;
		Reload_Selected();
	}

	if (m_Panel)
	{
		m_Panel->Set_SessionLock(
			CHARACTER_PREVIEW_LOCK_OWNER::CHARACTER_ACTION_WORKBENCH,
			Has_Draft(),
			"Save the Character action draft before changing its preview model.");
	}
}

// 보류 중인 워크벤치 뷰 요청을 복사한 뒤 저장 슬롯을 비워 같은 요청이 다시 실행되지 않게 한다.
COMPOSITION_WORKBENCH_VIEW_REQUEST CCharacterActionWorkbench::Consume_WorkbenchViewRequest()
{
	const auto request = m_ViewRequest;

	m_ViewRequest = {};

	return request;
}

// true 값을 m_PreviewDirty에 기록한다. m_Sequencer의 ClockMs 결과를 m_PreviewClock에 기록한다.
void CCharacterActionWorkbench::On_WorkbenchDeactivated()
{
	if (m_Sequencer)
	{
		// 판단 1. 시퀀서가 미리보기를 계속 사용 중이면 한 작업대를 숨겼다는 이유만으로 그 상태를 정리할 수 없다.
		if (!m_PreviewDirty || m_Sequencer->Is_Active())
		{
			m_PreviewClock = m_Sequencer->ClockMs();
		}

		m_Sequencer->Stop();
	}

	Stop_SoundPreview();

	if (m_BoneEditor)
	{
		m_BoneEditor->Stop();
	}

	m_CueEditorClip.clear();
	m_PreviewDirty = true;
}

// true 값을 m_PreviewDirty에 기록한다.
void CCharacterActionWorkbench::On_LevelChanged()
{
	On_WorkbenchDeactivated();
	m_Generation = 0u;
	m_PreviewDirty = true;
}

// 직접 호출 · CDevTool_Manager::Update_AuthoringPreviews(AuthoringPreviewUpdate.cpp)
// m_Sequencer의 ClockMs 결과를 m_PreviewClock에 기록한다.
void CCharacterActionWorkbench::Update(const float dt, const bool active)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.CharacterWorkbench.Update");
	// 판단 1. m_Sequencer의 멤버 Is_Active에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Sequencer)
	{
		return;
	}

	if (m_BoneEditor && m_BoneEditor->Is_Active() && m_Sequencer->Is_Active())
	{
		m_BoneEditor->Stop();
	}

	m_Sequencer->Update(dt, active);

	if (m_BoneEditor)
	{
		m_BoneEditor->Update(active ? dt : 0.f);
	}

	if (!m_PreviewDirty)
	{
		m_PreviewClock = m_Sequencer->ClockMs();
	}
}

// false 값을 m_Interaction에 기록한다.
bool CCharacterActionWorkbench::Consume_InteractionRequest()
{
	const bool sequencerInteraction = m_Sequencer && m_Sequencer->Consume_InteractionRequest();
	const bool result = m_Interaction || sequencerInteraction;

	m_Interaction = false;

	return result;
}

// 입력 camera를 m_Sequencer->Set_Camera에 전달한다.
void CCharacterActionWorkbench::Set_Camera(const shared_ptr<Engine::CCamera>& camera)
{
	if (m_Sequencer)
	{
		m_Sequencer->Set_Camera(camera);
	}
}

void CCharacterActionWorkbench::Set_AuthoringCommands(ISequencerAuthoringCommands& commands)
{
	m_pAuthoring = &commands;
}

// 호출 위치 · CCharacterActionWorkbench::Render_AnimationResources
bool CCharacterActionWorkbench::Can_AppendCompositionAnimationResource(
	const COMPOSITION_ANIMATION_RESOURCE& resource, const bool replace, string& status) const
{
	// 판단 1. 현재 모델·합성 편집 모드와 선택 상태에서 해당 애니메이션 리소스를 타임라인에 추가할 수 있는지 확인한다.
	if ((m_ModelMode || (m_CompositionMode && m_CompositionReady)) && m_Sequencer)
	{
		return m_Sequencer->Can_AppendCharacterAnimation(resource, replace, status);
	}

	if (!Target_IsCurrent() || !Selected_Binding() || resource.strTargetAssetName != m_Asset ||
		std::find(m_ClipNames.begin(), m_ClipNames.end(), resource.strRuntimeClip) == m_ClipNames.end())
	{
		status = "Select an action on this exact Character model before appending its clip.";
		return false;
	}

	if (replace && !const_cast<CCharacterActionWorkbench*>(this)->Find_Clip(m_SelectedRow))
	{
		status = "Select the Animation box to replace.";
		return false;
	}

	if (!replace)
	{
		size_t count = 0u;

		for (const auto& stage : Selected_Binding()->Stages)
		{
			count += stage.Clips.size();
		}

		if (count >= 16u)
		{
			status = "An action supports at most 16 animation clips.";
			return false;
		}
	}

	if (!replace && !m_Stage && Selected_Binding()->Stages.size() > 1u)
	{
		status = "Select one Server stage before appending a clip; stage count is fixed by PlayerSkills.";
		return false;
	}

	return true;
}

// 호출 위치 · CCharacterActionWorkbench::Render_AnimationResources
// Can_AppendCompositionAnimationResource(resource, replace, status) 검사를 통과하지 못한 경우 false를 반환한다. true 값을 m_PreviewDirty에 기록한다. 입력 resource와 replace, status를 m_Sequencer->Append_CharacterAnimation에 전달한다.
bool CCharacterActionWorkbench::Append_CompositionAnimationResource(
	const COMPOSITION_ANIMATION_RESOURCE& resource, const bool replace, string& status)
{
	if ((m_ModelMode || (m_CompositionMode && m_CompositionReady)) && m_Sequencer)
	{
		return m_Sequencer->Append_CharacterAnimation(resource, replace, status);
	}

	// 판단 1. m_AnimationResourcesDirty 갱신에 필요한 resource의 조건을 먼저 확인한다.
	// !Can_AppendCompositionAnimationResource(resource, replace, status)인 경우에는 false를 반환한다.
	if (!Can_AppendCompositionAnimationResource(resource, replace, status))
	{
		return false;
	}

	// 판단 2. replace에 따라 실행 대상이 갈린다. 이 조건이면 candidate.strClipName 갱신을 수행하고 반대쪽은 Selected_Binding 호출을
	// 수행한다.
	if (replace)
	{
		auto* current = Find_Clip(m_SelectedRow);
		auto candidate = *current;
		candidate.strClipName = resource.strRuntimeClip;
		uint32_t duration = 0u;

		if (!Clip_Duration(candidate, duration))
		{
			status = "Replacement does not contain the selected source window; the original clip was preserved.";
			return false;
		}

		*current = std::move(candidate);
	}
	else
	{
		auto* binding = Selected_Binding();
		ANIMATION_SKILL_CLIP clip;
		clip.strClipName = resource.strRuntimeClip;
		clip.strClipOccurrenceId = CEffectEditingSession::New_Id("character.clip.");
		binding->Stages[m_Stage.value_or(0u)].Clips.push_back(std::move(clip));
	}

	m_AnimationResourcesDirty = m_BindingsDirty = m_RowsDirty = m_PreviewDirty = true;
	status = "Animation binding draft updated. Save Animation writes the Product skill binding.";

	return true;
}

// 리소스 패널 포커스와 열린 합성 문서를 확인한 뒤 타임라인 편집 명령을 처리한다. 적용할 수 없으면 이유를 status에 전달한다.
// 가상 호출 경로 · ISequencerDocument::Execute_CompositionEdit(SequencerDocument.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool CCharacterActionWorkbench::Execute_CompositionEdit(const COMPOSITION_EDIT_COMMAND command, string& status)
{
	if (m_CompositionResourcesFocused && command != COMPOSITION_EDIT_COMMAND::PASTE)
	{
		status = m_Status =
			"Drag the selected catalog resource into the Sequencer; Copy and Duplicate here require a timeline selection.";
		return false;
	}

	if (m_Sequencer && (m_ModelMode || (m_CompositionMode && m_CompositionReady)))
	{
		const bool result = m_Sequencer->Execute_CompositionEdit(command, status);

		m_Status = status;
		return result;
	}

	// 판단 1. COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION인 경우의 반환값은 result이다. 다른 상태에서 사용하는 m_Status 갱신까지
	// 진행하지 않는다.
	if (command == COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION && Target_IsCurrent())
	{
		const bool result = Duplicate_AnimationClip(m_SelectedRow);
		status = m_Status;
		return result;
	}

	status = m_Status = "Open a Character composition before editing timeline occurrences.";

	return false;
}

// 모델 모드이거나 준비된 합성 모드일 때 전달받은 데이터를 시퀀서에 삽입하고 결과·상태 문구를 돌려준다.
bool CCharacterActionWorkbench::Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status)
{
	// 판단 1. 열려 있는 편집 대상이 없으면 실패 이유를 남긴다.
	if (m_Sequencer && (m_ModelMode || (m_CompositionMode && m_CompositionReady)))
	{
		const bool result = m_Sequencer->Insert_CompositionTransfer(transfer, status);

		m_Status = status;
		return result;
	}

	status = m_Status = "Open a Character composition before inserting resources.";

	return false;
}

// “Sequencer” 조작을 받으면 m_CompositionMode를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
void CCharacterActionWorkbench::Render_Actions()
{
	Render_CreateSkills();

	if (!m_ModelMode && Selected_Binding())
	{
		if (ImGui::RadioButton("Sequencer", m_CompositionMode))
		{
			if (m_BindingsDirty || m_CombatDirty)
			{
				m_Status = "Save the binding/combat draft before returning to the composition.";
			}
			else
			{
				m_CompositionMode = true;

				if (!m_CompositionReady)
				{
					Open_Composition();
				}
			}
		}

		ImGui::SameLine();

		if (ImGui::RadioButton("Skill Binding / Combat", !m_CompositionMode))
		{
			if (m_Sequencer && m_Sequencer->Is_Dirty())
			{
				m_Status = "Save the composition before editing its Product binding or combat rows.";
			}
			else
			{
				m_CompositionMode = false;
				On_WorkbenchDeactivated();
			}
		}
	}

	// 판단 1. ‘Character Actors’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::CollapsingHeader("Character Actors", ImGuiTreeNodeFlags_DefaultOpen))
	{
		if (!m_CatalogLoaded)
		{
			ImGui::TextWrapped("%s", m_Status.c_str());
		}

		ImGui::InputTextWithHint("##CharacterActionSearch", "Slot, skill ID or name", m_Search, sizeof(m_Search));

		for (size_t i = 0u; i < CLASSES.size(); ++i)
		{
			ImGui::PushID(static_cast<int>(i));

			const bool actorOpen = ImGui::TreeNodeEx(
				CLASSES[i].label,
				ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth);

			if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
			{
				const PLAYER_SKILL_DEFINITION* first = nullptr;

				for (const auto& skill : CPlayerSkillCatalog::Get_Skills())
				{
					if (skill.eCharacterClass == CLASSES[i].id &&
						(!first || Slot_Order(skill.strInputSlot) < Slot_Order(first->strInputSlot)))
					{
						first = &skill;
					}
				}

				if (first)
				{
					Select_Action(static_cast<int>(i), first->iSkillId, {});
				}
			}

			if (actorOpen)
			{
				vector<const PLAYER_SKILL_DEFINITION*> skills;

				// 판단 1-1. skills에 넣을 값은 CPlayerSkillCatalog::Get_Skills()의 각 항목에서 가져온다.
				for (const auto& skill : CPlayerSkillCatalog::Get_Skills())
				{
					if (skill.eCharacterClass == CLASSES[i].id)
					{
						skills.push_back(&skill);
					}
				}

				std::stable_sort(
					skills.begin(),
					skills.end(),
					[](const auto* a, const auto* b)
					{
						return Slot_Order(a->strInputSlot) < Slot_Order(b->strInputSlot);
					});

				for (const auto* skill : skills)
				{
					const string label =
						skill->strInputSlot + " | " + skill->strDisplayName + " | " + std::to_string(skill->iSkillId);

					if (m_Search[0] && label.find(m_Search) == string::npos)
					{
						continue;
					}

					ImGui::PushID(static_cast<int>(skill->iSkillId));

					const bool selected = m_ClassIndex == static_cast<int>(i) && m_SkillId == skill->iSkillId;
					const bool staged = skill->iComboStageCount > 1u;
					ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;

					if (selected && !m_Stage)
					{
						flags |= ImGuiTreeNodeFlags_Selected;
					}

					if (!staged)
					{
						flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
					}

					const bool open = ImGui::TreeNodeEx("Action", flags, "%s", label.c_str());

					// 판단 1-2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Select_Action을 호출한다.
					if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
					{
						Select_Action(static_cast<int>(i), skill->iSkillId, {});
					}

					if (staged && open)
					{
						for (uint32_t stage = 0u; stage < skill->iComboStageCount; ++stage)
						{
							const string stageLabel = "Stage " + std::to_string(stage + 1u);

							if (ImGui::Selectable(stageLabel.c_str(), selected && m_Stage == stage))
							{
								Select_Action(static_cast<int>(i), skill->iSkillId, stage);
							}
						}

						ImGui::TreePop();
					}

					ImGui::PopID();
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		}
	}

	if (m_ModelEditor->Render_Actions(Has_Draft()))
	{
		On_WorkbenchDeactivated();
		m_ModelMode = true;
	}

	if (m_ModelEditor->Render_MonsterActions(Has_Draft()))
	{
		On_WorkbenchDeactivated();
		m_ModelMode = true;
	}

	ImGui::TextWrapped("%s", m_Status.c_str());
}

// 화면의 “Create Skills” 항목의 입력 분기에서 m_CreateClip.clear를 호출해 편집 명령을 적용한다.
void CCharacterActionWorkbench::Render_CreateSkills()
{
	// 판단 1. ‘Create Skills’에 선택 입력이 들어온 프레임에만 m_CreateClass에 (std::max)(0, m_ClassIndex) 값을 저장한다.
	if (ImGui::Button("Create Skills"))
	{
		m_CreateClass = (std::max)(0, m_ClassIndex);
		m_CreateSkill = m_SkillId;
		m_CreateClip.clear();
		ImGui::OpenPopup("Create Skills / Key Binding");
	}

	if (!ImGui::BeginPopupModal("Create Skills / Key Binding", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	if (ImGui::BeginCombo("Character", CLASSES[m_CreateClass].label))
	{
		for (int index = 0; index < static_cast<int>(CLASSES.size()); ++index)
		{
			if (ImGui::Selectable(CLASSES[index].label, m_CreateClass == index))
			{
				m_CreateClass = index;
				m_CreateSkill = 0u;
				m_CreateClip.clear();
			}
		}

		ImGui::EndCombo();
	}

	const auto* selected = CPlayerSkillCatalog::Find_ById(m_CreateSkill);
	const string current =
		selected ? selected->strInputSlot + " | " + selected->strDisplayName : "Choose a key / skill";

	if (ImGui::BeginCombo("Key Binding", current.c_str()))
	{
		for (const auto& skill : CPlayerSkillCatalog::Get_Skills())
		{
			if (skill.eCharacterClass == CLASSES[m_CreateClass].id)
			{
				const auto label =
					skill.strInputSlot + " | " + skill.strDisplayName + " | " + std::to_string(skill.iSkillId);

				if (ImGui::Selectable(label.c_str(), skill.iSkillId == m_CreateSkill))
				{
					m_CreateSkill = skill.iSkillId;
				}
			}
		}

		ImGui::EndCombo();
	}

	if (ImGui::Button("Open Slot"))
	{
		if (m_CreateSkill && Select_Action(m_CreateClass, m_CreateSkill, {}))
		{
			ImGui::CloseCurrentPopup();
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Load Character Clips") && !Has_Draft())
	{
		Load_Class(m_CreateClass);
	}

	if (m_ClassIndex == m_CreateClass &&
		ImGui::BeginCombo("Initial Animation", m_CreateClip.empty() ? "Choose model clip" : m_CreateClip.c_str()))
	{
		for (const auto& name : m_ClipNames)
		{
			if (ImGui::Selectable(name.c_str(), name == m_CreateClip))
			{
				m_CreateClip = name;
			}
		}

		ImGui::EndCombo();
	}

	ImGui::BeginDisabled(!m_CreateSkill || m_CreateClip.empty() || m_ClassIndex != m_CreateClass || Has_Draft());

	if (ImGui::Button("Create / Bind Skill Slot"))
	{
		const auto name = m_CreateClip;

		if (Select_Action(m_CreateClass, m_CreateSkill, 0u))
		{
			auto* binding = Selected_Binding();
			const auto original = m_CompositionBaselineBinding;
			ANIMATION_SKILL_CLIP clip;
			clip.strClipName = name;
			clip.strClipOccurrenceId = CEffectEditingSession::New_Id("character.clip.");
			binding->Stages.front().Clips = {std::move(clip)};

			if (Open_Composition(false))
			{
				m_CompositionBaselineBinding = original;
				m_AnimationResourcesDirty = m_BindingsDirty = m_RowsDirty = true;
				m_Status = "Skill slot bound to its catalog key. Save writes the animation and cue owners.";
				ImGui::CloseCurrentPopup();
			}
			else
			{
				*binding = original;
			}
		}
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Keys and skill IDs come from PlayerSkills. Choose a slot, bind a model clip, then append animations and Effects in Sequencer.");
	ImGui::TextWrapped("%s", m_Status.c_str());

	if (ImGui::Button("Close"))
	{
		ImGui::CloseCurrentPopup();
	}

	ImGui::EndPopup();
}

// 호출 위치 · CCharacterActionWorkbench::Render_Actions
// currentCues의 내용을 m_Cues로 이동해 보관한다. 입력 loadSaved와 id를 m_Sequencer->Open_CharacterModelSequence에 전달한다.
bool CCharacterActionWorkbench::Open_Composition(const bool loadSaved)
{
	const auto* binding = Selected_Binding();

	if (!binding || !m_Sequencer || !Target_IsCurrent())
	{
		return false;
	}

	m_CompositionReady = false;
	string baseline;

	if (!Read_Source(
			CProjectDataRoot::Resolve(
				std::filesystem::path("Animation/Authored") / m_Asset / (m_Asset + ".animevents")),
			baseline))
	{
		m_Status = "Cannot read the Character cue baseline; the existing composition is preserved.";
		return false;
	}

	ANIMATION_EFFECT_CUE_DOCUMENT currentCues;

	// 판단 1. m_Sequencer->Stage_CharacterAction도 currentCues를 사용하므로 먼저 Load_FromText의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!CAnimationEffectCueDocument::Load_FromText(m_Asset, baseline, m_ClipNames, currentCues, m_Status))
	{
		return false;
	}

	if (!m_Sequencer->Stage_CharacterAction(m_Asset, *binding, currentCues, m_CombatRows, m_Stage))
	{
		m_Status = m_Sequencer->Status();
		return false;
	}

	const auto id = "action." + m_Asset + ".skill." + std::to_string(m_SkillId) +
					(m_Stage ? ".stage." + std::to_string(*m_Stage) : "");

	if (!m_Sequencer->Open_CharacterModelSequence(id, loadSaved))
	{
		m_Status = m_Sequencer->Status();
		return false;
	}

	m_CompositionBaselineBinding = *binding;
	m_Cues = std::move(currentCues);
	m_RowsDirty = true;
	m_CompositionCueBaseline = std::move(baseline);
	m_CompositionReady = true;
	m_PreviewDirty = false;
	m_ViewRequest.showResources = m_ViewRequest.restoreSequencer = true;
	m_Status =
		"Character composition opened. Save writes skill clips and Effect/Sound cues; Combat uses its dedicated Product editor.";

	return true;
}

// document의 내용을 m_Bindings로 이동해 보관한다. m_AnimationTool->Save_CharacterActionCompositionCues에 m_Asset, previousCues, proposedCues를 인자로 전달한다.
bool CCharacterActionWorkbench::Save_Composition()
{
	if (!m_CompositionReady || !m_Sequencer || !m_AnimationTool || !Selected_Binding() || !Target_IsCurrent())
	{
		m_Status = "Restore the selected Character composition before saving.";
		return false;
	}

	ANIMATION_SKILL_BINDING exported;
	exported.iSkillId = m_SkillId;
	ANIMATION_EFFECT_CUE_DOCUMENT cues;

	if (!m_Sequencer->Export_CharacterModelAction(exported, cues, m_Asset, m_Status, true))
	{
		return false;
	}

	auto replacement = *Selected_Binding();

	if (m_Stage)
	{
		replacement.Stages[*m_Stage] = exported.Stages.front();
	}
	else
	{
		unordered_map<string, pair<size_t, bool>> owners;

		for (size_t stage = 0; stage < replacement.Stages.size(); ++stage)
		{
			for (const auto& clip : replacement.Stages[stage].Clips)
			{
				owners.emplace(clip.strClipOccurrenceId, pair{stage, clip.isHoldPose});
			}
		}

		for (auto& stage : replacement.Stages)
		{
			stage.Clips.clear();
		}

		size_t stage = 0u;

		// 판단 1. Clips에 넣을 값은 exported.Stages.front().Clips의 각 항목에서 가져온다.
		for (auto clip : exported.Stages.front().Clips)
		{
			const auto owner = owners.find(clip.strClipOccurrenceId);

			// 판단 1-1. owner가 owners의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (owner != owners.end())
			{
				if (owner->second.first < stage)
				{
					m_Status = "Keep Server stages in order; select a Stage to edit its clip chain.";
					return false;
				}

				stage = owner->second.first;
				clip.isHoldPose = owner->second.second;
			}

			replacement.Stages[stage].Clips.push_back(std::move(clip));
		}
	}

	// Retain HOLD pose semantics for exact retained occurrences in a stage edit.
	for (auto& stage : replacement.Stages)
	{
		for (auto& clip : stage.Clips)
		{
			for (const auto& oldStage : m_CompositionBaselineBinding.Stages)
			{
				for (const auto& old : oldStage.Clips)
				{
					if (old.strClipOccurrenceId == clip.strClipOccurrenceId)
					{
						clip.isHoldPose = old.isHoldPose;
					}
				}
			}
		}
	}

	auto document = m_Bindings;
	ANIMATION_SKILL_BINDING_DOCUMENT previousDocument;

	if (!CAnimationSkillBindingDocument::Parse_Text(m_Baseline, previousDocument, m_Status))
	{
		return false;
	}

	for (auto& binding : document.Bindings)
	{
		if (binding.iSkillId == m_SkillId)
		{
			binding = replacement;
		}
	}

	if (!CAnimationSkillBindingDocument::Validate(
			document,
			m_Asset,
			CLASSES[m_ClassIndex].id,
			CPlayerSkillCatalog::Get_Skills(),
			m_ClipNames,
			m_Status))
	{
		return false;
	}

	auto previousCues = m_CompositionBaselineBinding, proposedCues = replacement;

	if (m_Stage)
	{
		previousCues.Stages = {previousCues.Stages[*m_Stage]};
		proposedCues.Stages = {proposedCues.Stages[*m_Stage]};
	}

	string committedCues;

	if (!m_AnimationTool->Save_CharacterActionCompositionCues(
			m_Asset,
			previousCues,
			proposedCues,
			cues,
			m_CompositionCueBaseline,
			committedCues,
			m_Status,
			true))
	{
		return false;
	}

	string committed;

	if (!CAnimationSkillBindingDocument::Save_AtomicWithBaseline(
			document,
			m_Asset,
			CLASSES[m_ClassIndex].id,
			CPlayerSkillCatalog::Get_Skills(),
			m_ClipNames,
			m_Baseline,
			committed,
			m_Status))
	{
		return false;
	}

	if (!m_AnimationTool->Save_CharacterActionCompositionCues(
			m_Asset,
			previousCues,
			proposedCues,
			cues,
			m_CompositionCueBaseline,
			committedCues,
			m_Status))
	{
		const auto failure = m_Status;
		string rollbackBytes, rollbackStatus;

		if (CAnimationSkillBindingDocument::Save_AtomicWithBaseline(
				previousDocument,
				m_Asset,
				CLASSES[m_ClassIndex].id,
				CPlayerSkillCatalog::Get_Skills(),
				m_ClipNames,
				committed,
				rollbackBytes,
				rollbackStatus))
		{
			m_Baseline = std::move(rollbackBytes);
			m_Status = failure + " Animation binding restored; composition draft retained.";
		}
		else
		{
			m_Baseline = std::move(committed);
			m_Status = failure + " Animation binding was saved; rollback refused: " + rollbackStatus;
		}

		return false;
	}

	m_Bindings = std::move(document);
	m_Baseline = std::move(committed);
	m_AnimationResourcesDirty = true;
	m_CompositionBaselineBinding = std::move(replacement);
	m_CompositionCueBaseline = std::move(committedCues);
	m_BindingsDirty = false;
	Refresh_Cues();

	if (!m_Sequencer->Save_WorkbenchSequence())
	{
		m_Status =
			"Product animation and cues saved. Composition arrangement remains unsaved: " + m_Sequencer->Status();
		return false;
	}

	m_Status =
		"Saved Product skill clips, Effect/Sound cues and composition arrangement. Re-enter the character to reload Product presentation.";

	return true;
}

void CCharacterActionWorkbench::Render_Timeline()
{
	if (!Selected_Binding())
	{
		ImGui::TextWrapped(
			"Select a Character action or its Parent to see the Stage, Animation, Logic, Effect, Collider, Sound and Camera lanes.");
		return;
	}

	Render_Transport();

	if (m_Sequencer && !m_PreviewDirty)
	{
		m_Duration = (std::max)(m_Duration, m_Sequencer->Preview_DurationMs());
	}

	int clock = static_cast<int>(m_PreviewDirty ? m_PreviewClock : m_Sequencer ? m_Sequencer->ClockMs() : 0u);
	ImGui::SetNextItemWidth(280.f);

	// 판단 1. ‘Time’의 값이 실제로 바뀐 경우에만 m_Sequencer->Seek을 호출한다.
	if (ImGui::SliderInt("Time##Character", &clock, 0, static_cast<int>(m_Duration), "%d ms") && Prepare_Preview())
	{
		m_Sequencer->Seek(static_cast<uint32_t>(clock));
	}

	ImGui::SameLine();
	ImGui::SetNextItemWidth(150.f);
	ImGui::SliderFloat("Zoom##Character", &m_Zoom, 20.f, 400.f, "%.0f px/s");
	ImGui::TextDisabled(
		"Animation: drag reorders, edges trim source. Collider: drag moves the hit time, right edge stretches the repeat run. Sound: drag moves the .animevents cue. Stage / Post-delay / Timing mirror PlayerSkills (read-only).");

	if (ImGui::BeginChild(
			"CharacterActionTimeline",
			{0.f, 0.f},
			ImGuiChildFlags_Borders,
			ImGuiWindowFlags_HorizontalScrollbar))
	{
		constexpr float labelWidth = CompositionTimeline::LabelWidth;
		constexpr float rowHeight = CompositionTimeline::LaneHeight, rulerHeight = CompositionTimeline::LaneHeight;
		constexpr size_t laneCount = static_cast<size_t>(LANE::COUNT);
		const float scale = m_Zoom * .001f;
		const uint32_t canvasMs = (std::max)(m_Duration, m_CanvasMs);
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const float width = (std::max)(ImGui::GetContentRegionAvail().x, labelWidth + canvasMs * scale + 80.f);
		const auto minimumMs = static_cast<uint64_t>(std::ceil(8.f / scale));

		if (!m_TimelineDisplay.ready || m_TimelineDisplay.minimumMs != minimumMs)
		{
			// 실제 행 commit 또는 최소 box 시간이 달라질 때만 정렬/ID map을 구성한다.
			// 성공한 배치를 row 순서의 정수 index로 옮겨 매 프레임 문자열 hash 조회도 없앤다.
			TIMELINE_DISPLAY_CACHE candidate;
			array<vector<LANE_INTERVAL>, laneCount> intervals;

			for (const auto& row : m_Rows)
			{
				intervals[static_cast<size_t>(row.lane)].push_back(
					{row.id, row.start, row.start + (std::max)(static_cast<uint64_t>(row.duration), minimumMs)});
			}

			unordered_map<string, size_t> displayRows;
			displayRows.reserve(m_Rows.size());

			for (size_t lane = 0u; lane < laneCount; ++lane)
			{
				candidate.laneFirstRow[lane] = candidate.totalRows;
				candidate.totalRows += Allocate_TimelineDisplayRows(std::move(intervals[lane]), displayRows);
			}

			candidate.displayRows.reserve(m_Rows.size());

			// 판단 2. candidate.displayRows에 넣을 값은 m_Rows의 각 항목에서 가져온다.
			for (const auto& row : m_Rows)
			{
				candidate.displayRows.push_back(displayRows.at(row.id));
			}

			candidate.minimumMs = minimumMs;
			candidate.ready = true;
			m_TimelineDisplay = std::move(candidate);
		}

		const auto& laneFirstRow = m_TimelineDisplay.laneFirstRow;
		const auto totalRows = m_TimelineDisplay.totalRows;
		auto* draw = ImGui::GetWindowDrawList();
		const float height = rulerHeight + rowHeight * static_cast<float>(totalRows);
		ImGui::Dummy({width, height});
		CompositionTimeline::DrawRuler(
			draw,
			{origin.x + labelWidth, origin.y},
			{origin.x + width, origin.y + rulerHeight},
			canvasMs,
			m_Zoom);

		for (size_t lane = 0u; lane < laneCount; ++lane)
		{
			const float y = origin.y + rulerHeight + rowHeight * static_cast<float>(laneFirstRow[lane]);
			draw->AddLine({origin.x, y}, {origin.x + width, y}, IM_COL32(60, 64, 72, 255));

			const auto track = CHARACTER_LANE_TRACKS[lane];
			const char* label = track == COMPOSITION_TRACK::STAGE ? "Stage" : Get_CompositionTrackInfo(track).pLabel;
			draw->AddText({origin.x + 4.f, y + 5.f}, IM_COL32(200, 204, 212, 255), label);

			const ImVec2 restoreCursor = ImGui::GetCursorScreenPos();
			ImGui::SetCursorScreenPos({origin.x + labelWidth - 28.f, y + 1.f});
			ImGui::PushID(static_cast<int>(lane));

			if (ImGui::SmallButton("+##CharacterLaneResources"))
			{
				Open_LaneResources(static_cast<LANE>(lane));
			}

			// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Open %s resources for this action.", label);
			}

			ImGui::PopID();
			ImGui::SetCursorScreenPos(restoreCursor);
		}

		const bool windowHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
		const auto clipMin = draw->GetClipRectMin(), clipMax = draw->GetClipRectMax();
		bool pointerBusy = ImGui::IsAnyItemActive() || ImGui::GetDragDropPayload() != nullptr;

		for (int button = 0; button < ImGuiMouseButton_COUNT && !pointerBusy; ++button)
		{
			pointerBusy = ImGui::IsMouseDown(button) || ImGui::IsMouseReleased(button);
		}

		const bool canCullBoxes = !pointerBusy && m_DragId.empty();
		const ImVec2 mouse = ImGui::GetMousePos();
		constexpr ImU32 colors[] = {
			IM_COL32(69, 126, 203, 255),
			IM_COL32(70, 166, 111, 255),
			IM_COL32(175, 127, 60, 255),
			IM_COL32(167, 102, 174, 255),
			IM_COL32(200, 96, 76, 255),
			IM_COL32(122, 121, 175, 255),
			IM_COL32(170, 102, 77, 255),
			IM_COL32(96, 96, 112, 255),
			IM_COL32(74, 84, 100, 255),
			IM_COL32(196, 118, 64, 255)};
		static_assert(sizeof(colors) / sizeof(colors[0]) == static_cast<size_t>(ROW_KIND::TIMING) + 1u);

		for (size_t rowIndex = 0u; rowIndex < m_Rows.size(); ++rowIndex)
		{
			const auto& row = m_Rows[rowIndex];
			const float y =
				origin.y + rulerHeight +
				rowHeight * static_cast<float>(
								laneFirstRow[static_cast<size_t>(row.lane)] + m_TimelineDisplay.displayRows[rowIndex]);
			const float startX = origin.x + labelWidth + row.start * scale;
			const float endX = startX + (std::max)(8.f, row.duration * scale);

			// 판단 4. 입력/드래그/해제 프레임은 원래 경로를 유지한다. 평상시 화면 밖 행만
			// 선택 비교와 box/hover 제출 전에 제외하며 손잡이 주변 8px는 보존한다.
			if (canCullBoxes && (endX < clipMin.x - 8.f || startX > clipMax.x + 8.f ||
								 y + rowHeight < clipMin.y - 8.f || y > clipMax.y + 8.f))
			{
				continue;
			}

			const bool selected = m_SelectedRow == row.id;
			const bool animation = row.kind == ROW_KIND::ANIMATION;
			const bool colliderEdge = row.kind == ROW_KIND::COLLIDER && row.editable;
			const ImU32 fill = row.warning ? IM_COL32(150, 82, 82, 255) : colors[static_cast<size_t>(row.kind)];
			CompositionTimeline::DrawBox(
				draw,
				{startX, y + 1.f},
				{endX, y + rowHeight - 3.f},
				fill,
				selected,
				row.label.c_str(),
				animation,
				animation || colliderEdge);

			const bool hover =
				windowHovered && mouse.x >= startX && mouse.x <= endX && mouse.y >= y && mouse.y <= y + rowHeight;

			if (!hover)
			{
				continue;
			}

			ImGui::SetTooltip("%s\n%s", row.id.c_str(), row.detail.c_str());

			if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			{
				m_SelectedRow = row.id;

				if (m_Sequencer)
				{
					m_Sequencer->Pause(true);
				}

				if (row.editable)
				{
					m_DragId = row.id;
					m_DragKind = row.kind;
					m_DragX = mouse.x;
					m_DragGesture = static_cast<int>(CompositionTimeline::HitBoxGesture(
						mouse.x,
						startX,
						endX,
						5.f,
						animation,
						animation || colliderEdge));
				}
			}
		}

		if (clock >= 0 && static_cast<uint32_t>(clock) <= canvasMs)
		{
			const float playheadX = origin.x + labelWidth + static_cast<float>(clock) * scale;
			draw->AddLine(
				{playheadX, origin.y},
				{playheadX, origin.y + height},
				m_Sequencer && m_Sequencer->Is_Active() ? IM_COL32(255, 220, 72, 230) : IM_COL32(200, 200, 200, 140),
				1.5f);
		}

		if (!m_DragId.empty() && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
		{
			const int deltaMs = static_cast<int>((ImGui::GetMousePos().x - m_DragX) * 1000.f / m_Zoom);

			Apply_BoxGesture(m_DragId, m_DragKind, m_DragGesture, deltaMs);
			m_DragId.clear();
		}
	}

	ImGui::EndChild();

	if (m_Sequencer)
	{
		m_Sequencer->Render_PreviewOverlays();
	}
}

// 캐릭터가 지원하는 탭의 검색·추가 동작은 이 세션이, 탭 선택과 종료는 공용 탭바가 담당한다.
void CCharacterActionWorkbench::Render_Resources()
{
	CCompositionResourceTabBar tabs("##CharacterResourceCategories", COMPOSITION_CATEGORY::CHARACTER);

	while (const auto track = tabs.Next_VisibleTrack(m_RequestedResourceTrack))
	{
		// 판단 1. COMPOSITION_TRACK::ANIMATION은 Render_AnimationResources, COMPOSITION_TRACK::LOGIC은
		// Render_LogicResources에서 처리한다.
		switch (*track)
		{
		case COMPOSITION_TRACK::ANIMATION:
			Render_AnimationResources();
			Render_WorkbenchAnimationResources(m_AnimationSearch);
			break;
		case COMPOSITION_TRACK::LOGIC:
			Render_LogicResources();
			break;
		case COMPOSITION_TRACK::EFFECT:
			Render_EffectResources();
			break;
		case COMPOSITION_TRACK::COLLIDER:
			Render_ColliderResources();
			break;
		case COMPOSITION_TRACK::SOUND:
			Render_SoundResources();
			break;
		case COMPOSITION_TRACK::CAMERA:
			Render_CameraResources();
			break;
		case COMPOSITION_TRACK::PATTERN:
			Render_PatternResources();
			break;
		default:
			break;
		}
	}
}

void CCharacterActionWorkbench::Render_AnimationResources()
{
	ImGui::Text("%s | %zu actual model clips", m_Asset.c_str(), m_ClipNames.size());
	ImGui::InputTextWithHint(
		"##CharacterAnimationSearch",
		"Search slot, skill, stage or clip",
		m_AnimationSearch,
		sizeof(m_AnimationSearch));

	// Catalog에는 표시 revision API가 없으므로 pointer/hash 추측 대신 실제 사용 필드만
	// 비교한다. 수치 변경은 트리와 무관하고 이름/slot/ID 변경은 다음 호출에서 정확히 감지한다.
	const auto& skills = CPlayerSkillCatalog::Get_Skills();
	const bool sameSkillLabels =
		skills.size() == m_AnimationResources.skills.size() && std::equal(
																   skills.begin(),
																   skills.end(),
																   m_AnimationResources.skills.begin(),
																   [](const auto& skill, const auto& label)
																   {
																	   return skill.iSkillId == label.skillId &&
																			  skill.strInputSlot == label.inputSlot &&
																			  skill.strDisplayName == label.displayName;
																   });

	if (m_AnimationResourcesDirty || m_AnimationResources.query != m_AnimationSearch || !sameSkillLabels)
	{
		ANIMATION_RESOURCE_CACHE candidate;
		candidate.query = m_AnimationSearch;
		candidate.skills.reserve(skills.size());
		unordered_map<uint32_t, const PLAYER_SKILL_DEFINITION*> skillIndex;
		skillIndex.reserve(skills.size());

		// 판단 1. candidate.skills에 넣을 값은 skills의 각 항목에서 가져온다.
		for (const auto& skill : skills)
		{
			candidate.skills.push_back({skill.iSkillId, skill.strInputSlot, skill.strDisplayName});
			skillIndex.emplace(skill.iSkillId, &skill);
		}

		string query = candidate.query;
		std::transform(
			query.begin(),
			query.end(),
			query.begin(),
			[](unsigned char c)
			{
				return static_cast<char>(std::tolower(c));
			});

		const auto matches = [&query](const string_view value)
		{
			return query.empty() || std::search(
										value.begin(),
										value.end(),
										query.begin(),
										query.end(),
										[](unsigned char left, unsigned char right)
										{
											return std::tolower(left) == right;
										}) != value.end();
		};
		set<string> linked;
		string searchText;

		for (const auto& binding : m_Bindings.Bindings)
		{
			const auto foundSkill = skillIndex.find(binding.iSkillId);
			const auto* skill = foundSkill == skillIndex.end() ? nullptr : foundSkill->second;
			const string action =
				skill ? skill->strInputSlot + " | " + skill->strDisplayName + " | " + std::to_string(binding.iSkillId)
					  : std::to_string(binding.iSkillId);

			for (size_t stage = 0u; stage < binding.Stages.size(); ++stage)
			{
				const string stageLabel = "Stage " + std::to_string(stage + 1u);

				for (const auto& clip : binding.Stages[stage].Clips)
				{
					linked.insert(clip.strClipName);

					if (!query.empty())
					{
						searchText.clear();
						searchText.append(action).append(" ").append(stageLabel).append(" ").append(clip.strClipName);

						if (!matches(searchText))
						{
							continue;
						}
					}

					InsertResourceTree(
						candidate.tree,
						{"Skill actions", action, stageLabel},
						candidate.clips.size(),
						clip.strClipName.find('\n') == string::npos);
					candidate.clips.push_back(clip.strClipName);
				}
			}
		}

		for (const auto& name : m_ClipNames)
		{
			if (linked.contains(name) || !matches(name))
			{
				continue;
			}

			InsertResourceTree(
				candidate.tree,
				{"Other model clips"},
				candidate.clips.size(),
				name.find('\n') == string::npos);
			candidate.clips.push_back(name);
		}

		FinalizeResourceTree(candidate.tree);
		m_AnimationResources = std::move(candidate);
		m_AnimationResourcesDirty = false;
	}

	if (m_AnimationResources.clips.empty())
	{
		ImGui::TextDisabled("No matching clips in this model.");
	}

	RenderResourceTree(
		m_AnimationResources.tree,
		[&](const size_t index)
		{
			const auto& name = m_AnimationResources.clips[index];
			ImGui::PushID(static_cast<int>(index));

			if (ImGui::Selectable(name.c_str(), m_SelectedResource == name))
			{
				m_SelectedResource = name;
			}

			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			{
				COMPOSITION_ANIMATION_RESOURCE resource;
				resource.strTargetAssetName = m_Asset;
				resource.strRuntimeClip = name;
				Append_CompositionAnimationResource(resource, false, m_Status);
			}

			ImGui::PopID();
		});
	COMPOSITION_ANIMATION_RESOURCE selected;
	selected.strTargetAssetName = m_Asset;
	selected.strRuntimeClip = m_SelectedResource;
	string appendStatus, replaceStatus;
	const bool canAppend = Can_AppendCompositionAnimationResource(selected, false, appendStatus);
	const bool canReplace = Can_AppendCompositionAnimationResource(selected, true, replaceStatus);
	ImGui::BeginDisabled(!canAppend);

	// 판단 2. ‘Append Clip’에 선택 입력이 들어온 프레임에만 Append_CompositionAnimationResource을 호출한다.
	if (ImGui::Button("Append Clip"))
	{
		Append_CompositionAnimationResource(selected, false, m_Status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!canReplace);

	if (ImGui::Button("Replace selected Animation"))
	{
		Append_CompositionAnimationResource(selected, true, m_Status);
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Select an action and a resource clip. Append adds it to the selected Stage; Replace changes the selected Animation box. Save Animation stores the binding.");
}

// 호출 위치 · CCharacterActionWorkbench::Render_Timeline
// true 값을 m_ViewRequest.expandResources에 기록한다.
void CCharacterActionWorkbench::Open_LaneResources(const LANE lane)
{
	static_assert(CHARACTER_LANE_TRACKS.size() == static_cast<size_t>(LANE::COUNT));
	m_RequestedResourceTrack =
		lane == LANE::STAGE ? COMPOSITION_TRACK::ANIMATION : CHARACTER_LANE_TRACKS[static_cast<size_t>(lane)];
	m_ViewRequest.showResources = m_ViewRequest.focusResources = m_ViewRequest.expandResources = true;
}

// 현재 도구 창에 “Server timing (PlayerSkills.json, read-only)”, “Hit logic (HitShapes, DURATION / AREA_OVERLAP)” 항목을 구성해 표시한다.
void CCharacterActionWorkbench::Render_LogicResources()
{
	const auto* skill = CPlayerSkillCatalog::Find_ById(m_SkillId);

	if (!skill || !Selected_Binding())
	{
		ImGui::TextDisabled("Select an action to list its Server timing and hit logic.");
		return;
	}

	ImGui::SeparatorText("Server timing (PlayerSkills.json, read-only)");
	ImGui::Text("cooldownMs: %u", skill->iCooldownMs);

	const auto found = m_SkillTimings.find(m_SkillId);

	if (found == m_SkillTimings.end())
	{
		ImGui::TextDisabled("Timing rows are unavailable; fix PlayerSkills.json and Reload.");
	}
	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	else if (
		ImGui::BeginTable(
			"##CharacterTiming",
			6,
			ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("Stage");
		ImGui::TableSetupColumn("actionDurationMs");
		ImGui::TableSetupColumn("hitTimeMs");
		ImGui::TableSetupColumn("comboAdvanceMs");
		ImGui::TableSetupColumn("inputOpenMs");
		ImGui::TableSetupColumn("inputCloseMs");
		ImGui::TableHeadersRow();

		for (size_t i = 0u; i < found->second.size(); ++i)
		{
			const auto& timing = found->second[i];
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::Text("%zu", i + 1u);
			ImGui::TableNextColumn();
			ImGui::Text("%u", timing.actionDurationMs);
			ImGui::TableNextColumn();
			ImGui::Text("%u", timing.hitTimeMs);

			if (timing.combo)
			{
				ImGui::TableNextColumn();
				ImGui::Text("%u", timing.comboAdvanceMs);
				ImGui::TableNextColumn();
				ImGui::Text("%u", timing.inputOpenMs);
				ImGui::TableNextColumn();
				ImGui::Text("%u", timing.inputCloseMs);
			}
			else
			{
				for (int column = 0; column < 3; ++column)
				{
					ImGui::TableNextColumn();
					ImGui::TextDisabled("-");
				}
			}
		}

		ImGui::EndTable();
	}

	ImGui::TextWrapped(
		"Edit these in the F1 Balance Tool; Publish-GameplayBalance.ps1 and a Server restart apply them. The timeline Logic lane mirrors them as Timing boxes.");
	ImGui::SeparatorText("Hit logic (HitShapes, DURATION / AREA_OVERLAP)");
	size_t count = 0u;

	for (const auto& value : m_CombatRows)
	{
		// 판단 2. 이번 순회가 찾는 스킬 ID는 m_SkillId다. value.iSkillId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (value.iSkillId != m_SkillId)
		{
			continue;
		}

		++count;

		const string label = value.strLogicId + " -> " + value.strResultKind;

		if (ImGui::Selectable(label.c_str(), m_SelectedRow == value.strLogicId))
		{
			m_SelectedRow = value.strLogicId;
		}
	}

	if (!count)
	{
		ImGui::TextDisabled("This skill has no HitShapes rows; the Server uses hitTimeMs and maximumRange.");
	}
}

// “Refresh Effect resources” 조작을 받으면 m_EffectInventoryLoaded를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
void CCharacterActionWorkbench::Render_EffectResources()
{
	if (!m_EffectInventoryLoaded || ImGui::Button("Refresh Effect resources"))
	{
		vector<CEffectAuthoringResourceTree::RESOURCE> resources;

		if (CEffectAuthoringResourceTree::Read_V1Inventory(resources, m_Status))
		{
			vector<string> ids;

			// 판단 1. ids에 넣을 값은 resources의 각 항목에서 가져온다.
			for (const auto& resource : resources)
			{
				ids.push_back(resource.strAssetId);
			}

			m_EffectIds = std::move(ids);
			m_EffectInventoryLoaded = true;
			m_EffectResources.dirty = true;
		}
	}

	if (m_EffectResources.dirty)
	{
		NAMED_RESOURCE_CACHE candidate;
		set<string> linked;

		// 판단 2. ROW_KIND::EFFECT 상태에 들어온 경우의 동작은 insert 호출로 처리한다.
		for (const auto& row : m_Rows)
		{
			if (row.kind == ROW_KIND::EFFECT)
			{
				linked.insert(row.asset);
			}
		}

		candidate.rows.reserve(m_EffectIds.size());

		for (const auto& id : m_EffectIds)
		{
			const string label = (linked.contains(id) ? "[Linked] " : "") + id;

			InsertResourceTree(candidate.tree, {}, candidate.rows.size(), label.find('\n') == string::npos);
			candidate.rows.push_back({id, label});
		}

		FinalizeResourceTree(candidate.tree);
		candidate.dirty = false;
		m_EffectResources = std::move(candidate);
	}

	RenderResourceTree(
		m_EffectResources.tree,
		[this](const size_t index)
		{
			const auto& row = m_EffectResources.rows[index];

			if (ImGui::Selectable(row.label.c_str(), m_SelectedResource == row.id))
			{
				m_SelectedResource = row.id;
			}

			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && m_pAuthoring)
			{
				m_pAuthoring->Open_CharacterEffectResource(row.id);
			}
		});
}

// “Add Collider” 조작을 받으면 m_AddCollider를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
void CCharacterActionWorkbench::Render_ColliderResources()
{
	size_t count = 0u;

	for (const auto& value : m_CombatRows)
	{
		// 판단 1. 이번 순회가 찾는 스킬 ID는 m_SkillId다. value.iSkillId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (value.iSkillId != m_SkillId)
		{
			continue;
		}

		++count;

		const string label = value.strResultKind + " | " + value.strColliderId;

		if (ImGui::Selectable(label.c_str(), m_SelectedRow == value.strColliderId))
		{
			m_SelectedRow = value.strColliderId;
		}
	}

	if (!count)
	{
		ImGui::TextDisabled("This skill has no HitShapes colliders.");
	}

	ImGui::Separator();
	ImGui::BeginDisabled(!Selected_Binding());

	// 판단 2. ‘Add Collider’에 선택 입력이 들어온 프레임에만 m_AddCollider에 true 값을 저장한다.
	if (ImGui::Button("Add Collider"))
	{
		m_AddCollider = true;
	}

	ImGui::EndDisabled();
	Help_Marker(
		"Creates skill<id>.stage<n>.caster.hit<k>.<result> in the HitShapes owner at the playhead of the selected stage. A selected collider is copied as the shape prototype; otherwise the row defaults are used. Save Combat writes it.");
}

// 화면의 “Add Sound at playhead” 항목의 입력 분기에서 Add_SoundAtPlayhead를 호출해 편집 명령을 적용한다.
void CCharacterActionWorkbench::Render_SoundResources()
{
	ImGui::Text("%s | %zu catalog events", m_Asset.c_str(), m_SoundEventNames.size());

	if (m_SoundEventNames.empty())
	{
		ImGui::TextWrapped("%s", m_SoundStatus.c_str());
	}

	if (m_SoundResources.dirty)
	{
		NAMED_RESOURCE_CACHE candidate;
		set<string> linked;

		// 판단 1. ROW_KIND::SOUND 상태에 들어온 경우의 동작은 insert 호출로 처리한다.
		for (const auto& row : m_Rows)
		{
			if (row.kind == ROW_KIND::SOUND)
			{
				linked.insert(row.asset);
			}
		}

		candidate.rows.reserve(m_SoundEventNames.size());

		// 판단 2. candidate.rows에 넣을 값은 m_SoundEventNames의 각 항목에서 가져온다.
		for (const auto& name : m_SoundEventNames)
		{
			const auto variants = m_SoundEvents.find(name);
			const size_t variantCount = variants == m_SoundEvents.end() ? 0u : variants->second.size();
			const string label = (linked.contains(name) ? "[Linked] " : "") + name +
								 (variantCount ? " (" + std::to_string(variantCount) + ")" : " (unresolved)");

			InsertResourceTree(candidate.tree, {}, candidate.rows.size(), label.find('\n') == string::npos);
			candidate.rows.push_back({name, label});
		}

		FinalizeResourceTree(candidate.tree);
		candidate.dirty = false;
		m_SoundResources = std::move(candidate);
	}

	RenderResourceTree(
		m_SoundResources.tree,
		[this](const size_t index)
		{
			const auto& row = m_SoundResources.rows[index];

			if (ImGui::Selectable(row.label.c_str(), m_SelectedResource == row.id))
			{
				m_SelectedResource = row.id;
			}

			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			{
				Preview_Sound(row.id);
			}
		});
	ImGui::Separator();
	ImGui::BeginDisabled(m_SelectedResource.empty() || !m_AnimationTool || !Target_IsCurrent());

	// 판단 3. ‘Add Sound at playhead’에 선택 입력이 들어온 프레임에만 Add_SoundAtPlayhead을 호출한다.
	if (ImGui::Button("Add Sound at playhead"))
	{
		Add_SoundAtPlayhead(m_SelectedResource);
	}

	ImGui::EndDisabled();
	Help_Marker(
		"The selected catalog event becomes a SOUND row on the Animation box under the playhead, at that box's own source time. CAnimation_Tool writes the .animevents owner atomically.");
	ImGui::TextWrapped(
		"Double-click previews the first wav variant. Select an event and Add Sound at playhead, then move or retire it from the Sound box in Box Detail.");
}

// 현재 도구 창에 “Camera shake cues (.animevents SHAKE, read-only)” 항목을 구성해 표시한다.
void CCharacterActionWorkbench::Render_CameraResources()
{
	ImGui::SeparatorText("Camera shake cues (.animevents SHAKE, read-only)");
	size_t count = 0u;

	for (const auto& row : m_Rows)
	{
		if (row.kind != ROW_KIND::SHAKE)
		{
			continue;
		}

		const auto cue = std::find_if(
			m_Cues.Shakes.begin(),
			m_Cues.Shakes.end(),
			[&](const auto& value)
			{
				return value.strClipName == row.clip && value.iStartMs == row.source;
			});

		// 판단 1. m_Cues.Shakes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (cue == m_Cues.Shakes.end())
		{
			continue;
		}

		++count;
		char label[256]{};
		std::snprintf(
			label,
			sizeof(label),
			"%s @ %u ms | %.2fs (in %.2f / out %.2f) | fwd %.2f right %.2f up %.2f fov %.2f",
			row.clip.c_str(),
			row.source,
			cue->Spec.fDurationSeconds,
			cue->Spec.fBlendInSeconds,
			cue->Spec.fBlendOutSeconds,
			cue->Spec.Forward.fAmplitude,
			cue->Spec.Right.fAmplitude,
			cue->Spec.Up.fAmplitude,
			cue->Spec.Fov.fAmplitude);

		if (ImGui::Selectable(label, m_SelectedRow == row.id))
		{
			m_SelectedRow = row.id;
		}
	}

	if (!count)
	{
		ImGui::TextDisabled("The selected action has no SHAKE rows inside its clip source windows.");
	}

	ImGui::TextWrapped(
		"Camera shakes are Character presentation only; the payload is authored on the SHAKE row of the source cue editor.");
}

// 현재 도구 창에 “All stages” 항목을 구성해 표시한다.
void CCharacterActionWorkbench::Render_PatternResources()
{
	const auto* skill = CPlayerSkillCatalog::Find_ById(m_SkillId);

	if (!skill || m_ClassIndex < 0 || !Selected_Binding())
	{
		ImGui::TextDisabled("Select an action in Composition Actions.");
		return;
	}

	ImGui::Text("Class: %s (%s)", CLASSES[m_ClassIndex].label, m_Asset.c_str());
	ImGui::Text("Action: %s | %s", skill->strActionId.c_str(), skill->strDisplayName.c_str());
	ImGui::Text(
		"Skill %u | slot %s | %s | %zu Server stage(s)",
		skill->iSkillId,
		skill->strInputSlot.c_str(),
		Skill_KindLabel(skill->eSkillKind),
		Selected_Binding()->Stages.size());

	if (m_Stage)
	{
		ImGui::Text("Selected stage: %u", *m_Stage + 1u);
	}
	else
	{
		ImGui::TextUnformatted("All stages");
	}

	ImGui::TextWrapped(
		"A player skill is the Character pattern unit. Its id, slot and stage count come from PlayerSkills.json and cannot be created or renamed here.");
}

// 상세·일반 패널 모두 현재 포커스를 기록해 단축키와 클립보드의 대상을 같은 방식으로 결정한다.
void CCharacterActionWorkbench::Track_WorkbenchFocus(const COMPOSITION_WORKBENCH_PANE pane)
{
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		m_CompositionResourcesFocused = pane == COMPOSITION_WORKBENCH_PANE::RESOURCES;
	}

	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		m_Interaction = true;
	}
}

// 화면의 “Edit Effect resource” 항목의 입력 분기에서 m_OpenEffect를 호출해 편집 명령을 적용한다.
void CCharacterActionWorkbench::Render_Details()
{
	if (m_BoneEditor && ImGui::CollapsingHeader("Bone & Animation Edit", ImGuiTreeNodeFlags_DefaultOpen))
	{
		m_BoneEditor->Render();
	}

	const auto found = std::find_if(
		m_Rows.begin(),
		m_Rows.end(),
		[&](const auto& row)
		{
			return row.id == m_SelectedRow;
		});

	if (found == m_Rows.end())
	{
		ImGui::TextDisabled("Select a Stage, Animation, Timing, Effect, Collider, Logic, Result, Sound or Camera box.");
		return;
	}

	const ROW row = *found;
	ImGui::TextWrapped("%s", row.label.c_str());
	ImGui::TextWrapped("%s", row.id.c_str());
	ImGui::Text("Stage %u | %u + %u ms", row.stage + 1u, row.start, row.duration);
	ImGui::TextWrapped("%s", row.detail.c_str());

	// 판단 1. ROW_KIND::ANIMATION은 Render_AnimationDetail, ROW_KIND::RESULT은 Render_CombatDetail에서 처리한다.
	switch (row.kind)
	{
	case ROW_KIND::ANIMATION:
		Render_AnimationDetail(row);
		break;
	case ROW_KIND::COLLIDER:
	case ROW_KIND::LOGIC:
	case ROW_KIND::RESULT:
		Render_CombatDetail(row);
		break;
	case ROW_KIND::STAGE:
	case ROW_KIND::GAP:
	case ROW_KIND::TIMING:
		Render_StageDetail(row);
		break;
	case ROW_KIND::SOUND:
		Render_SoundDetail(row);
		break;
	default:
		// 판단 1-1. ‘Edit Effect resource’에 선택 입력이 들어온 프레임에만 m_pAuthoring->Open_CharacterEffectResource을
		// 호출한다.
		if (!row.asset.empty() && m_pAuthoring && ImGui::Button("Edit Effect resource"))
		{
			m_pAuthoring->Open_CharacterEffectResource(row.asset);
		}
		Render_CueOwnerSection(row);
		break;
	}
}

// 화면의 “Step” 항목의 입력 분기에서 Seek를 호출해 편집 명령을 적용한다.
void CCharacterActionWorkbench::Render_Transport()
{
	// 판단 1. ‘Play’에 선택 입력이 들어온 프레임에만 Execute_WorkbenchAction을 호출한다.
	if (ImGui::Button("Play##CharacterAction"))
	{
		Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION::PLAY_PREVIEW, m_Status);
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_Sequencer || !m_Sequencer->Is_Active());

	if (ImGui::Button(m_Sequencer && m_Sequencer->Is_Paused() ? "Resume##CharacterAction" : "Pause##CharacterAction") &&
		m_Sequencer)
	{
		m_Sequencer->Pause(!m_Sequencer->Is_Paused());
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Step##CharacterAction") && Prepare_Preview())
	{
		m_Sequencer->Seek(m_Sequencer->ClockMs() + 33u);
	}

	ImGui::SameLine();

	if (ImGui::Button("Stop##CharacterAction"))
	{
		Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW, m_Status);
	}

	ImGui::SameLine();

	if (ImGui::Button("Reload##CharacterAction"))
	{
		m_Reload = true;
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!m_BindingsDirty);

	if (ImGui::Button("Save Animation"))
	{
		m_SaveBindings = true;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!m_CombatDirty);

	if (ImGui::Button("Save Combat"))
	{
		m_SaveCombat = true;
	}

	ImGui::EndDisabled();

	if (m_BindingsDirty || m_CombatDirty)
	{
		ImGui::SameLine();
		ImGui::TextDisabled("Draft");
	}
	else if (m_CombatPublishPending)
	{
		ImGui::SameLine();
		ImGui::TextColored(WARNING_TEXT, "Combat saved: publish + Server restart pending");
	}
}

// 상세 창과 공통 복제가 같은 stage에 새 occurrence ID를 가진 사본을 원본 바로 뒤에 삽입한다.
bool CCharacterActionWorkbench::Duplicate_AnimationClip(const string& occurrenceId)
{
	if (auto* binding = Selected_Binding())
	{
		for (auto& stage : binding->Stages)
		{
			const auto clip = std::find_if(
				stage.Clips.begin(),
				stage.Clips.end(),
				[&](const auto& value)
				{
					return value.strClipOccurrenceId == occurrenceId;
				});

			// 판단 1. stage.Clips의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (clip == stage.Clips.end())
			{
				continue;
			}

			auto copy = *clip;
			copy.strClipOccurrenceId = CEffectEditingSession::New_Id("character.clip.");
			stage.Clips.insert(clip + 1, std::move(copy));
			m_AnimationResourcesDirty = m_BindingsDirty = m_RowsDirty = m_PreviewDirty = true;
			m_Status = "Animation occurrence duplicated.";
			return true;
		}
	}

	m_Status = "Select an animation occurrence on the current Character model.";

	return false;
}

// 같은 clip ID를 상세 창과 공통 Delete에서 찾는다. Server stage에는 재생할 clip 한 개가 남아야 한다.
bool CCharacterActionWorkbench::Remove_AnimationClip(const string& occurrenceId)
{
	if (auto* binding = Selected_Binding())
	{
		for (auto& stage : binding->Stages)
		{
			const auto clip = std::find_if(
				stage.Clips.begin(),
				stage.Clips.end(),
				[&](const auto& value)
				{
					return value.strClipOccurrenceId == occurrenceId;
				});

			// 판단 1. stage.Clips의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (clip == stage.Clips.end())
			{
				continue;
			}

			if (stage.Clips.size() == 1u)
			{
				m_Status = "Every Server stage needs at least one animation clip.";
				return false;
			}

			stage.Clips.erase(clip);
			m_AnimationResourcesDirty = m_BindingsDirty = m_RowsDirty = m_PreviewDirty = true;
			m_SelectedRow.clear();
			m_Status = "Animation occurrence removed.";
			return true;
		}
	}

	m_Status = "The selected animation occurrence is unavailable.";

	return false;
}

// “Save Combat” 조작을 받으면 m_SaveCombat를 true로 갱신해 선택 상태를 다음 프레임에 유지한다.
void CCharacterActionWorkbench::Render_CombatDetail(const ROW& row)
{
	const auto found = std::find_if(
		m_CombatRows.begin(),
		m_CombatRows.end(),
		[&](const auto& value)
		{
			return value.strColliderId == row.id || value.strLogicId == row.id || value.strResultId == row.id;
		});

	if (found == m_CombatRows.end())
	{
		return;
	}

	auto& value = *found;
	ImGui::SeparatorText("Collider -> Logic -> Result");
	ImGui::TextWrapped(
		"%s\nAREA_OVERLAP: %s\n%s: %s",
		value.strColliderId.c_str(),
		value.strLogicId.c_str(),
		value.strResultKind.c_str(),
		value.strResultId.c_str());

	if (const auto* skill = CPlayerSkillCatalog::Find_ById(value.iSkillId))
	{
		if (value.strResultKind == "DAMAGE")
		{
			ImGui::Text("Damage: %u%% attack power", skill->iDamageRatePercent);
		}
		else if (value.strResultKind == "STAGGER")
		{
			ImGui::Text("Stagger: %u", skill->iStaggerDamage);
		}
		else if (value.strResultKind == "COUNTER")
		{
			ImGui::Text("Counter power: %u", skill->iCounterPower);
		}
	}

	ImGui::TextWrapped(
		"Result power comes from PlayerSkills. Each collider submits only its connected Result on the Server.");
	bool changed = false;
	ImGui::BeginDisabled(value.bContact);
	changed |= Edit_U32(
		value.iProjectileIndex == UINT32_MAX ? "Action / stage time (ms)" : "Projectile local time (ms)",
		value.iTimeMs);
	ImGui::EndDisabled();

	if (value.iProjectileIndex != UINT32_MAX)
	{
		ImGui::Text("Owner: Projectile %u | starts at %u ms", value.iProjectileIndex + 1u, value.iProjectileStartMs);
		ImGui::TextWrapped(
			"The wire shows the authored shape at the caster root. Projectile travel and spatial contact are evaluated by the Server.");
	}
	else
	{
		ImGui::TextUnformatted("Owner: Caster");

		const auto limit = Collider_LimitMs(value.iStageIndex);
		const uint64_t finalMs =
			value.iTimeMs +
			static_cast<uint64_t>(value.iRepeatCount > 0u ? value.iRepeatCount - 1u : 0u) * value.iRepeatMs;

		if (finalMs > limit)
		{
			ImGui::TextColored(
				WARNING_TEXT,
				"Last hit at %llu ms passes the Server limit of %u ms; Save Combat will reject it.",
				static_cast<unsigned long long>(finalMs),
				limit);
		}
		else
		{
			ImGui::Text("Last hit at %llu ms | Server limit %u ms", static_cast<unsigned long long>(finalMs), limit);
		}
	}

	if (value.bContact)
	{
		ImGui::TextWrapped(
			"CONTACT has no fixed hit time. Its box marks the projectile start; the Server triggers the result when contact occurs.");
	}

	changed |= Edit_U32("Repeat count", value.iRepeatCount, 64);
	changed |= Edit_U32("Repeat interval (ms)", value.iRepeatMs, 100000);
	changed |= Edit_Double("Range (m)", value.fRange, .001f, 1000.f);
	changed |= Edit_Double("Width (m)", value.fWidth, 0.f, 1000.f);
	changed |= Edit_Double("Height (m)", value.fHeight, 0.f, 1000.f);
	changed |= Edit_Double("Forward offset (m)", value.fOffset, -1000.f, 1000.f);
	changed |= Edit_Double("Inner radius (m)", value.fInner, 0.f, 1000.f);
	changed |= Edit_Double("Fan angle (degrees)", value.fAngleDegrees, 0.f, 360.f);
	int shape = static_cast<int>(value.iAreaType) - 1;

	// 판단 1. ‘Shape’의 값이 실제로 바뀐 경우에만 value.iAreaType에 static_cast<uint32_t>(shape + 1) 값을 저장한다.
	if (ImGui::Combo("Shape", &shape, "Circle / Ring\0Box\0Fan\0"))
	{
		value.iAreaType = static_cast<uint32_t>(shape + 1);
		changed = true;
	}

	if (changed)
	{
		m_CombatDirty = m_RowsDirty = m_PreviewDirty = true;
	}

	if (ImGui::Button("Save Combat##Detail"))
	{
		m_SaveCombat = true;
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(value.iProjectileIndex != UINT32_MAX);

	if (ImGui::Button("Remove Collider"))
	{
		m_RemoveCollider = value.strColliderId;
	}

	ImGui::EndDisabled();
	Help_Marker(
		"Retires this Collider / Logic / Result triplet in the HitShapes owner. The last hit of a stage without projectiles stays, because the publisher rejects an empty stage. Save Combat writes the change.");
	ImGui::TextWrapped("Save updates HitShapes authoring only.");

	if (m_CombatPublishPending)
	{
		ImGui::TextColored(
			WARNING_TEXT,
			"Saved HitShapes await Tools/GameplayPipeline/Publish-GameplayBalance.ps1 -Mode Publish and a Server restart.");
	}
	else
	{
		ImGui::TextWrapped("Runtime needs Publish-GameplayBalance.ps1 -Mode Publish and a Server restart after Save.");
	}
}

// 화면의 “Earlier” 항목의 입력 분기에서 Move_Clip를 호출해 편집 명령을 적용한다.
void CCharacterActionWorkbench::Render_AnimationDetail(const ROW& row)
{
	auto* clip = Find_Clip(row.id);

	// 판단 1. clip의 멤버 iSourceStartMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!clip)
	{
		return;
	}

	auto candidate = *clip;
	bool changed = Edit_U32("Source start (ms)", candidate.iSourceStartMs, 60000);
	changed |= Edit_U32("Source length (0 = remainder)", candidate.iPlayMs, 60000);
	changed |= ImGui::DragFloat("Playback rate", &candidate.fPlayRate, .01f, .05f, 16.f, "%.3f");

	if (changed)
	{
		uint32_t duration;

		if (Clip_Duration(candidate, duration))
		{
			*clip = candidate;
			m_AnimationResourcesDirty = m_BindingsDirty = m_RowsDirty = m_PreviewDirty = true;
		}
		else
		{
			m_Status = "The requested source window exceeds this model clip; the prior values were kept.";
		}
	}

	if (uint32_t wall = 0u; Clip_Duration(*clip, wall))
	{
		// Derived like Rebuild_Rows' source window; playMs == 0 resolves to the clip remainder.
		const auto sourceOut = clip->iSourceStartMs + static_cast<uint32_t>(std::ceil(wall * clip->fPlayRate));
		ImGui::Text("Source out: %u ms (derived) | wall length: %u ms", sourceOut, wall);
	}

	ImGui::TextWrapped(
		"The source length is divided by playback rate. Server action duration and judgement timing remain separately authored.");

	const int direction = CompositionTimeline::Render_ReorderButtons("CharacterAnimationSelection");

	if (direction != 0)
	{
		Move_Clip(row.id, direction);
	}

	ImGui::SameLine();

	if (ImGui::Button("Duplicate") && Duplicate_AnimationClip(row.id))
	{
		return;
	}

	ImGui::SameLine();

	// 판단 2. ‘Remove’에 선택 입력이 들어온 프레임에만 Remove_AnimationClip을 호출한다.
	if (ImGui::Button("Remove"))
	{
		Remove_AnimationClip(row.id);
		return;
	}

	if (ImGui::Button("Save Animation##Detail"))
	{
		m_SaveBindings = true;
	}

	if (ImGui::CollapsingHeader("Edit this clip's cues"))
	{
		Render_CueEditor(row);
	}
}

// Stage_Timing에 row.stage를 인자로 전달한다.
void CCharacterActionWorkbench::Render_StageDetail(const ROW& row)
{
	ImGui::SeparatorText(row.kind == ROW_KIND::TIMING ? "Server timing (read-only)" : "Server stage (read-only)");

	const STAGE_SUMMARY* summary = row.stage < m_StageSummaries.size() ? &m_StageSummaries[row.stage] : nullptr;

	if (summary)
	{
		ImGui::Text("Clip wall end: %u ms", summary->clipEndMs);

		// 판단 1. 타이밍 자료가 없는 단계에는 클립 길이와 액션 길이의 유효한 차이가 없다. 상세 화면에서 해당 비교를 생략한다.
		if (!summary->hasTiming)
		{
			ImGui::TextDisabled("PlayerSkills.json timing is unavailable for this stage.");
		}
		else
		{
			ImGui::Text("Server actionDurationMs: %u ms", summary->actionDurationMs);

			if (summary->actionDurationMs >= summary->clipEndMs)
			{
				ImGui::Text("Post-delay: %u ms", summary->actionDurationMs - summary->clipEndMs);
			}
			else
			{
				ImGui::TextColored(
					WARNING_TEXT,
					"Clips overrun the Server action by %u ms; the publisher clamps hit times to actionDurationMs.",
					summary->clipEndMs - summary->actionDurationMs);
			}
		}
	}

	if (const auto* timing = Stage_Timing(row.stage))
	{
		ImGui::Text("hitTimeMs: %u", timing->hitTimeMs);

		if (timing->combo)
		{
			ImGui::Text(
				"comboAdvanceMs: %u | input window: %u .. %u ms",
				timing->comboAdvanceMs,
				timing->inputOpenMs,
				timing->inputCloseMs);
		}

		ImGui::Text("Caster hit limit for Save Combat: %u ms", Collider_LimitMs(row.stage));
	}

	if (const auto* skill = CPlayerSkillCatalog::Find_ById(m_SkillId))
	{
		ImGui::Text("cooldownMs: %u", skill->iCooldownMs);
	}

	ImGui::TextWrapped(
		"actionDurationMs and the other timing fields are Server truth in Data/Balance/PlayerSkills.json. Edit them in the F1 Balance Tool, run Publish-GameplayBalance.ps1 and restart Server; this Workbench never writes PlayerSkills.json. Save Animation changes only the presentation clips.");
}

// 화면의 “Preview” 항목의 입력 분기에서 Preview_Sound를 호출해 편집 명령을 적용한다.
void CCharacterActionWorkbench::Render_SoundDetail(const ROW& row)
{
	ImGui::SeparatorText("Sound cue (.animevents SOUND)");
	ImGui::Text("Event: %s", row.asset.c_str());
	ImGui::Text("Action clock: %u ms | source clip %s at %u ms", row.start, row.clip.c_str(), row.source);

	const auto found = m_SoundEvents.find(row.asset);

	if (found == m_SoundEvents.end())
	{
		ImGui::TextColored(
			WARNING_TEXT,
			"CharacterSoundCatalog.json has no event row for this class: %s",
			m_SoundStatus.c_str());
	}
	else if (found->second.empty())
	{
		ImGui::TextColored(
			WARNING_TEXT,
			"Unresolved: the catalog row has no wav variants yet, so runtime skips this cue.");
	}
	else
	{
		ImGui::Text("%zu equally weighted variant(s):", found->second.size());

		for (const auto& variant : found->second)
		{
			ImGui::BulletText("%s", variant.c_str());
		}

		// 판단 1. ‘Preview’에 선택 입력이 들어온 프레임에만 Preview_Sound을 호출한다.
		if (ImGui::Button("Preview##Sound"))
		{
			Preview_Sound(row.asset);
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(m_SoundPreviewHandle == 0u);

		if (ImGui::Button("Stop preview##Sound"))
		{
			Stop_SoundPreview();
		}

		ImGui::EndDisabled();
	}

	// One owner: CAnimation_Tool validates and replaces the .animevents document
	// atomically, and refuses while its own cue draft is unsaved.
	if (m_SoundEditRow != row.id)
	{
		m_SoundEditRow = row.id;
		m_SoundEditEvent = row.asset;
		m_SoundEditStartMs = row.source;
	}

	if (ImGui::BeginCombo("Event##SoundEdit", m_SoundEditEvent.c_str()))
	{
		for (const auto& name : m_SoundEventNames)
		{
			if (ImGui::Selectable(name.c_str(), name == m_SoundEditEvent))
			{
				m_SoundEditEvent = name;
			}
		}

		ImGui::EndCombo();
	}

	if (m_SoundEventNames.empty())
	{
		ImGui::TextDisabled("The class sound catalog is unavailable, so only the start time can be changed here.");
	}

	Edit_U32("Source start (ms)##SoundEdit", m_SoundEditStartMs, 60000);
	ImGui::BeginDisabled(!m_AnimationTool || !Target_IsCurrent());

	if (ImGui::Button("Apply##SoundEdit"))
	{
		Apply_SoundEdit(row, m_SoundEditStartMs, m_SoundEditEvent);
	}

	ImGui::SameLine();

	if (ImGui::Button("Remove##SoundEdit"))
	{
		Remove_Sound(row);
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Dragging the Sound box moves the same row. Apply and Remove rewrite the Product .animevents owner immediately and the rows below rebuild from the saved file; Server gameplay is unaffected.");
	Render_CueOwnerSection(row);
}

// 현재 도구 창에 “Animation cue owner” 항목을 구성해 표시한다.
void CCharacterActionWorkbench::Render_CueOwnerSection(const ROW& row)
{
	ImGui::SeparatorText("Animation cue owner");
	ImGui::TextWrapped(
		"Edit source cue timing, anchor and transform below; Save writes the same Product .animevents owner. Refresh action cues after saving.");

	// 판단 1. m_Status 갱신은 위젯을 그리는 모든 프레임에 실행할 작업이 아니다. Button에서 입력을 받은 경우에만 반영한다.
	if (ImGui::Button("Refresh saved cues") && Refresh_Cues())
	{
		m_Status = "Reloaded the saved Animation cue rows.";
	}

	Render_CueEditor(row);
}

// row.clip 값을 m_CueEditorClip에 대응시켜 기록한다.
void CCharacterActionWorkbench::Render_CueEditor(const ROW& row)
{
	// 판단 1. m_AnimationTool의 멤버 Render_CharacterActionCueEditor에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_AnimationTool)
	{
		return;
	}

	const bool enter = ImGui::Button("Edit source cues");

	if (enter)
	{
		// Paused sequencers still sample the model each frame. Release their
		// clock before explicitly handing the source clip to its cue editor.
		On_WorkbenchDeactivated();
		m_CueEditorClip = row.clip;
	}

	if (m_CueEditorClip != row.clip || (m_Sequencer && m_Sequencer->Is_Active()))
	{
		ImGui::TextWrapped(
			"Open source cue editing to pause the action and select this source clip. Play or Seek returns to the action timeline.");
		return;
	}

	if (!m_AnimationTool->Render_CharacterActionCueEditor(m_Asset, m_Generation, row.clip, m_CueStatus, enter))
	{
		m_CueEditorClip.clear();
	}
}

// 호출 위치 · CCharacterActionWorkbench::Render_Actions
// skillId 값을 m_SkillId에 기록한다. 입력 classIndex를 Load_Class에 전달한다.
bool CCharacterActionWorkbench::Select_Action(
	const int classIndex, const uint32_t skillId, const optional<uint32_t> stage)
{
	if (m_Sequencer && !m_Sequencer->Ensure_RecoveryCameraSaved(m_Status))
	{
		return false;
	}

	if (!m_ModelMode && m_ClassIndex == classIndex && m_SkillId == skillId && m_Stage == stage && m_CompositionReady &&
		Target_IsCurrent())
	{
		m_CompositionMode = true;
		m_ViewRequest.restoreSequencer = true;
		return true;
	}

	if (m_CompositionReady && m_Sequencer && m_Sequencer->Is_Dirty())
	{
		m_Status = "Save the current composition before selecting another skill or stage.";
		return false;
	}

	// 판단 1. m_ModelMode 갱신에 필요한 m_ModelMode의 조건을 먼저 확인한다. m_ModelMode && Has_Draft()인 경우에는 false를 반환한다.
	if (m_ModelMode && Has_Draft())
	{
		m_Status = "Save the model sequence/bone draft before switching actions";
		return false;
	}

	if ((m_ModelMode || m_ClassIndex != classIndex) && !Load_Class(classIndex))
	{
		return false;
	}

	if (!Restore_PreviewTarget())
	{
		return false;
	}

	const auto* definition = CPlayerSkillCatalog::Find_ById(skillId);

	if (!definition || definition->eCharacterClass != CLASSES[classIndex].id)
	{
		return false;
	}

	m_ModelMode = false;
	On_WorkbenchDeactivated();
	m_SkillId = skillId;
	m_Stage = stage;
	m_SelectedRow.clear();
	m_PreviewDirty = true;
	m_PreviewClock = 0u;

	if (!Selected_Binding())
	{
		m_Status = "The selected skill is missing its Product animation binding.";
		return false;
	}

	if (!Rebuild_Rows())
	{
		return false;
	}

	m_CompositionMode = true;

	return Open_Composition();
}

// 호출 위치 · CCharacterActionWorkbench::Render_CreateSkills
// Has_Draft 검사를 통과한 경우 false를 반환한다. bindings의 내용을 m_Bindings로 이동해 보관한다. soundNames 항목을 정렬해 후속 작업에 넘긴다.
bool CCharacterActionWorkbench::Load_Class(const int classIndex)
{
	// 판단 1. m_Panel의 멤버 Select_TargetAsset에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (classIndex < 0 || classIndex >= static_cast<int>(CLASSES.size()) || !m_Panel)
	{
		return false;
	}

	const auto& entry = CLASSES[classIndex];

	if (Has_Draft())
	{
		m_Status = "Save the existing action and cue drafts before changing or reloading their owner.";
		return false;
	}

	ANIMATION_SKILL_BINDING_DOCUMENT bindings;
	string baseline;

	if (!Read_Source(CAnimationSkillBindingDocument::Resolve_Path(entry.asset), baseline))
	{
		m_Status = string("Cannot read Character skill binding: ") + entry.asset;
		return false;
	}

	if (!CAnimationSkillBindingDocument::Parse_Text(baseline, bindings, m_Status))
	{
		return false;
	}

	const auto* actor = CActorCatalog::Find_Character(entry.id);

	if (!actor || actor->runtimeStatus != "supported")
	{
		m_Status = "The Character runtime catalog entry is unavailable.";
		return false;
	}

	vector<string> sources{actor->bodyModel};
	sources.insert(sources.end(), actor->animationSetModels.begin(), actor->animationSetModels.end());
	vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> metadata;
	vector<string> names;

	// 판단 2. names에 넣을 값은 sources의 각 항목에서 가져온다.
	for (const auto& source : sources)
	{
		vector<Engine::MODEL_ANIMATION_CATALOG_ENTRY> sourceClips;

		if (!Engine::CWModelDecoder::Read_AnimationCatalog(CRuntimeAssetRoot::Resolve(source), sourceClips, m_Status))
		{
			return false;
		}

		// 판단 2-1. names에 넣을 값은 sourceClips의 각 항목에서 가져온다.
		for (const auto& clip : sourceClips)
		{
			names.push_back(clip.name);
			metadata.push_back(clip);
		}
	}

	const auto authoredPath = CBoneAnimationDocument::Path(entry.asset);

	if (std::filesystem::is_regular_file(authoredPath))
	{
		string authoredBytes;
		CBoneAnimationDocument authored;

		if (!Read_Source(authoredPath, authoredBytes) || !authored.Parse(authoredBytes, m_Status) ||
			authored.asset != entry.asset)
		{
			return false;
		}

		for (const auto& clip : authored.clips)
		{
			if (std::find(names.begin(), names.end(), clip.name) != names.end())
			{
				m_Status = "Authored clip collides with a native clip";
				return false;
			}

			names.push_back(clip.name);
			Engine::MODEL_ANIMATION_CATALOG_ENTRY value{};
			value.name = clip.name;
			value.durationTicks = clip.durationMs * .03f;
			metadata.push_back(std::move(value));
		}
	}

	if (!CAnimationSkillBindingDocument::Validate(
			bindings,
			entry.asset,
			entry.id,
			CPlayerSkillCatalog::Get_Skills(),
			names,
			m_Status))
	{
		return false;
	}

	for (const auto& binding : bindings.Bindings)
	{
		for (const auto& stage : binding.Stages)
		{
			for (const auto& clip : stage.Clips)
			{
				const auto source = std::find_if(
					metadata.begin(),
					metadata.end(),
					[&](const auto& value)
					{
						return value.name == clip.strClipName;
					});

				// 판단 3. metadata의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
				if (source == metadata.end())
				{
					m_Status = "Missing model clip: " + clip.strClipName;
					return false;
				}

				const ACTION_PRESENTATION_CLIP_TIMING timing{
					source->durationTicks / Engine::CAnimation::COOKED_TICK_RATE,
					clip.iPlayMs,
					clip.fPlayRate,
					false,
					clip.iSourceStartMs * .001f};
				float sourceDuration = 0.f, wallDuration = 0.f;

				if (!CActionPresentationTimeline::Resolve_ClipDuration(timing, sourceDuration, wallDuration))
				{
					m_Status = "Invalid model source window: " + clip.strClipName;
					return false;
				}
			}
		}
	}

	ANIMATION_EFFECT_CUE_DOCUMENT cues;

	if (!CAnimationEffectCueDocument::Load(entry.asset, names, cues, m_Status))
	{
		return false;
	}

	CCharacterActionCombatDocument combat;

	if (!combat.Reload(entry.asset, m_Status))
	{
		return false;
	}

	// The sound class snapshot is display data; a missing class row keeps the
	// action usable and the Sound tab reports the catalog status instead.
	CSoundCueCatalog::EVENT_VARIANTS soundEvents;
	string soundStatus;

	if (!CSoundCueCatalog::Load_ClassSnapshot(entry.asset, soundEvents, soundStatus))
	{
		soundEvents.clear();
	}

	vector<string> soundNames;

	for (const auto& [eventName, variants] : soundEvents)
	{
		soundNames.push_back(eventName);
	}

	std::sort(soundNames.begin(), soundNames.end());

	// All file/owner/source-window checks precede replacing the shared preview.
	// CharacterPreviewPanel stages geometry/equipment before committing its target.
	if (!m_Panel->Select_TargetAsset(entry.asset))
	{
		m_Status = m_Panel->Get_Status();
		return false;
	}

	for (auto& binding : bindings.Bindings)
	{
		for (auto& stage : binding.Stages)
		{
			for (auto& clip : stage.Clips)
			{
				if (clip.strClipOccurrenceId.empty())
				{
					clip.strClipOccurrenceId = CEffectEditingSession::New_Id("character.clip.");
				}
			}
		}
	}

	On_WorkbenchDeactivated();
	m_Bindings = std::move(bindings);
	m_Cues = std::move(cues);
	m_Combat = std::move(combat);
	m_AnimationResourcesDirty = true;
	m_SoundResources.dirty = true;
	m_CombatRows = m_Combat.Get_Rows();
	m_ClipNames = std::move(names);
	m_Baseline = std::move(baseline);
	m_SoundEvents = std::move(soundEvents);
	m_SoundEventNames = std::move(soundNames);
	m_SoundStatus = std::move(soundStatus);
	m_Asset = entry.asset;
	m_ClassIndex = classIndex;
	m_Generation = CAnimationTargetService::Resolve_TargetGeneration();
	m_ModelMode = false;
	m_CompositionReady = false;
	m_SkillId = 0u;
	m_BindingsDirty = m_CombatDirty = m_CombatPublishPending = false;
	m_PreviewDirty = true;
	m_SelectedRow.clear();
	m_Status = "Loaded Product bindings, cues and independent Collider / Logic / Result rows.";

	return true;
}

// bytes를 JSON 값 root으로 해석한다. 결과의 "skills" 필드를 확인한다.
bool CCharacterActionWorkbench::Load_SkillTimings()
{
	// The same balance document the combat owner re-reads at Save. It stays
	// Server truth: this Workbench only mirrors action, hit and combo windows.
	string bytes, status;
	DATA_JSON_VALUE root;

	if (!Read_Source(CProjectDataRoot::Resolve("Balance/PlayerSkills.json"), bytes) ||
		!CDataJson::Parse(bytes, root, status))
	{
		m_Status = "Cannot read PlayerSkills.json for Server timing: " + status;
		return false;
	}

	const auto* skills = root.Find("skills");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 skills의 JSON 형식을 먼저 확인한다.
	if (!skills || !skills->Is_Array())
	{
		m_Status = "PlayerSkills.json has no skills array; Server timing rows are unavailable.";
		return false;
	}

	unordered_map<uint32_t, vector<STAGE_TIMING>> timings;

	// 판단 2. stages에 넣을 값은 skills->Get_Array()의 각 항목에서 가져온다.
	for (const auto& skill : skills->Get_Array())
	{
		uint32_t skillId = 0u;
		STAGE_TIMING base;

		if (!Read_U32Field(skill, "skillId", skillId) ||
			!Read_U32Field(skill, "actionDurationMs", base.actionDurationMs) ||
			!Read_U32Field(skill, "hitTimeMs", base.hitTimeMs))
		{
			continue; // The catalog loader already reports malformed rows.
		}

		const auto* kind = skill.Find("skillKind");
		base.combo = kind && kind->Is_String() && kind->Get_String() == "COMBO";
		vector<STAGE_TIMING> stages;

		// 판단 2-1. combo의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
		if (const auto* combo = skill.Find("comboStages"); combo && combo->Is_Array())
		{
			// 판단 2-1-1. stages에 넣을 값은 combo->Get_Array()의 각 항목에서 가져온다.
			for (const auto& stage : combo->Get_Array())
			{
				STAGE_TIMING timing = base;

				if (!Read_U32Field(stage, "actionDurationMs", timing.actionDurationMs) ||
					!Read_U32Field(stage, "hitTimeMs", timing.hitTimeMs) ||
					!Read_U32Field(stage, "comboAdvanceMs", timing.comboAdvanceMs) ||
					!Read_U32Field(stage, "inputOpenMs", timing.inputOpenMs) ||
					!Read_U32Field(stage, "inputCloseMs", timing.inputCloseMs))
				{
					stages.clear();
					break;
				}

				stages.push_back(timing);
			}
		}

		if (stages.empty())
		{
			stages.push_back(base);
		}

		timings[skillId] = std::move(stages);
	}

	m_SkillTimings = std::move(timings);

	return true;
}

// Has_Draft 검사를 통과한 경우 false를 반환한다. m_ClassIndex를 Load_Class에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CCharacterActionWorkbench::Reload_Selected()
{
	if (Has_Draft())
	{
		m_Status = "Reload preserved the unsaved draft. Save its owner first.";
		return false;
	}

	// 판단 1. Load_SkillTimings 호출에 필요한 m_ClassIndex의 조건을 먼저 확인한다. m_ClassIndex < 0인 경우에는 false를 반환한다.
	if (m_ClassIndex < 0)
	{
		return false;
	}

	const auto skillId = m_SkillId;
	const auto stage = m_Stage;
	(void)Load_SkillTimings();

	return Load_Class(m_ClassIndex) && Select_Action(m_ClassIndex, skillId, stage);
}

// rows의 내용을 m_Rows로 이동해 보관한다. Stage_Timing에 stageId를 인자로 전달한다.
bool CCharacterActionWorkbench::Rebuild_Rows()
{
	const auto* binding = Selected_Binding();

	// 판단 1. binding의 멤버 Stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!binding)
	{
		return false;
	}

	const auto* skill = CPlayerSkillCatalog::Find_ById(m_SkillId);
	vector<ROW> rows;
	vector<STAGE_SUMMARY> summaries(binding->Stages.size());

	// The clock advances by clip wall time only, exactly like the preview
	// sequencer, so boxes stay aligned with Play/Seek. Server stage locks that
	// outlast the clips are drawn as Stage / Post-delay boxes on that same clock.
	uint32_t clock = 0u, end = 1u, canvas = 1u, lastActionEnd = 0u, lastStage = 0u;
	bool timingMissing = false;

	for (size_t stage = 0u; stage < binding->Stages.size(); ++stage)
	{
		if (m_Stage && *m_Stage != stage)
		{
			continue;
		}

		const auto stageId = static_cast<uint32_t>(stage);
		const uint32_t stageStart = clock;

		// 판단 2. rows에 넣을 값은 binding->Stages[stage].Clips의 각 항목에서 가져온다.
		for (const auto& clip : binding->Stages[stage].Clips)
		{
			uint32_t duration = 0u;

			if (!Clip_Duration(clip, duration))
			{
				m_Status = "Invalid source window or missing clip: " + clip.strClipName;
				return false;
			}

			ROW animation{
				ROW_KIND::ANIMATION,
				clip.strClipOccurrenceId,
				"Animation | " + clip.strClipName,
				clip.strClipName,
				{},
				"skillbindings.json",
				clock,
				duration,
				stageId,
				LANE::ANIMATION};

			animation.editable = true;
			rows.push_back(std::move(animation));

			const uint32_t sourceEnd =
				clip.iSourceStartMs + static_cast<uint32_t>(std::ceil(duration * clip.fPlayRate));
			const auto within = [&](uint32_t time)
			{
				return time >= clip.iSourceStartMs && time < sourceEnd;
			};
			const auto local = [&](uint32_t time)
			{
				return static_cast<uint32_t>((time - clip.iSourceStartMs) / clip.fPlayRate);
			};

			// 판단 2-1. rows에 넣을 값은 m_Cues.Cues의 각 항목에서 가져온다.
			for (const auto& cue : m_Cues.Cues)
			{
				// 판단 2-1-1. 이번 순회가 찾는 이름은 clip다. cue.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (cue.strClipName != clip.strClipName || !within(cue.iStartMs))
				{
					continue;
				}

				const auto length = cue.iEndMs > cue.iStartMs
										? static_cast<uint32_t>((cue.iEndMs - cue.iStartMs) / clip.fPlayRate)
										: 100u;
				ROW row{
					ROW_KIND::EFFECT,
					clip.strClipOccurrenceId + ".effect." + cue.strEffectAssetId + "." + std::to_string(cue.iStartMs),
					"Effect | " + cue.strEffectAssetId,
					clip.strClipName,
					cue.strEffectAssetId,
					"Cue owner: .animevents; anchor: " + cue.strAnchorSlotId,
					clock + local(cue.iStartMs),
					(std::max)(1u, length),
					stageId,
					LANE::EFFECT};

				row.source = cue.iStartMs;
				rows.push_back(std::move(row));
			}

			for (const auto& cue : m_Cues.Sounds)
			{
				// 판단 2-2. 이번 순회가 찾는 이름은 clip다. cue.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (cue.strClipName != clip.strClipName || !within(cue.iStartMs))
				{
					continue;
				}

				ROW row{
					ROW_KIND::SOUND,
					clip.strClipOccurrenceId + ".sound." + cue.strEventName + "." + std::to_string(cue.iStartMs),
					"Sound | " + cue.strEventName,
					clip.strClipName,
					cue.strEventName,
					"Cue owner: .animevents / variants: CharacterSoundCatalog.json",
					clock + local(cue.iStartMs),
					80u,
					stageId,
					LANE::SOUND};

				row.source = cue.iStartMs;
				// Dragging writes the same .animevents SOUND row through CAnimation_Tool.
				row.editable = true;
				rows.push_back(std::move(row));
			}

			for (const auto& cue : m_Cues.Shakes)
			{
				if (cue.strClipName != clip.strClipName || !within(cue.iStartMs))
				{
					continue;
				}

				const auto shakeMs =
					static_cast<uint32_t>((std::max)(0.f, cue.Spec.fDurationSeconds) * 1000.f / clip.fPlayRate);
				ROW row{
					ROW_KIND::SHAKE,
					clip.strClipOccurrenceId + ".shake." + std::to_string(cue.iStartMs),
					"Camera Shake",
					clip.strClipName,
					{},
					"Cue owner: .animevents (SHAKE payload)",
					clock + local(cue.iStartMs),
					(std::max)(80u, shakeMs),
					stageId,
					LANE::CAMERA};

				row.source = cue.iStartMs;
				rows.push_back(std::move(row));
			}

			clock += duration;
		}

		const uint32_t clipWall = clock - stageStart;
		const auto* timing = Stage_Timing(stageId);

		if (!timing)
		{
			timingMissing = true;
		}

		const uint32_t actionMs = timing ? timing->actionDurationMs : 0u;
		const uint32_t stageDuration = (std::max)(1u, (std::max)(clipWall, actionMs));
		summaries[stage] = {stageStart, clipWall, actionMs, timing != nullptr};
		lastActionEnd = stageStart + stageDuration;
		lastStage = stageId;
		{
			char label[160]{};

			if (timing)
			{
				std::snprintf(
					label,
					sizeof(label),
					"Stage %u | clips %u ms | Server %u ms",
					stageId + 1u,
					clipWall,
					actionMs);
			}
			else
			{
				std::snprintf(
					label,
					sizeof(label),
					"Stage %u | clips %u ms | Server timing unavailable",
					stageId + 1u,
					clipWall);
			}

			ROW row{
				ROW_KIND::STAGE,
				"character.stage." + std::to_string(stage),
				label,
				{},
				{},
				"Server stage lock = PlayerSkills.json actionDurationMs (Balance Tool + Publish-GameplayBalance.ps1). Clips are presentation only.",
				stageStart,
				stageDuration,
				stageId,
				LANE::STAGE};

			row.warning = timing && clipWall > actionMs;
			rows.push_back(std::move(row));
		}

		if (timing && actionMs > clipWall)
		{
			ROW row{
				ROW_KIND::GAP,
				"character.gap." + std::to_string(stage),
				"Post-delay | " + std::to_string(actionMs - clipWall) + " ms",
				{},
				{},
				"The character holds its last pose until the Server action lock ends (actionDurationMs - clip wall end).",
				stageStart + clipWall,
				actionMs - clipWall,
				stageId,
				LANE::ANIMATION};

			rows.push_back(std::move(row));
		}

		if (timing)
		{
			const auto timingRow = [&](const char* kind, const uint32_t start, const uint32_t duration, string detail)
			{
				ROW row{
					ROW_KIND::TIMING,
					"character.timing." + std::to_string(stage) + "." + kind,
					string("Timing | ") + kind,
					{},
					{},
					std::move(detail),
					start,
					(std::max)(1u, duration),
					stageId,
					LANE::LOGIC};

				rows.push_back(std::move(row));
			};

			timingRow(
				"ACTION_LOCK",
				stageStart,
				actionMs,
				"PlayerSkills actionDurationMs: the Server refuses other actions during this window.");
			timingRow(
				"HIT",
				stageStart + timing->hitTimeMs,
				HIT_TICK_MS,
				"PlayerSkills hitTimeMs: the Server hit tick for skills without HitShapes rows.");

			if (timing->combo)
			{
				if (timing->inputCloseMs > timing->inputOpenMs)
				{
					timingRow(
						"COMBO_INPUT",
						stageStart + timing->inputOpenMs,
						timing->inputCloseMs - timing->inputOpenMs,
						"PlayerSkills inputOpenMs..inputCloseMs: the next combo press is accepted inside this window.");
				}

				timingRow(
					"COMBO_ADVANCE",
					stageStart + timing->comboAdvanceMs,
					HIT_TICK_MS,
					"PlayerSkills comboAdvanceMs: the earliest Server advance to the next stage; caster hits must end before it.");
			}
		}

		for (const auto& collider : m_CombatRows)
		{
			// 판단 3. 이번 순회가 찾는 스킬 ID는 m_SkillId다. collider.iSkillId가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (collider.iSkillId != m_SkillId || collider.iStageIndex != stage)
			{
				continue;
			}

			const auto start = stageStart + collider.iProjectileStartMs + collider.iTimeMs;
			const auto duration =
				(std::max)(HIT_TICK_MS,
						   collider.iRepeatMs * (collider.iRepeatCount > 0u ? collider.iRepeatCount - 1u : 0u) +
							   HIT_TICK_MS);
			const auto owner = collider.iProjectileIndex == UINT32_MAX
								   ? "Caster"
								   : "Projectile " + std::to_string(collider.iProjectileIndex + 1u);
			const auto detail = owner + (collider.bContact ? " | CONTACT: dynamic overlap" : " | TIMED") + " | " +
								collider.strColliderId + " -> " + collider.strLogicId + " -> " + collider.strResultId;
			ROW colliderRow{
				ROW_KIND::COLLIDER,
				collider.strColliderId,
				"Collider | " + collider.strResultKind,
				{},
				{},
				detail,
				start,
				duration,
				stageId,
				LANE::COLLIDER};

			colliderRow.editable = !collider.bContact;
			rows.push_back(std::move(colliderRow));
			rows.push_back(
				{ROW_KIND::LOGIC,
				 collider.strLogicId,
				 "Logic | AREA_OVERLAP",
				 {},
				 {},
				 detail,
				 start,
				 duration,
				 stageId,
				 LANE::LOGIC});
			rows.push_back(
				{ROW_KIND::RESULT,
				 collider.strResultId,
				 "Result | " + collider.strResultKind,
				 {},
				 {},
				 detail,
				 start,
				 duration,
				 stageId,
				 LANE::LOGIC});
		}
	}

	if (skill && skill->iCooldownMs > 0u && lastActionEnd > 0u)
	{
		ROW row{
			ROW_KIND::TIMING,
			"character.timing.cooldown",
			"Timing | COOLDOWN " + std::to_string(skill->iCooldownMs) + " ms",
			{},
			{},
			"PlayerSkills cooldownMs after the action lock ends. The Server replicates the cooldown end tick to the HUD.",
			lastActionEnd,
			skill->iCooldownMs,
			lastStage,
			LANE::LOGIC};

		rows.push_back(std::move(row));
	}

	for (const auto& row : rows)
	{
		canvas = (std::max)(canvas, row.start + row.duration);

		// The cooldown box widens the canvas but not the seekable preview range.
		if (row.id != "character.timing.cooldown")
		{
			end = (std::max)(end, row.start + row.duration);
		}
	}

	m_Rows = std::move(rows);
	m_StageSummaries = std::move(summaries);
	m_TimelineDisplay.ready = false;
	m_EffectResources.dirty = m_SoundResources.dirty = true;
	m_Duration = end;
	m_CanvasMs = canvas;
	m_RowsDirty = false;

	if (timingMissing)
	{
		m_Status =
			"PlayerSkills.json timing is unavailable for this action; Stage lock, Post-delay and Timing boxes are omitted.";
	}

	return true;
}

// false 값을 m_PreviewDirty에 기록한다. m_Sequencer의 ClockMs 결과를 m_PreviewClock에 기록한다.
bool CCharacterActionWorkbench::Prepare_Preview()
{
	// 판단 1. m_Sequencer의 멤버 Is_Active에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Sequencer || !Target_IsCurrent() || !Selected_Binding())
	{
		m_Status = "Select an action with its admitted preview model before Play.";
		return false;
	}

	m_CueEditorClip.clear();

	if (!m_PreviewDirty)
	{
		return true;
	}

	if (m_Sequencer->Is_Active())
	{
		m_PreviewClock = m_Sequencer->ClockMs();
	}

	if (!m_Sequencer->Stage_CharacterAction(m_Asset, *Selected_Binding(), m_Cues, m_CombatRows, m_Stage))
	{
		m_Status = m_Sequencer->Status();
		return false;
	}

	m_PreviewClock = (std::min)(m_PreviewClock, m_Sequencer->Preview_DurationMs());

	if (m_PreviewClock != 0u && !m_Sequencer->Seek(m_PreviewClock))
	{
		m_Status = m_Sequencer->Status();
		return false;
	}

	m_PreviewDirty = false;

	return true;
}

// true 값을 m_RowsDirty에 기록한다. m_AnimationTool->Restore_CharacterActionPreview에 m_Asset, m_Status를 인자로 전달한다.
bool CCharacterActionWorkbench::Restore_PreviewTarget()
{
	if (Target_IsCurrent())
	{
		return true;
	}

	// 판단 1. m_Panel의 멤버 Set_SessionLock에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_Panel || m_ClassIndex < 0 || m_ClassIndex >= static_cast<int>(CLASSES.size()) ||
		m_Asset != CLASSES[m_ClassIndex].asset)
	{
		m_Status = "Select a Character action before restoring its preview.";
		return false;
	}

	// Reconstitute this draft's exact owner after a level change. Other tools
	// retain their locks; Animation Tool separately validates its own cue owner.
	// CCharacterActionWorkbench::Restore_PreviewTarget의 restore에서 panel, locked를 함께 보관한다.
	struct OWN_LOCK_RESTORE final
	{
		CCharacterPreviewPanel& panel;
		bool locked;
		// 워크벤치 범위가 끝날 때 캐릭터 액션 미리보기 패널의 잠금을 이전 상태로 되돌린다.
		~OWN_LOCK_RESTORE()
		{
			panel.Set_SessionLock(
				CHARACTER_PREVIEW_LOCK_OWNER::CHARACTER_ACTION_WORKBENCH,
				locked,
				"Save the Character action draft before changing its preview model.");
		}
	} restore{*m_Panel, m_BindingsDirty || m_CombatDirty};

	m_Panel->Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER::CHARACTER_ACTION_WORKBENCH, false, {});

	const bool selected = m_AnimationTool ? m_AnimationTool->Restore_CharacterActionPreview(m_Asset, m_Status)
										  : m_Panel->Select_TargetAsset(m_Asset);

	if (!selected)
	{
		if (!m_AnimationTool)
		{
			m_Status = m_Panel->Get_Status();
		}

		return false;
	}

	m_Generation = CAnimationTargetService::Resolve_TargetGeneration();
	m_PreviewDirty = m_RowsDirty = true;

	return Target_IsCurrent();
}

// committed의 내용을 m_Baseline로 이동해 보관한다. CAnimationSkillBindingDocument::Save_AtomicWithBaseline에 m_Bindings, m_Asset, m_ClipNames를 인자로 전달한다.
bool CCharacterActionWorkbench::Save_Bindings()
{
	if (!Target_IsCurrent())
	{
		m_Status = "Restore the selected Character model before saving source windows.";
		return false;
	}

	for (const auto& binding : m_Bindings.Bindings)
	{
		for (const auto& stage : binding.Stages)
		{
			for (const auto& clip : stage.Clips)
			{
				uint32_t duration;

				if (!Clip_Duration(clip, duration))
				{
					m_Status = "Save rejected invalid source window: " + clip.strClipName;
					return false;
				}
			}
		}
	}

	string committed;

	// 판단 1. m_Baseline 갱신은 Save_AtomicWithBaseline 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (!CAnimationSkillBindingDocument::Save_AtomicWithBaseline(
			m_Bindings,
			m_Asset,
			CLASSES[m_ClassIndex].id,
			CPlayerSkillCatalog::Get_Skills(),
			m_ClipNames,
			m_Baseline,
			committed,
			m_Status))
	{
		return false;
	}

	m_Baseline = std::move(committed);
	m_BindingsDirty = false;
	m_CompositionReady = false;
	m_Status += " Preview uses this draft; re-enter the world to reload Product presentation.";

	return true;
}

// false 값을 m_CombatDirty에 기록한다. m_Combat.Save_Atomic에 m_CombatRows, m_Status를 인자로 전달한다.
bool CCharacterActionWorkbench::Save_Combat()
{
	// 판단 1. m_CombatDirty 갱신은 Save_Atomic 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_Combat.Save_Atomic(m_CombatRows, m_Status))
	{
		return false;
	}

	m_CombatDirty = false;
	m_CombatPublishPending = true;
	m_CompositionReady = false;
	m_Status += " Run Tools/GameplayPipeline/Publish-GameplayBalance.ps1 -Mode Publish and restart Server to apply.";

	return true;
}

// row 값이 rows.end()와 같은 경우 false를 반환한다. true 값을 m_PreviewDirty에 기록한다.
bool CCharacterActionWorkbench::Add_Collider()
{
	const auto* binding = Selected_Binding();

	// 판단 1. binding의 멤버 Stages에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!binding || m_ClassIndex < 0)
	{
		m_Status = "Select a Character action before adding a collider.";
		return false;
	}

	if (!m_Stage && binding->Stages.size() > 1u)
	{
		m_Status = "Select one Server stage before adding a collider; the stage count is fixed by PlayerSkills.";
		return false;
	}

	const uint32_t stage = m_Stage.value_or(0u);

	// A selected collider is the shape prototype; otherwise the row defaults apply.
	CHARACTER_ACTION_COMBAT_ROW prototype;
	const auto selected = std::find_if(
		m_CombatRows.begin(),
		m_CombatRows.end(),
		[&](const auto& value)
		{
			return value.strColliderId == m_SelectedRow || value.strLogicId == m_SelectedRow ||
				   value.strResultId == m_SelectedRow;
		});

	if (selected != m_CombatRows.end() && selected->iSkillId == m_SkillId)
	{
		prototype = *selected;
	}

	const uint32_t stageStart = stage < m_StageSummaries.size() ? m_StageSummaries[stage].startMs : 0u;
	const uint32_t clock = Playhead_Ms();
	prototype.iTimeMs = clock > stageStart ? (std::min)(clock - stageStart, Collider_LimitMs(stage)) : 0u;
	string created;

	if (!m_Combat.Insert_CasterHit(m_SkillId, stage, prototype, created, m_Status))
	{
		return false;
	}

	const auto& rows = m_Combat.Get_Rows();
	const auto row = std::find_if(
		rows.begin(),
		rows.end(),
		[&](const auto& value)
		{
			return value.strColliderId == created;
		});

	// 판단 2. rows의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (row == rows.end())
	{
		m_Status = "The combat owner did not return the created collider.";
		return false;
	}

	m_CombatRows.push_back(*row);
	m_SelectedRow = created;
	m_CombatDirty = m_RowsDirty = m_PreviewDirty = true;

	return true;
}

// true 값을 m_PreviewDirty에 기록한다. m_SelectedRow를 비워 등록된 항목을 정리한다.
bool CCharacterActionWorkbench::Remove_Collider(const string& colliderId)
{
	if (!m_Combat.Remove_CasterHit(colliderId, m_Status))
	{
		return false;
	}

	const auto found = std::find_if(
		m_CombatRows.begin(),
		m_CombatRows.end(),
		[&](const auto& value)
		{
			return value.strColliderId == colliderId;
		});

	// 판단 1. found가 m_CombatRows의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (found != m_CombatRows.end())
	{
		if (m_SelectedRow == found->strColliderId || m_SelectedRow == found->strLogicId ||
			m_SelectedRow == found->strResultId)
		{
			m_SelectedRow.clear();
		}

		m_CombatRows.erase(found);
	}

	m_CombatDirty = m_RowsDirty = m_PreviewDirty = true;

	return true;
}

// staged의 내용을 m_Cues로 이동해 보관한다. CAnimationEffectCueDocument::Load에 m_Asset, m_ClipNames, staged를 인자로 전달한다.
bool CCharacterActionWorkbench::Refresh_Cues()
{
	ANIMATION_EFFECT_CUE_DOCUMENT staged;
	string status;

	// 판단 1. m_Cues 갱신에 필요한 staged의 조건을 먼저 확인한다. !CAnimationEffectCueDocument::Load(m_Asset, m_ClipNames,
	// staged, status)인 경우에는 false를 반환한다.
	if (!CAnimationEffectCueDocument::Load(m_Asset, m_ClipNames, staged, status))
	{
		m_Status += " The saved cue document could not be re-read: " + status;
		return false;
	}

	m_Cues = std::move(staged);
	m_RowsDirty = m_PreviewDirty = true;

	return true;
}

// 호출 위치 · CCharacterActionWorkbench::Apply_BoxGesture
// m_SoundEditRow에 보관한 항목을 비운다. 입력 startMs와 m_Asset, row.clip를 m_AnimationTool->Apply_CharacterActionSoundEdit에 전달한다.
bool CCharacterActionWorkbench::Apply_SoundEdit(const ROW& row, const uint32_t startMs, const string& eventName)
{
	// 판단 1. m_AnimationTool의 멤버 Apply_CharacterActionSoundEdit에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_AnimationTool)
	{
		m_Status = "The Animation cue owner is unavailable.";
		return false;
	}

	if (!Target_IsCurrent())
	{
		m_Status = "Restore the selected Character model before editing its Sound cues.";
		return false;
	}

	if (!m_AnimationTool->Apply_CharacterActionSoundEdit(m_Asset, row.clip, row.source, startMs, eventName, m_Status))
	{
		return false;
	}

	Refresh_Cues();

	// The saved row identity carries the event and its source time, so follow it.
	const auto owner = row.id.find(".sound.");

	m_SelectedRow = owner == string::npos
						? string{}
						: row.id.substr(0u, owner) + ".sound." + eventName + "." + std::to_string(startMs);
	m_SoundEditRow.clear();

	return true;
}

// m_SelectedRow에 보관한 항목을 비운다. m_AnimationTool->Remove_CharacterActionSoundEvent에 m_Asset, row.clip, row.source를 인자로 전달한다.
bool CCharacterActionWorkbench::Remove_Sound(const ROW& row)
{
	// 판단 1. m_AnimationTool의 멤버 Remove_CharacterActionSoundEvent에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_AnimationTool)
	{
		m_Status = "The Animation cue owner is unavailable.";
		return false;
	}

	if (!Target_IsCurrent())
	{
		m_Status = "Restore the selected Character model before editing its Sound cues.";
		return false;
	}

	if (!m_AnimationTool->Remove_CharacterActionSoundEvent(m_Asset, row.clip, row.source, row.asset, m_Status))
	{
		return false;
	}

	Refresh_Cues();
	m_SelectedRow.clear();
	m_SoundEditRow.clear();

	return true;
}

// eventName가 비어 있는 경우 false를 반환한다. 입력 eventName와 m_Asset, row.clip를 m_AnimationTool->Add_CharacterActionSoundEvent에 전달한다.
bool CCharacterActionWorkbench::Add_SoundAtPlayhead(const string& eventName)
{
	// 판단 1. 빈 이름로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (eventName.empty())
	{
		m_Status = "Select a catalog sound event first.";
		return false;
	}

	// 판단 2. m_AnimationTool의 멤버 Add_CharacterActionSoundEvent에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_AnimationTool)
	{
		m_Status = "The Animation cue owner is unavailable.";
		return false;
	}

	if (!Target_IsCurrent())
	{
		m_Status = "Restore the selected Character model before adding a Sound cue.";
		return false;
	}

	const uint32_t clock = Playhead_Ms();

	for (const auto& row : m_Rows)
	{
		if (row.kind != ROW_KIND::ANIMATION || clock < row.start || clock >= row.start + row.duration)
		{
			continue;
		}

		const auto* clip = Find_Clip(row.id);

		// 판단 3. clip->fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!clip || !std::isfinite(clip->fPlayRate) || clip->fPlayRate <= 0.f)
		{
			break;
		}

		const auto source =
			clip->iSourceStartMs + static_cast<uint32_t>(std::lround((clock - row.start) * clip->fPlayRate));

		if (!m_AnimationTool->Add_CharacterActionSoundEvent(m_Asset, row.clip, source, eventName, m_Status))
		{
			return false;
		}

		Refresh_Cues();
		return true;
	}

	m_Status = "Move the playhead onto an Animation box before adding a Sound cue.";

	return false;
}

// 호출 위치 · CCharacterActionWorkbench::Apply_BoxGesture
// rate가 유한하지 않은 경우 또는 rate 값이 0.f 이하인 경우 false를 반환한다.
bool CCharacterActionWorkbench::Sound_SourceMs(const ROW& row, const int deltaMs, uint32_t& sourceMs) const
{
	const auto* binding = Selected_Binding();

	// 판단 1. row.stage를 binding->Stages의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (!binding || row.stage >= binding->Stages.size())
	{
		return false;
	}

	float rate = 0.f;

	for (const auto& clip : binding->Stages[row.stage].Clips)
	{
		if (clip.strClipName == row.clip)
		{
			rate = clip.fPlayRate;
			break;
		}
	}

	// 판단 2. rate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(rate) || rate <= 0.f)
	{
		return false;
	}

	const int moved = static_cast<int>(row.source) + static_cast<int>(std::lround(deltaMs * rate));
	sourceMs = static_cast<uint32_t>((std::max)(0, moved));

	return true;
}

// m_Sequencer && !m_PreviewDirty 조건을 만족하는 경우 m_Sequencer->ClockMs()를 반환한다. 그 밖에는 m_PreviewClock를 반환한다.
uint32_t CCharacterActionWorkbench::Playhead_Ms() const
{
	return m_Sequencer && !m_PreviewDirty ? m_Sequencer->ClockMs() : m_PreviewClock;
}

// 바인딩·전투·본 편집기와 현재 모드의 시퀀서 또는 모델 편집기에 저장되지 않은 캐릭터 액션 변경이 있는지 확인한다.
bool CCharacterActionWorkbench::Has_Draft() const
{
	return m_BindingsDirty || m_CombatDirty || (m_BoneEditor && m_BoneEditor->Is_Dirty()) ||
		   (!m_ModelMode && m_CompositionReady && m_Sequencer && m_Sequencer->Is_Dirty()) ||
		   (m_ModelMode && m_ModelEditor && m_ModelEditor->Is_Dirty()) ||
		   (m_AnimationTool && m_AnimationTool->Has_CharacterActionCueChanges(m_Asset));
}

// 활성 미리보기의 에셋 이름과 대상 세대가 현재 애니메이션 대상 서비스의 값과 모두 일치하는지 검사한다.
bool CCharacterActionWorkbench::Target_IsCurrent() const
{
	return m_Panel && m_Panel->Is_PreviewActive() && !m_Asset.empty() &&
		   m_Asset == CAnimationTargetService::Resolve_AssetName() &&
		   m_Generation == CAnimationTargetService::Resolve_TargetGeneration();
}

// tps가 유한하지 않은 경우 또는 tps 값이 0.f 이하인 경우 false를 반환한다. CActionPresentationTimeline::Resolve_ClipDuration에 timing, source, wall를 인자로 전달한다.
bool CCharacterActionWorkbench::Clip_Duration(const ANIMATION_SKILL_CLIP& clip, uint32_t& duration) const
{
	const auto model = CAnimationTargetService::Resolve_Model();

	// 판단 1. model의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!model || !Target_IsCurrent())
	{
		return false;
	}

	uint32_t found = UINT32_MAX;

	for (uint32_t i = 0u; i < model->Get_NumAnimations(); ++i)
	{
		if (const char* name = model->Get_AnimationName(i); name && clip.strClipName == name)
		{
			if (found != UINT32_MAX)
			{
				return false;
			}

			found = i;
		}
	}

	float position = 0.f, ticks = 0.f;

	if (found == UINT32_MAX || !model->Get_AnimationProgress(found, position, ticks))
	{
		return false;
	}

	const float tps = model->Get_AnimationTickPerSecond(found);

	// 판단 2. tps가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(tps) || tps <= 0.f)
	{
		return false;
	}

	const ACTION_PRESENTATION_CLIP_TIMING
		timing{ticks / tps, clip.iPlayMs, clip.fPlayRate, false, clip.iSourceStartMs * .001f};
	float source = 0.f, wall = 0.f;

	// 판단 3. std::ceil도 wall를 사용하므로 먼저 Resolve_ClipDuration의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CActionPresentationTimeline::Resolve_ClipDuration(timing, source, wall))
	{
		return false;
	}

	duration = (std::max)(1u, static_cast<uint32_t>(std::ceil(wall * 1000.f)));

	return true;
}

// m_SkillId로 m_SkillTimings를 검색한다. 찾으면 보관 중인 값을 포인터로 빌려주고 없으면 nullptr다.
// 호출 위치 · CCharacterActionWorkbench::Collider_LimitMs
const CCharacterActionWorkbench::STAGE_TIMING* CCharacterActionWorkbench::Stage_Timing(const uint32_t stage) const
{
	const auto found = m_SkillTimings.find(m_SkillId);

	// 판단 1. stage를 found->second의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (found == m_SkillTimings.end() || stage >= found->second.size())
	{
		return nullptr;
	}

	return &found->second[stage];
}

// 호출 위치 · CCharacterActionWorkbench::Apply_BoxGesture
// timing->combo 조건을 만족하는 경우 (std::min)(timing->actionDurationMs, timing->comboAdvanceMs)를 반환한다. 그 밖에는 timing->actionDurationMs를 반환한다.
uint32_t CCharacterActionWorkbench::Collider_LimitMs(const uint32_t stage) const
{
	// Save_Atomic rejects caster hits past actionDurationMs, and past comboAdvanceMs on COMBO stages.
	const auto* timing = Stage_Timing(stage);

	// 판단 1. timing의 멤버 combo에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!timing)
	{
		return MAX_EDITOR_TIME_MS;
	}

	return timing->combo ? (std::min)(timing->actionDurationMs, timing->comboAdvanceMs) : timing->actionDurationMs;
}

// found 값이 m_SoundEvents.end()와 같은 경우 또는 found->second가 비어 있는 경우 false를 반환한다. CGameInstance::Get().Play_SoundCue에 path.wstring(), 1.f를 전달해 음향 재생을 요청한다.
bool CCharacterActionWorkbench::Preview_Sound(const string& eventName)
{
	Stop_SoundPreview();

	const auto found = m_SoundEvents.find(eventName);

	// 판단 1. found->second에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (found == m_SoundEvents.end() || found->second.empty())
	{
		m_Status = "No wav variant is resolved for " + eventName;
		return false;
	}

	const auto path = CRuntimeAssetRoot::Resolve(found->second.front());

	// 판단 2. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		m_Status = "Cannot resolve sound asset: " + found->second.front();
		return false;
	}

	m_SoundPreviewHandle = CGameInstance::Get().Play_SoundCue(path.wstring(), 1.f);

	if (!m_SoundPreviewHandle)
	{
		m_Status = "Sound preview failed to start: " + found->second.front();
		return false;
	}

	m_Status = "Previewing " + found->second.front();

	return true;
}

// m_SoundPreviewHandle를 0u로 되돌린다.
void CCharacterActionWorkbench::Stop_SoundPreview()
{
	// 판단 1. m_SoundPreviewHandle 갱신에 필요한 m_SoundPreviewHandle의 조건을 먼저 확인한다. !m_SoundPreviewHandle인 경우에는
	// 이 호출을 끝낸다.
	if (!m_SoundPreviewHandle)
	{
		return;
	}

	CGameInstance::Get().Stop_SoundCue(m_SoundPreviewHandle);
	m_SoundPreviewHandle = 0u;
}

// m_Bindings.Bindings에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
ANIMATION_SKILL_BINDING* CCharacterActionWorkbench::Selected_Binding()
{
	const auto found = std::find_if(
		m_Bindings.Bindings.begin(),
		m_Bindings.Bindings.end(),
		[&](const auto& row)
		{
			return row.iSkillId == m_SkillId;
		});

	return found == m_Bindings.Bindings.end() ? nullptr : &*found;
}

// 읽기 전용 접근도 선택 항목을 찾는 동일한 Selected_Binding 구현을 사용한다.
const ANIMATION_SKILL_BINDING* CCharacterActionWorkbench::Selected_Binding() const
{
	return const_cast<CCharacterActionWorkbench*>(this)->Selected_Binding();
}

// 호출 위치 · CCharacterActionWorkbench::Apply_BoxGesture
// binding->Stages를 순회해 조건에 맞는 항목의 &clip를 반환한다. 찾지 못하면 nullptr다.
ANIMATION_SKILL_CLIP* CCharacterActionWorkbench::Find_Clip(const string& id)
{
	if (auto* binding = Selected_Binding())
	{
		// 판단 1. binding->Stages에서 id에 대응하는 항목을 찾기 위해 stage를 하나씩 대조한다.
		for (auto& stage : binding->Stages)
		{
			// 판단 1-1. stage.Clips에서 id에 대응하는 항목을 찾기 위해 clip를 하나씩 대조한다.
			for (auto& clip : stage.Clips)
			{
				if (clip.strClipOccurrenceId == id)
				{
					return &clip;
				}
			}
		}
	}

	return nullptr;
}

// 호출 위치 · CCharacterActionWorkbench::Apply_BoxGesture
// 선택한 애니메이션 바인딩의 단계 목록에서 지정 클립을 찾아 이동 편집을 적용한다.
void CCharacterActionWorkbench::Move_Clip(const string& id, const int direction)
{
	if (auto* binding = Selected_Binding())
	{
		// 판단 1. binding->Stages에서 id에 대응하는 항목을 찾기 위해 stage를 하나씩 대조한다.
		for (auto& stage : binding->Stages)
		{
			for (size_t i = 0u; i < stage.Clips.size(); ++i)
			{
				if (stage.Clips[i].strClipOccurrenceId == id)
				{
					const auto target = static_cast<int>(i) + direction;

					if (target < 0 || target >= static_cast<int>(stage.Clips.size()))
					{
						return;
					}

					std::swap(stage.Clips[i], stage.Clips[target]);
					m_AnimationResourcesDirty = m_BindingsDirty = m_RowsDirty = m_PreviewDirty = true;
					return;
				}
			}
		}
	}
}

// 호출 위치 · CCharacterActionWorkbench::Render_Timeline
// true 값을 m_PreviewDirty에 기록한다. Apply_SoundEdit에 moved, source, moved.asset를 인자로 전달한다.
void CCharacterActionWorkbench::Apply_BoxGesture(
	const string& id, const ROW_KIND kind, const int gesture, const int deltaMs)
{
	if (!deltaMs)
	{
		return;
	}

	if (kind == ROW_KIND::COLLIDER)
	{
		const auto found = std::find_if(
			m_CombatRows.begin(),
			m_CombatRows.end(),
			[&](const auto& row)
			{
				return row.strColliderId == id;
			});

		if (found == m_CombatRows.end() || found->bContact)
		{
			return;
		}

		auto candidate = *found;

		if (gesture == static_cast<int>(CompositionTimeline::BoxGesture::TRIM_END))
		{
			// The right edge stretches the repeat run. An authored interval keeps
			// its spacing and only the count follows; a single hit grows into two.
			const int64_t previous = static_cast<int64_t>(candidate.iRepeatMs) *
									 (candidate.iRepeatCount > 0u ? candidate.iRepeatCount - 1u : 0u);
			const int64_t span = (std::max)(int64_t{0}, previous + deltaMs);

			if (candidate.iRepeatCount <= 1u || candidate.iRepeatMs == 0u)
			{
				if (span < static_cast<int64_t>(HIT_TICK_MS))
				{
					candidate.iRepeatCount = 1u;
				}
				else
				{
					candidate.iRepeatCount = 2u;
					candidate.iRepeatMs = static_cast<uint32_t>((std::min)(span, int64_t{100000}));
				}
			}
			else
			{
				const long long count = std::llround(static_cast<double>(span) / candidate.iRepeatMs) + 1ll;
				candidate.iRepeatCount = static_cast<uint32_t>((std::clamp)(count, 1ll, 64ll));
			}
		}
		else
		{
			candidate.iTimeMs = static_cast<uint32_t>(
				(std::clamp)(static_cast<int>(candidate.iTimeMs) + deltaMs, 0, static_cast<int>(MAX_EDITOR_TIME_MS)));
		}

		// Repeat count 0 is a rejected Save value; treat it as one hit here so the limit check does not underflow.
		const uint64_t finalMs =
			candidate.iTimeMs +
			static_cast<uint64_t>(candidate.iRepeatCount > 0u ? candidate.iRepeatCount - 1u : 0u) * candidate.iRepeatMs;
		const auto limit = Collider_LimitMs(candidate.iStageIndex);

		if (candidate.iProjectileIndex == UINT32_MAX && finalMs > limit)
		{
			m_Status = "Collider edit rejected: its last hit would pass the Server action/stage limit of " +
					   std::to_string(limit) + " ms.";
			return;
		}

		if (candidate == *found)
		{
			return;
		}

		*found = std::move(candidate);
		m_CombatDirty = m_RowsDirty = m_PreviewDirty = true;
		return;
	}

	// 판단 1. ROW_KIND::SOUND 상태에 들어온 경우의 동작은 find_if 호출로 처리한다.
	if (kind == ROW_KIND::SOUND)
	{
		const auto found = std::find_if(
			m_Rows.begin(),
			m_Rows.end(),
			[&](const auto& value)
			{
				return value.id == id;
			});

		if (found == m_Rows.end())
		{
			return;
		}

		// The lanes run on the action clock; the cue owner stores clip source ms.
		const ROW moved = *found;
		uint32_t source = 0u;

		if (!Sound_SourceMs(moved, deltaMs, source))
		{
			m_Status = "The Sound cue's source clip is no longer part of this action.";
			return;
		}

		Apply_SoundEdit(moved, source, moved.asset);
		return;
	}

	auto* clip = Find_Clip(id);

	if (!clip)
	{
		return;
	}

	if (gesture == static_cast<int>(CompositionTimeline::BoxGesture::MOVE))
	{
		Move_Clip(id, deltaMs > 0 ? 1 : -1);
		return;
	}

	auto candidate = *clip;
	uint32_t wall = 0u;

	if (!Clip_Duration(candidate, wall))
	{
		return;
	}

	const int sourceLength = candidate.iPlayMs ? static_cast<int>(candidate.iPlayMs)
											   : static_cast<int>(std::round(wall * candidate.fPlayRate));
	const int deltaSource = static_cast<int>(std::round(deltaMs * candidate.fPlayRate));

	if (gesture == static_cast<int>(CompositionTimeline::BoxGesture::TRIM_START))
	{
		const int start = (std::clamp)(static_cast<int>(candidate.iSourceStartMs) + deltaSource,
									   0,
									   static_cast<int>(candidate.iSourceStartMs) + sourceLength - 1);

		candidate.iPlayMs = candidate.iSourceStartMs + sourceLength - start;
		candidate.iSourceStartMs = start;
	}
	else
	{
		candidate.iPlayMs = static_cast<uint32_t>((std::clamp)(sourceLength + deltaSource, 1, 60000));
	}

	if (!Clip_Duration(candidate, wall))
	{
		m_Status = "Trim rejected because it leaves the actual model source window.";
		return;
	}

	*clip = std::move(candidate);
	m_AnimationResourcesDirty = m_BindingsDirty = m_RowsDirty = m_PreviewDirty = true;
}
NS_END
