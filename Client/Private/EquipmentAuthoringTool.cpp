#include "imgui.h"
#include "Client_StdDefines.h"
#include "EquipmentAuthoringTool.h"
#include "AnimationTargetService.h"
#include "CharacterPreviewPanel.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include <Windows.h>

// 장비 저작 도구의 CLASS_OPTIONS 한 행이다. 직업 열거값을 문서용 직업 ID, 미리보기 에셋과 화면 이름에 대응시킨다.
struct EQUIPMENT_CLASS_OPTION final
{
	CHARACTER_CLASS_ID classId;
	const char_t* pClassId;
	const char_t* pPreviewAssetId;
	const char_t* pLabel;
};

static constexpr array<EQUIPMENT_CLASS_OPTION, 7u> CLASS_OPTIONS = {{
	{CHARACTER_CLASS_ID::LANCE_MASTER, "LANCE_MASTER", "LanceMaster", "Lance Master"},
	{CHARACTER_CLASS_ID::GUNSLINGER, "GUNSLINGER", "GunSlinger", "Gunslinger"},
	{CHARACTER_CLASS_ID::SLAYER, "SLAYER", "Slayer", "Slayer"},
	{CHARACTER_CLASS_ID::ARTIST, "ARTIST", "Artist", "Artist"},
	{CHARACTER_CLASS_ID::DIMENSIONMASTER, "DIMENSIONMASTER", "DimensionMaster", "Dimension Master"},
	{CHARACTER_CLASS_ID::WARLORD, "WARLORD", "Warlord", "Warlord"},
	{CHARACTER_CLASS_ID::GUARDIANKNIGHT, "GUARDIANKNIGHT", "GuardianKnight", "Guardian Knight"},
}};

// 호출 위치 · CEquipmentAuthoringTool::Render_SelectedSetDiagnostics
// mode의 EQUIPMENT_ATTACHMENT_MODE::SKINNED 분기는 "SKINNED"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
static const char_t* Attachment_Mode_Label(const EQUIPMENT_ATTACHMENT_MODE mode)
{
	// 판단 1. mode의 각 값에 대응하는 문자열을 여기서 선택한다. EQUIPMENT_ATTACHMENT_MODE::SKINNED에는 "SKINNED"이 대응한다.
	switch (mode)
	{
	case EQUIPMENT_ATTACHMENT_MODE::SKINNED:
		return "SKINNED";
	case EQUIPMENT_ATTACHMENT_MODE::SOCKETED:
		return "SOCKETED";
	default:
		return "INVALID";
	}
}

// 호출 위치 · CEquipmentAuthoringTool::Render_SelectedSetDiagnostics
// stance의 PLAYER_STANCE_ID::NONE 분기는 "NONE"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
static const char_t* Stance_Label(const PLAYER_STANCE_ID stance)
{
	// 판단 1. stance의 각 값에 대응하는 문자열을 여기서 선택한다. PLAYER_STANCE_ID::NONE에는 "NONE"이 대응한다.
	switch (stance)
	{
	case PLAYER_STANCE_ID::NONE:
		return "NONE";
	case PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR:
		return "LANCE_MASTER_LONG_SPEAR";
	case PLAYER_STANCE_ID::LANCE_MASTER_SHORT_SPEAR:
		return "LANCE_MASTER_SHORT_SPEAR";
	case PLAYER_STANCE_ID::WARLORD_NORMAL:
		return "WARLORD_NORMAL";
	case PLAYER_STANCE_ID::WARLORD_DEFENSE:
		return "WARLORD_DEFENSE";
	case PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN:
		return "GUARDIANKNIGHT_HUMAN";
	case PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON:
		return "GUARDIANKNIGHT_DRAGON";
	default:
		return "INVALID";
	}
}

// 호출 위치 · CEquipmentAuthoringTool::Load_PresetsFromPath
// 입력 JSON 값을 숫자 형식으로 읽는다.
static bool_t Is_ValidFormatVersion(const DATA_JSON_VALUE* pValue)
{
	return nullptr != pValue && pValue->Is_Number() && !pValue->Was_FloatingPointToken() && 1.0 == pValue->Get_Number();
}

// 호출 위치 · CEquipmentAuthoringTool::Save_Presets
// 문자열을 CDataJson::Escape로 처리한 뒤 큰따옴표 한 쌍 안에 기록한다.
static void Write_JsonString(std::ostream& output, const string& value)
{
	output << '"' << CDataJson::Escape(value) << '"';
}

// 호출 위치 · CEquipmentAuthoringTool::Load_PresetsFromPath
// 장비 편집기의 직업 선택 표에서 classId와 맞는 순번을 찾는다. 없으면 표의 크기를 반환한다.
static size_t Find_ClassIndexById(const string& classId)
{
	// 판단 1. 조건을 만족한 시점의 반환값은 index이다. 끝까지 순회한 뒤의 반환값은 CLASS_OPTIONS.size()이다.
	for (size_t index = 0u; index < CLASS_OPTIONS.size(); ++index)
	{
		if (classId == CLASS_OPTIONS[index].pClassId)
		{
			return index;
		}
	}

	return CLASS_OPTIONS.size();
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Resolve_ActivePlayablePreview
// 미리보기 에셋 ID로 직업 선택 표의 순번을 찾고 일치 항목이 없으면 크기를 범위 밖 값으로 반환한다.
static size_t Find_ClassIndexByAssetId(const string& assetId)
{
	// 판단 1. 조건을 만족한 시점의 반환값은 index이다. 끝까지 순회한 뒤의 반환값은 CLASS_OPTIONS.size()이다.
	for (size_t index = 0u; index < CLASS_OPTIONS.size(); ++index)
	{
		if (assetId == CLASS_OPTIONS[index].pPreviewAssetId)
		{
			return index;
		}
	}

	return CLASS_OPTIONS.size();
}

// 호출 위치 · CEquipmentAuthoringTool::Find_SetOccupyingSlot
// visualSet.primarySlot 값이 slot와 같은 경우 true를 반환한다.
static bool_t Set_OccupiesSlot(const EQUIPMENT_VISUAL_SET& visualSet, const EQUIPMENT_SLOT_ID slot)
{
	if (visualSet.primarySlot == slot)
	{
		return true;
	}

	return std::find(visualSet.occupiedSlots.begin(), visualSet.occupiedSlots.end(), slot) !=
		   visualSet.occupiedSlots.end();
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Validate_Loadout
static uint32_t Set_OccupiedMask(const EQUIPMENT_VISUAL_SET& visualSet)
{
	uint32_t mask = 0u;
	const auto appendSlot = [&mask](const EQUIPMENT_SLOT_ID slot)
	{
		// 판단 1. mask에 1u << ETOUI(slot) 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
		if (slot < EQUIPMENT_SLOT_ID::END)
		{
			mask |= 1u << ETOUI(slot);
		}
	};

	appendSlot(visualSet.primarySlot);

	for (const EQUIPMENT_SLOT_ID slot : visualSet.occupiedSlots)
	{
		appendSlot(slot);
	}

	return mask;
}

NS_BEGIN(Client)
// 장비 저작에 사용할 D3D 장치·컨텍스트와 미리보기 상태를 보관한다. 직업별 선택지에 대응하는 장착 조합을 유지한다.
// 생성 위치 · CDeveloperEditorPanels::Ensure_Equipment(DeveloperEditorPanels.cpp)에서 이 형식의 소유 객체를 생성한다.
CEquipmentAuthoringTool::CEquipmentAuthoringTool(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	shared_ptr<CCharacterPreviewPanel> pPreviewPanel)
	: m_pDevice{std::move(pDevice)}, m_pContext{std::move(pContext)}, m_pPreviewPanel{std::move(pPreviewPanel)},
	  m_PresentationService{m_pDevice, m_pContext}
{
	static_assert(CLASS_OPTIONS.size() == CLASS_COUNT, "CLASS_LOADOUTS must hold one loadout per class option");
}

CEquipmentAuthoringTool::~CEquipmentAuthoringTool()
{
	// 판단 1. m_pPreviewPanel의 참조를 얻은 경우에만 멤버 Set_SessionLock에 접근한다.
	if (nullptr != m_pPreviewPanel)
	{
		m_pPreviewPanel->Set_SessionLock(CHARACTER_PREVIEW_LOCK_OWNER::EQUIPMENT_TOOL, false, {});
	}
}

// 호출 위치 · DeveloperEditorPanels.cpp의 CDeveloperEditorPanels::Render_Equipment
// 현재 도구 창에 “Equipment Authoring Tool” 항목을 구성해 표시한다.
void CEquipmentAuthoringTool::Render(const bool_t isInputOwner)
{
	m_bPreviewInputEnabled = isInputOwner;

	if (!m_bLoadAttempted)
	{
		m_bLoadAttempted = true;

		if (Reload_Catalog())
		{
			(void)Reload_Presets();
		}
	}

	ImGui::SetNextWindowSize(ImVec2(1260.f, 760.f), ImGuiCond_FirstUseEver);

	if (!ImGui::Begin("Equipment Authoring Tool###EquipmentAuthoringToolV1"))
	{
		ImGui::End();
		return;
	}

	ImGui::TextDisabled(
		"Preview-only authoring. This tool never writes account, Server inventory, or scene-player state.");

	if (!isInputOwner)
	{
		ImGui::TextDisabled(
			"Read-only: select Equipment Authoring Tool as the explicit preview owner in F1 Developer Tools.");
	}

	ImGui::TextWrapped("%s", m_strStatus.c_str());
	ImGui::Separator();

	ImGui::BeginDisabled(!isInputOwner || !m_bCatalogLoaded);
	Render_ClassSelector();
	ImGui::EndDisabled();

	// 판단 1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable(
			"##EquipmentAuthoringColumns",
			3,
			ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableSetupColumn("Slots", ImGuiTableColumnFlags_WidthFixed, 210.f);
		ImGui::TableSetupColumn("Admitted visual sets", ImGuiTableColumnFlags_WidthStretch, 0.42f);
		ImGui::TableSetupColumn("Set diagnostics", ImGuiTableColumnFlags_WidthStretch, 0.58f);
		ImGui::TableHeadersRow();

		ImGui::TableNextColumn();
		ImGui::BeginDisabled(!isInputOwner || !m_bCatalogLoaded);
		Render_SlotList();
		ImGui::EndDisabled();

		ImGui::TableNextColumn();
		ImGui::BeginDisabled(!isInputOwner || !m_bCatalogLoaded);
		Render_VisualSetList();
		ImGui::EndDisabled();

		ImGui::TableNextColumn();
		Render_SelectedSetDiagnostics();
		ImGui::EndTable();
	}

	ImGui::Separator();
	ImGui::BeginDisabled(!isInputOwner || !m_bCatalogLoaded);
	Render_Actions();
	ImGui::EndDisabled();
	ImGui::End();
}

// 호출 위치 · DeveloperEditorPanels.cpp의 CDeveloperEditorPanels::On_LevelChanged
// m_PresentationService에 On_LevelChanged를 호출해 레벨 전환을 통지한다.
void CEquipmentAuthoringTool::On_LevelChanged()
{
	m_PresentationService.On_LevelChanged();
	m_iObservedPreviewGeneration = 0u;
	m_strStatus =
		m_bDirty
			? "Level changed. The unsaved preview preset remains locked; select Save, Reload, or Reset before changing class."
			: "Level changed. Select a class to stage its equipment preview in the new level.";
}

// 호출 위치 · CEquipmentAuthoringTool::Render
// 현재 도구 창에 “Playable class category” 항목을 구성해 표시한다.
void CEquipmentAuthoringTool::Render_ClassSelector()
{
	// 판단 1. m_pPreviewPanel의 멤버 Refresh_Level에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pPreviewPanel)
	{
		ImGui::TextDisabled("Shared Character Preview Panel is unavailable.");
		return;
	}

	m_pPreviewPanel->Refresh_Level();
	m_pPreviewPanel->Render_Selector(
		m_bDirty,
		"Save, reload, or reset the equipment draft before changing its class target.",
		false);
	Synchronize_ClassFromPreviewTarget();

	ImGui::SeparatorText("Playable class category");
	ImGui::BeginDisabled(m_bDirty);

	for (size_t index = 0u; index < CLASS_OPTIONS.size(); ++index)
	{
		if (0u != index)
		{
			ImGui::SameLine();
		}

		const bool_t selected = index == m_iSelectedClass;

		if (selected)
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.65f, 1.f));
		}

		if (ImGui::Button(CLASS_OPTIONS[index].pLabel))
		{
			(void)Select_Class(index);
		}

		if (selected)
		{
			ImGui::PopStyleColor();
		}
	}

	ImGui::EndDisabled();
	ImGui::TextDisabled(
		"Selected stable class ID: %s%s",
		CLASS_OPTIONS[m_iSelectedClass].pClassId,
		m_bDirty ? " (unsaved preset locks target changes)" : "");
}

// 호출 위치 · CEquipmentAuthoringTool::Render
// Find_SetOccupyingSlot에 loadout, slot를 인자로 전달한다.
void CEquipmentAuthoringTool::Render_SlotList()
{
	const LOADOUT& loadout = m_Loadouts[m_iSelectedClass];

	for (size_t index = 0u; index < SLOT_COUNT; ++index)
	{
		const auto slot = static_cast<EQUIPMENT_SLOT_ID>(index);
		string label = To_String(slot);
		const EQUIPMENT_VISUAL_SET* pOccupyingSet = Find_SetOccupyingSlot(loadout, slot);

		// 판단 1. pOccupyingSet의 참조를 얻은 경우에만 멤버 visualSetId에 접근한다.
		if (nullptr != pOccupyingSet)
		{
			label += "\n  ";
			label += pOccupyingSet->visualSetId;
		}
		else
		{
			label += "\n  <default>";
		}

		if (ImGui::Selectable(
				(label + "##slot" + std::to_string(index)).c_str(),
				index == m_iSelectedSlot,
				ImGuiSelectableFlags_None,
				ImVec2(0.f, 42.f)))
		{
			m_iSelectedSlot = index;
			m_strSelectedVisualSetId.clear();
		}
	}
}

// 호출 위치 · CEquipmentAuthoringTool::Render
// matches가 비어 있는 경우 이 단계에서 반환한다. m_Catalog.Find_ByClassAndPrimarySlot에 classId, slot를 인자로 전달한다.
void CEquipmentAuthoringTool::Render_VisualSetList()
{
	const CHARACTER_CLASS_ID classId = CLASS_OPTIONS[m_iSelectedClass].classId;
	const EQUIPMENT_SLOT_ID slot = static_cast<EQUIPMENT_SLOT_ID>(m_iSelectedSlot);
	const vector<const EQUIPMENT_VISUAL_SET*> matches = m_Catalog.Find_ByClassAndPrimarySlot(classId, slot);

	if (matches.empty())
	{
		ImGui::TextDisabled(
			"No admitted %s set exists for %s.",
			To_String(slot),
			CLASS_OPTIONS[m_iSelectedClass].pClassId);
		return;
	}

	for (const EQUIPMENT_VISUAL_SET* pSet : matches)
	{
		// 판단 1. pSet의 멤버 visualSetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pSet)
		{
			continue;
		}

		const bool_t selected = m_strSelectedVisualSetId == pSet->visualSetId;
		const string label = pSet->visualSetId + "\n  " + pSet->categoryId + " / " + pSet->catalogStatus;

		if (ImGui::Selectable((label + "##visualSet").c_str(), selected, ImGuiSelectableFlags_None, ImVec2(0.f, 42.f)))
		{
			m_strSelectedVisualSetId = pSet->visualSetId;
		}
	}
}

// 호출 위치 · CEquipmentAuthoringTool::Render
// 현재 도구 창에 “Occupied slots:”, “Parts” 항목을 구성해 표시한다.
void CEquipmentAuthoringTool::Render_SelectedSetDiagnostics() const
{
	const EQUIPMENT_VISUAL_SET* pSet = Selected_Set();

	// 판단 1. pSet의 멤버 visualSetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pSet)
	{
		ImGui::TextDisabled("Select one admitted visual set to inspect its parts.");
		return;
	}

	ImGui::TextWrapped("Visual set: %s", pSet->visualSetId.c_str());
	ImGui::Text("Class: %s", CLASS_OPTIONS[m_iSelectedClass].pClassId);
	ImGui::Text("Category: %s", pSet->categoryId.c_str());
	ImGui::Text("Status: %s", pSet->catalogStatus.c_str());
	ImGui::Text("Primary slot: %s", To_String(pSet->primarySlot));
	ImGui::TextUnformatted("Occupied slots:");

	for (const EQUIPMENT_SLOT_ID slot : pSet->occupiedSlots)
	{
		ImGui::SameLine();
		ImGui::Text("%s", To_String(slot));
	}

	ImGui::SeparatorText("Parts");

	for (size_t index = 0u; index < pSet->parts.size(); ++index)
	{
		const EQUIPMENT_PRESENTATION_PART& part = pSet->parts[index];
		ImGui::PushID(static_cast<int32_t>(index));

		if (ImGui::TreeNodeEx(part.partId.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
		{
			ImGui::Text("Role: %s", part.partRole.c_str());
			ImGui::Text("Attachment: %s", Attachment_Mode_Label(part.attachmentMode));
			ImGui::TextWrapped("Model: %s", part.modelAssetId.c_str());
			ImGui::Text("Socket: %s", part.socketBoneId.empty() ? "<none>" : part.socketBoneId.c_str());
			ImGui::Text("Socket yaw: %.3f", part.socketYawDegrees);
			ImGui::Text("Required stance: %s", Stance_Label(part.requiredStance));
			ImGui::Text("Hidden mesh mask: 0x%08X", part.hiddenMeshMask);
			ImGui::TreePop();
		}

		ImGui::PopID();
	}
}

// 호출 위치 · CEquipmentAuthoringTool::Render
// 화면의 “Equip Selected” 항목의 입력 분기에서 Equip_SelectedSet를 호출해 편집 명령을 적용한다.
void CEquipmentAuthoringTool::Render_Actions()
{
	const EQUIPMENT_VISUAL_SET* pSelectedSet = Selected_Set();
	ImGui::BeginDisabled(nullptr == pSelectedSet);

	// 판단 1. ‘Equip Selected’에 선택 입력이 들어온 프레임에만 Equip_SelectedSet을 호출한다.
	if (ImGui::Button("Equip Selected"))
	{
		(void)Equip_SelectedSet();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Unequip Slot"))
	{
		(void)Unequip_SelectedSlot();
	}

	ImGui::SameLine();

	if (ImGui::Button("Unequip All"))
	{
		(void)Unequip_All();
	}

	ImGui::SameLine();

	if (ImGui::Button("Reset Character Default"))
	{
		(void)Reset_CharacterDefault();
	}

	if (ImGui::Button("Reload Catalog"))
	{
		(void)Reload_Catalog();
	}

	ImGui::SameLine();

	if (ImGui::Button("Save Presets"))
	{
		(void)Save_Presets();
	}

	ImGui::SameLine();

	if (ImGui::Button("Reload Presets"))
	{
		(void)Reload_Presets();
	}
}

// 호출 위치 · CEquipmentAuthoringTool::Render_ClassSelector
// m_bDirty 조건이 켜진 경우 false를 반환한다. classIndex 값을 m_iSelectedClass에 기록한다. Apply_CurrentLoadout의 처리 결과를 호출자가 받는 반환값으로 전달한다.
bool_t CEquipmentAuthoringTool::Select_Class(const size_t classIndex)
{
	// 판단 1. classIndex를 CLASS_OPTIONS의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (!m_bPreviewInputEnabled || nullptr == m_pPreviewPanel || classIndex >= CLASS_OPTIONS.size())
	{
		m_strStatus = "Class selection requires Equipment Tool preview ownership.";
		return false;
	}

	if (m_bDirty)
	{
		m_strStatus = "Class selection is locked by unsaved presets. Save, reload, or reset first.";
		return false;
	}

	if (!m_pPreviewPanel->Select_TargetAsset(CLASS_OPTIONS[classIndex].pPreviewAssetId))
	{
		m_strStatus = "Class preview selection failed: " + m_pPreviewPanel->Get_Status();
		return false;
	}

	m_iSelectedClass = classIndex;
	m_strSelectedVisualSetId.clear();
	m_iObservedPreviewGeneration = CAnimationTargetService::Resolve_TargetGeneration();

	return Apply_CurrentLoadout();
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Select_Class
// previewClassIndex 값이 m_iSelectedClass와 다른 경우 false를 반환한다. m_PresentationService.Apply_Preview에 m_Catalog, error를 인자로 전달한다.
bool_t CEquipmentAuthoringTool::Apply_CurrentLoadout()
{
	size_t previewClassIndex = CLASS_OPTIONS.size();
	shared_ptr<CCharacter> character;

	// 판단 1. m_PresentationService.Apply_Preview도 character를 사용하므로 먼저 Resolve_ActivePlayablePreview의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!m_bPreviewInputEnabled || !Resolve_ActivePlayablePreview(previewClassIndex, character))
	{
		m_strStatus = "Select one of the six playable preview classes before applying equipment.";
		return false;
	}

	if (previewClassIndex != m_iSelectedClass)
	{
		m_strStatus = "The selected class category does not match the active playable preview.";
		return false;
	}

	string error;

	if (!m_PresentationService.Apply_Preview(*character, m_Catalog, m_Loadouts[m_iSelectedClass], error))
	{
		m_strStatus = "Equipment preview rejected; previous visual preserved: " + error;
		return false;
	}

	m_strStatus = "Applied preview preset for " + string(CLASS_OPTIONS[m_iSelectedClass].pClassId) + ".";

	return true;
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Unequip_All
// previewClassIndex 값이 m_iSelectedClass와 다른 경우 false를 반환한다. 입력 stagedLoadout와 m_Catalog, error를 m_PresentationService.Apply_Preview에 전달한다.
bool_t CEquipmentAuthoringTool::Commit_CurrentLoadout(const LOADOUT& stagedLoadout, const string& successStatus)
{
	string validationError;

	// 판단 1. m_PresentationService.Apply_Preview도 m_Catalog를 사용하므로 먼저 Validate_Loadout의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Validate_Loadout(m_iSelectedClass, stagedLoadout, m_Catalog, validationError))
	{
		m_strStatus = "Equipment draft rejected: " + validationError;
		return false;
	}

	size_t previewClassIndex = CLASS_OPTIONS.size();
	shared_ptr<CCharacter> character;

	if (!m_bPreviewInputEnabled || !Resolve_ActivePlayablePreview(previewClassIndex, character))
	{
		m_strStatus = "Select one of the six playable preview classes before changing equipment.";
		return false;
	}

	if (previewClassIndex != m_iSelectedClass)
	{
		m_strStatus = "The selected class category does not match the active playable preview.";
		return false;
	}

	string error;

	if (!m_PresentationService.Apply_Preview(*character, m_Catalog, stagedLoadout, error))
	{
		m_strStatus = "Equipment change rejected; previous visual and preset preserved: " + error;
		return false;
	}

	const bool_t changed = stagedLoadout != m_Loadouts[m_iSelectedClass];

	m_Loadouts[m_iSelectedClass] = stagedLoadout;

	if (changed)
	{
		Set_Dirty(true);
	}

	m_strStatus = successStatus;

	return true;
}

// 호출 위치 · CEquipmentAuthoringTool::Render_Actions
// pCandidate가 null인 경우 false를 반환한다. staged를 Commit_CurrentLoadout에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEquipmentAuthoringTool::Equip_SelectedSet()
{
	const EQUIPMENT_VISUAL_SET* pCandidate = Selected_Set();

	// 판단 1. pCandidate의 멤버 primarySlot에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pCandidate)
	{
		m_strStatus = "Select an admitted visual set before equipping it.";
		return false;
	}

	LOADOUT staged = m_Loadouts[m_iSelectedClass];
	const uint32_t candidateMask = Set_OccupiedMask(*pCandidate);

	for (size_t index = 0u; index < SLOT_COUNT; ++index)
	{
		if (staged[index].empty())
		{
			continue;
		}

		const EQUIPMENT_VISUAL_SET* pEquipped = m_Catalog.Find_Set(staged[index]);

		if (nullptr != pEquipped && 0u != (candidateMask & Set_OccupiedMask(*pEquipped)))
		{
			staged[index].clear();
		}
	}

	staged[ETOI(pCandidate->primarySlot)] = pCandidate->visualSetId;

	return Commit_CurrentLoadout(staged, "Equipped preview set " + pCandidate->visualSetId + ".");
}

// 호출 위치 · CEquipmentAuthoringTool::Render_Actions
// pEquipped가 null인 경우 또는 primarySlotIndex 값이 SLOT_COUNT 이상인 경우 false를 반환한다. staged를 Commit_CurrentLoadout에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEquipmentAuthoringTool::Unequip_SelectedSlot()
{
	LOADOUT staged = m_Loadouts[m_iSelectedClass];
	size_t primarySlotIndex = SLOT_COUNT;
	const EQUIPMENT_VISUAL_SET* pEquipped =
		Find_SetOccupyingSlot(staged, static_cast<EQUIPMENT_SLOT_ID>(m_iSelectedSlot), &primarySlotIndex);

	// 판단 1. pEquipped의 멤버 visualSetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pEquipped || primarySlotIndex >= SLOT_COUNT)
	{
		m_strStatus = "The selected slot already uses the character default.";
		return false;
	}

	const string removedSetId = pEquipped->visualSetId;
	staged[primarySlotIndex].clear();

	return Commit_CurrentLoadout(staged, "Unequipped preview set " + removedSetId + ".");
}

// 호출 위치 · CEquipmentAuthoringTool::Render_Actions
// staged를 Commit_CurrentLoadout에 넘긴다.
bool_t CEquipmentAuthoringTool::Unequip_All()
{
	LOADOUT staged{};

	return Commit_CurrentLoadout(staged, "Unequipped every preview slot for the selected class.");
}

// 호출 위치 · CEquipmentAuthoringTool::Render_Actions
// m_strSelectedVisualSetId에 보관한 항목을 비운다.
bool_t CEquipmentAuthoringTool::Reset_CharacterDefault()
{
	size_t previewClassIndex = CLASS_OPTIONS.size();
	shared_ptr<CCharacter> character;

	// 판단 1. m_PresentationService.Reset_Preview도 character를 사용하므로 먼저 Resolve_ActivePlayablePreview의 결과를
	// 확인한다. 이 경우에는 false를 반환한다.
	if (!m_bPreviewInputEnabled || !Resolve_ActivePlayablePreview(previewClassIndex, character))
	{
		m_strStatus = "Select one of the six playable preview classes before resetting its Character.";
		return false;
	}

	if (previewClassIndex != m_iSelectedClass)
	{
		m_strStatus = "The selected class category does not match the active playable preview.";
		return false;
	}

	string error;

	if (!m_PresentationService.Reset_Preview(*character, error))
	{
		m_strStatus = "Character default reset failed; previous visual preserved: " + error;
		return false;
	}

	const LOADOUT emptyLoadout{};
	const bool_t changed = emptyLoadout != m_Loadouts[m_iSelectedClass];

	m_Loadouts[m_iSelectedClass] = emptyLoadout;

	if (changed)
	{
		Set_Dirty(true);
	}

	m_strSelectedVisualSetId.clear();
	m_strStatus = "Restored the selected class Character default.";

	return true;
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Render
// stagedCatalog의 내용을 m_Catalog로 이동해 보관한다. m_PresentationService.Apply_Preview에 stagedCatalog, error를 인자로 전달한다.
bool_t CEquipmentAuthoringTool::Reload_Catalog()
{
	CEquipmentPresentationCatalog stagedCatalog;
	string error;

	if (!stagedCatalog.Load(error))
	{
		m_strStatus = "Equipment catalog reload failed; previous catalog preserved: " + error;
		return false;
	}

	// 판단 1. m_PresentationService.Apply_Preview도 stagedCatalog를 사용하므로 먼저 Validate_Loadouts의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Validate_Loadouts(m_Loadouts, stagedCatalog, error))
	{
		m_strStatus =
			"Equipment catalog reload rejected by current preset references; previous catalog preserved: " + error;
		return false;
	}

	size_t previewClassIndex = CLASS_OPTIONS.size();
	shared_ptr<CCharacter> previewCharacter;
	const bool_t hasActivePlayablePreview = Resolve_ActivePlayablePreview(previewClassIndex, previewCharacter);
	const bool_t shouldRefreshActivePreview = m_bCatalogLoaded && hasActivePlayablePreview;

	if (shouldRefreshActivePreview)
	{
		if (!m_bPreviewInputEnabled)
		{
			m_strStatus =
				"Equipment catalog reload is read-only while another tool owns the active playable preview; catalog and visual were preserved.";
			return false;
		}

		if (!m_PresentationService
				 .Apply_Preview(*previewCharacter, stagedCatalog, m_Loadouts[previewClassIndex], error))
		{
			m_strStatus =
				"Equipment catalog reload failed while staging the active preview; previous catalog, diagnostics, visual, and dirty draft were preserved: " +
				error;
			return false;
		}
	}

	m_Catalog = std::move(stagedCatalog);
	m_bCatalogLoaded = true;

	if (shouldRefreshActivePreview)
	{
		m_iSelectedClass = previewClassIndex;
	}

	m_strSelectedVisualSetId.clear();
	m_strStatus =
		shouldRefreshActivePreview
			? "Equipment presentation catalog and active preview were committed from one staged catalog generation."
			: "Equipment presentation catalog committed; no active equipment preview required a visual refresh.";

	return true;
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Render
// m_bCatalogLoaded 조건이 꺼진 경우 false를 반환한다. staged의 내용을 m_Loadouts로 이동해 보관한다. m_PresentationService.Apply_Preview에 m_Catalog, error를 인자로 전달한다.
bool_t CEquipmentAuthoringTool::Reload_Presets()
{
	if (!m_bCatalogLoaded)
	{
		m_strStatus = "Load the equipment presentation catalog before presets.";
		return false;
	}

	CLASS_LOADOUTS staged{};
	string error;

	// 판단 1. Resolve_ActivePlayablePreview 호출에 필요한 staged의 조건을 먼저 확인한다.
	// !Load_PresetsFromPath(Preset_Path(), staged, error)인 경우에는 false를 반환한다.
	if (!Load_PresetsFromPath(Preset_Path(), staged, error))
	{
		m_strStatus = "Equipment preset reload failed; current draft preserved: " + error;
		return false;
	}

	size_t previewClassIndex = CLASS_OPTIONS.size();
	shared_ptr<CCharacter> previewCharacter;
	const bool_t hasActivePlayablePreview = Resolve_ActivePlayablePreview(previewClassIndex, previewCharacter);

	if (hasActivePlayablePreview)
	{
		if (!m_bPreviewInputEnabled)
		{
			m_strStatus =
				"Equipment preset reload is read-only while another tool owns the active playable preview; draft, visual, and dirty state were preserved.";
			return false;
		}

		if (!m_PresentationService.Apply_Preview(*previewCharacter, m_Catalog, staged[previewClassIndex], error))
		{
			m_strStatus =
				"Equipment preset reload failed while staging the active preview; previous UI loadout, visual, and dirty state were preserved: " +
				error;
			return false;
		}
	}

	m_Loadouts = std::move(staged);
	m_bPresetsLoaded = true;

	if (hasActivePlayablePreview)
	{
		m_iSelectedClass = previewClassIndex;
	}

	Set_Dirty(false);
	m_strSelectedVisualSetId.clear();
	m_strStatus =
		hasActivePlayablePreview
			? "Preview-only equipment presets and active preview were committed together."
			: "Preview-only equipment presets committed; they will apply when a playable class preview is selected.";

	return true;
}

// 호출 위치 · CEquipmentAuthoringTool::Render_Actions
// 변경 내용을 temporary 임시 파일에 쓴 뒤 destination 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool_t CEquipmentAuthoringTool::Save_Presets()
{
	if (!m_bCatalogLoaded)
	{
		m_strStatus = "Load the equipment presentation catalog before saving presets.";
		return false;
	}

	string error;

	if (!Validate_Loadouts(m_Loadouts, m_Catalog, error))
	{
		m_strStatus = "Equipment preset save rejected: " + error;
		return false;
	}

	const std::filesystem::path destination = Preset_Path();
	error_code directoryError;
	std::filesystem::create_directories(destination.parent_path(), directoryError);

	if (directoryError)
	{
		m_strStatus = "Equipment preset save failed: could not create Data/Actors.";
		return false;
	}

	const std::filesystem::path temporary = Make_UniqueTemporaryPath(destination);

	// 판단 1. temporary에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (temporary.empty())
	{
		m_strStatus = "Equipment preset save failed: no unique temporary path was available.";
		return false;
	}

	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		m_strStatus = "Equipment preset save failed: could not create the temporary document.";
		return false;
	}

	output << "{\n"
		   << "  \"schema\": \"lostark.equipment-loadout-presets\",\n"
		   << "  \"formatVersion\": 1,\n"
		   << "  \"authoringOnly\": true,\n"
		   << "  \"slots\": [";

	for (size_t slotIndex = 0u; slotIndex < SLOT_COUNT; ++slotIndex)
	{
		if (0u != slotIndex)
		{
			output << ", ";
		}

		Write_JsonString(output, To_String(static_cast<EQUIPMENT_SLOT_ID>(slotIndex)));
	}

	output << "],\n  \"classPresets\": [\n";

	for (size_t classIndex = 0u; classIndex < CLASS_OPTIONS.size(); ++classIndex)
	{
		output << "    {\n      \"classId\": ";
		Write_JsonString(output, CLASS_OPTIONS[classIndex].pClassId);
		output << ",\n      \"slotSelections\": {\n";

		for (size_t slotIndex = 0u; slotIndex < SLOT_COUNT; ++slotIndex)
		{
			output << "        ";
			Write_JsonString(output, To_String(static_cast<EQUIPMENT_SLOT_ID>(slotIndex)));
			output << ": ";

			const string& visualSetId = m_Loadouts[classIndex][slotIndex];

			if (visualSetId.empty())
			{
				output << "null";
			}
			else
			{
				Write_JsonString(output, visualSetId);
			}

			output << (slotIndex + 1u == SLOT_COUNT ? "\n" : ",\n");
		}

		output << "      }\n    }";
		output << (classIndex + 1u == CLASS_OPTIONS.size() ? "\n" : ",\n");
	}

	output << "  ]\n}\n";
	output.flush();

	const bool_t writeSucceeded = output.good();
	output.close();

	if (!writeSucceeded)
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		m_strStatus = "Equipment preset save failed while flushing the temporary document.";
		return false;
	}

	CLASS_LOADOUTS reparsed{};

	// 판단 2. MoveFileExW도 temporary를 사용하므로 먼저 Load_PresetsFromPath의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Load_PresetsFromPath(temporary, reparsed, error) || reparsed != m_Loadouts)
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		m_strStatus = "Equipment preset save rejected by post-write validation: " +
					  (error.empty() ? "round-trip mismatch" : error);
		return false;
	}

	if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		m_strStatus = "Equipment preset atomic promotion failed.";
		return false;
	}

	m_bPresetsLoaded = true;
	Set_Dirty(false);
	m_strStatus = "Preview-only equipment presets saved atomically to Data/Actors.";

	return true;
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Save_Presets
// path에서 schema, formatVersion, authoringOnly 등의 값을 staged에 준비한다. 검증에 성공했을 때 완성한 값을 outLoadouts로 옮긴다.
bool_t CEquipmentAuthoringTool::Load_PresetsFromPath(
	const std::filesystem::path& path, CLASS_LOADOUTS& outLoadouts, string& outError) const
{
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		outError = "preset JSON is missing: " + path.string();
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	DATA_JSON_VALUE root;

	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!CDataJson::Parse(text, root, outError) || !root.Is_Object())
	{
		outError = "preset JSON parse failed: " + outError;
		return false;
	}

	const DATA_JSON_VALUE* pSchema = root.Find("schema");
	const DATA_JSON_VALUE* pVersion = root.Find("formatVersion");
	const DATA_JSON_VALUE* pAuthoringOnly = root.Find("authoringOnly");
	const DATA_JSON_VALUE* pSlots = root.Find("slots");
	const DATA_JSON_VALUE* pClassPresets = root.Find("classPresets");

	if (nullptr == pSchema || !pSchema->Is_String() || "lostark.equipment-loadout-presets" != pSchema->Get_String() ||
		!Is_ValidFormatVersion(pVersion) || nullptr == pAuthoringOnly || !pAuthoringOnly->Is_Boolean() ||
		!pAuthoringOnly->Get_Boolean() || nullptr == pSlots || !pSlots->Is_Array() ||
		SLOT_COUNT != pSlots->Get_Array().size() || nullptr == pClassPresets || !pClassPresets->Is_Array() ||
		CLASS_OPTIONS.size() != pClassPresets->Get_Array().size())
	{
		outError = "preset JSON contract mismatch";
		return false;
	}

	for (size_t slotIndex = 0u; slotIndex < SLOT_COUNT; ++slotIndex)
	{
		const DATA_JSON_VALUE& slotValue = pSlots->Get_Array()[slotIndex];

		if (!slotValue.Is_String() || slotValue.Get_String() != To_String(static_cast<EQUIPMENT_SLOT_ID>(slotIndex)))
		{
			outError = "preset slots must contain the six stable slot IDs in canonical order";
			return false;
		}
	}

	CLASS_LOADOUTS staged{};
	unordered_set<string> seenClasses;

	// 판단 2. pClassPresets->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& presetValue : pClassPresets->Get_Array())
	{
		// 판단 2-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!presetValue.Is_Object())
		{
			outError = "class preset entry is not an object";
			return false;
		}

		const DATA_JSON_VALUE* pClassId = presetValue.Find("classId");
		const DATA_JSON_VALUE* pSelections = presetValue.Find("slotSelections");

		// 판단 2-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pClassId의 JSON 형식을 먼저 확인한다.
		if (nullptr == pClassId || !pClassId->Is_String() || nullptr == pSelections || !pSelections->Is_Object() ||
			SLOT_COUNT != pSelections->Get_Object().size() || !seenClasses.insert(pClassId->Get_String()).second)
		{
			outError = "class preset identity or slotSelections contract is invalid";
			return false;
		}

		const size_t classIndex = Find_ClassIndexById(pClassId->Get_String());

		// 판단 2-3. classIndex가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
		if (classIndex >= CLASS_OPTIONS.size())
		{
			outError = "unknown equipment preset class ID: " + pClassId->Get_String();
			return false;
		}

		for (size_t slotIndex = 0u; slotIndex < SLOT_COUNT; ++slotIndex)
		{
			const char_t* pSlotId = To_String(static_cast<EQUIPMENT_SLOT_ID>(slotIndex));
			const DATA_JSON_VALUE* pSelection = pSelections->Find(pSlotId);

			if (nullptr == pSelection || (!pSelection->Is_Null() && !pSelection->Is_String()))
			{
				outError = "slot selection must be a visualSetId string or null: " + string(pSlotId);
				return false;
			}

			if (pSelection->Is_String())
			{
				staged[classIndex][slotIndex] = pSelection->Get_String();
			}
		}
	}

	if (!Validate_Loadouts(staged, m_Catalog, outError))
	{
		return false;
	}

	outLoadouts = std::move(staged);
	outError.clear();

	return true;
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Save_Presets
// 입력 catalog와 classIndex, outError를 Validate_Loadout에 전달한다.
bool_t CEquipmentAuthoringTool::Validate_Loadouts(
	const CLASS_LOADOUTS& loadouts, const CEquipmentPresentationCatalog& catalog, string& outError) const
{
	for (size_t classIndex = 0u; classIndex < CLASS_OPTIONS.size(); ++classIndex)
	{
		// 판단 1. CEquipmentAuthoringTool::Reload_Catalog에서 이 반환값을 받으면 m_strStatus 값을 갱신한다.
		if (!Validate_Loadout(classIndex, loadouts[classIndex], catalog, outError))
		{
			return false;
		}
	}

	outError.clear();

	return true;
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Validate_Loadouts
// classIndex 값이 CLASS_OPTIONS.size() 이상인 경우 false를 반환한다. occupiedMask에 setMask 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
bool_t CEquipmentAuthoringTool::Validate_Loadout(
	const size_t classIndex,
	const LOADOUT& loadout,
	const CEquipmentPresentationCatalog& catalog,
	string& outError) const
{
	// 판단 1. classIndex를 CLASS_OPTIONS의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (classIndex >= CLASS_OPTIONS.size())
	{
		outError = "loadout class index is out of range";
		return false;
	}

	uint32_t occupiedMask = 0u;
	unordered_set<string> selectedSetIds;

	for (size_t slotIndex = 0u; slotIndex < SLOT_COUNT; ++slotIndex)
	{
		const string& visualSetId = loadout[slotIndex];

		// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (visualSetId.empty())
		{
			continue;
		}

		const EQUIPMENT_VISUAL_SET* pSet = catalog.Find_Set(visualSetId);

		// 판단 3. selectedSetIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (nullptr == pSet || pSet->classId != CLASS_OPTIONS[classIndex].classId ||
			ETOI(pSet->primarySlot) != slotIndex || !selectedSetIds.insert(visualSetId).second)
		{
			outError = "preset references an unknown, duplicate, wrong-class, or wrong-slot visual set: " + visualSetId;
			return false;
		}

		const uint32_t setMask = Set_OccupiedMask(*pSet);

		if (0u == setMask || 0u != (occupiedMask & setMask))
		{
			outError = "preset contains overlapping occupied slots at visual set: " + visualSetId;
			return false;
		}

		occupiedMask |= setMask;
	}

	outError.clear();

	return true;
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Save_Presets
// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
std::filesystem::path CEquipmentAuthoringTool::Preset_Path() const
{
	return CProjectDataRoot::Resolve(std::filesystem::path(L"Actors") / L"EquipmentLoadoutPresets.json");
}

// 호출 위치 · CEquipmentAuthoringTool::Save_Presets
// destination에 “.tmp.” 표기를 결합해 파일 경로를 구성한다.
std::filesystem::path CEquipmentAuthoringTool::Make_UniqueTemporaryPath(const std::filesystem::path& destination) const
{
	const uint64_t tick = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
	const uint64_t processId = static_cast<uint64_t>(GetCurrentProcessId());

	for (uint32_t attempt = 0u; attempt < 64u; ++attempt)
	{
		std::filesystem::path candidate = destination;
		candidate +=
			L".tmp." + std::to_wstring(processId) + L"." + std::to_wstring(tick) + L"." + std::to_wstring(attempt);
		error_code existsError;

		if (!std::filesystem::exists(candidate, existsError) && !existsError)
		{
			return candidate;
		}
	}

	return {};
}

// 호출 위치 · CEquipmentAuthoringTool::Render_ClassSelector
// generation 값이 m_iObservedPreviewGeneration와 같은 경우 이 단계에서 반환한다. m_strSelectedVisualSetId에 보관한 항목을 비운다.
void CEquipmentAuthoringTool::Synchronize_ClassFromPreviewTarget()
{
	const uint64_t generation = CAnimationTargetService::Resolve_TargetGeneration();

	if (generation == m_iObservedPreviewGeneration)
	{
		return;
	}

	m_iObservedPreviewGeneration = generation;

	const size_t classIndex = Find_ClassIndexByAssetId(CAnimationTargetService::Resolve_AssetName());

	// 판단 1. m_iSelectedClass 갱신에 필요한 classIndex의 조건을 먼저 확인한다. classIndex >= CLASS_OPTIONS.size()인 경우에는 이
	// 호출을 끝낸다.
	if (classIndex >= CLASS_OPTIONS.size())
	{
		return;
	}

	m_iSelectedClass = classIndex;
	m_strSelectedVisualSetId.clear();

	if (!m_bDirty && m_bPreviewInputEnabled)
	{
		(void)Apply_CurrentLoadout();
	}
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Reload_Catalog
// classIndex 값이 CLASS_OPTIONS.size() 이상인 경우 false를 반환한다. classIndex 값을 인자 outClassIndex에 기록한다. CLASS_OPTIONS의 size 결과를 outClassIndex에 기록한다.
bool_t CEquipmentAuthoringTool::Resolve_ActivePlayablePreview(
	size_t& outClassIndex, shared_ptr<CCharacter>& outCharacter) const
{
	outClassIndex = CLASS_OPTIONS.size();
	outCharacter.reset();

	if (nullptr == m_pPreviewPanel || !m_pPreviewPanel->Is_PreviewActive())
	{
		return false;
	}

	const size_t classIndex = Find_ClassIndexByAssetId(CAnimationTargetService::Resolve_AssetName());

	// 판단 1. Resolve_Character 호출에 필요한 classIndex의 조건을 먼저 확인한다. classIndex >= CLASS_OPTIONS.size()인 경우에는
	// false를 반환한다.
	if (classIndex >= CLASS_OPTIONS.size())
	{
		return false;
	}

	const shared_ptr<CCharacter> character = CAnimationTargetService::Resolve_Character();

	if (nullptr == character)
	{
		return false;
	}

	outClassIndex = classIndex;
	outCharacter = character;

	return true;
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Save_Presets
// isDirty 값을 m_bDirty에 기록한다. 입력 isDirty와 CHARACTER_PREVIEW_LOCK_OWNER::EQUIPMENT_TOOL를 m_pPreviewPanel->Set_SessionLock에 전달한다.
void CEquipmentAuthoringTool::Set_Dirty(const bool_t isDirty)
{
	m_bDirty = isDirty;

	// 판단 1. m_pPreviewPanel의 참조를 얻은 경우에만 멤버 Set_SessionLock에 접근한다.
	if (nullptr != m_pPreviewPanel)
	{
		m_pPreviewPanel->Set_SessionLock(
			CHARACTER_PREVIEW_LOCK_OWNER::EQUIPMENT_TOOL,
			isDirty,
			isDirty ? "Equipment preview presets contain unsaved slot selections." : string{});
	}
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Render_Actions
// m_strSelectedVisualSetId가 비어 있는 경우 nullptr를 반환한다. m_Catalog.Find_Set에 m_strSelectedVisualSetId를 인자로 전달한다.
const Client::EQUIPMENT_VISUAL_SET* CEquipmentAuthoringTool::Selected_Set() const
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 nullptr를 돌려준다.
	if (m_strSelectedVisualSetId.empty())
	{
		return nullptr;
	}

	const EQUIPMENT_VISUAL_SET* pSet = m_Catalog.Find_Set(m_strSelectedVisualSetId);

	if (nullptr == pSet || pSet->classId != CLASS_OPTIONS[m_iSelectedClass].classId ||
		ETOI(pSet->primarySlot) != m_iSelectedSlot)
	{
		return nullptr;
	}

	return pSet;
}

// 대표 호출 위치 · CEquipmentAuthoringTool::Render_SlotList
// 입력 slot를 Set_OccupiesSlot에 전달한다.
const Client::EQUIPMENT_VISUAL_SET* CEquipmentAuthoringTool::Find_SetOccupyingSlot(
	const LOADOUT& loadout, const EQUIPMENT_SLOT_ID slot, size_t* pPrimarySlotIndex) const
{
	// 판단 1. 조건을 만족한 시점의 반환값은 pSet이다. 끝까지 순회한 뒤의 반환값은 nullptr이다.
	for (size_t index = 0u; index < SLOT_COUNT; ++index)
	{
		if (loadout[index].empty())
		{
			continue;
		}

		const EQUIPMENT_VISUAL_SET* pSet = m_Catalog.Find_Set(loadout[index]);

		if (nullptr != pSet && Set_OccupiesSlot(*pSet, slot))
		{
			if (nullptr != pPrimarySlotIndex)
			{
				*pPrimarySlotIndex = index;
			}

			return pSet;
		}
	}

	return nullptr;
}

NS_END
