#pragma once

#include "Client_StdDefines.h"
#include "Loading_CharacterSkillBinding.h"
#include "CompositionWorkbenchSession.h"
#include "DataJson.h"

NS_BEGIN(Client)

class CCharacterPreviewPanel;
class CEffectAuthoringSequencer;
// The interaction/vehicle catalogs retain Product ownership; this adapter only
// projects their exact clips into the existing model/Effect sequencer.
class CCharacterModelWorkbench final
{
public:
	CCharacterModelWorkbench(shared_ptr<CCharacterPreviewPanel> panel, shared_ptr<CEffectAuthoringSequencer> sequencer);

public:
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Actions
	bool Render_Actions(bool locked);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Actions
	bool Render_MonsterActions(bool locked);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_WorkbenchPane
	void Render(COMPOSITION_WORKBENCH_PANE pane);
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Select
	bool Is_Dirty() const;

private:
	// CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Refresh에서 asset·category 필드에 값을 기록한다.
	// CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Select_Monster에서 asset·monsterAttack 값을 읽는다.
	struct ACTION final
	{
		string id, category, label, asset, mode;
		uint32_t vehicleId = 0u, skillId = 0u, modeSlot = 0u;
		bool locomotion = false, sourceAction = false, lifetime = false;
		string monsterArchetype, monsterClip;
		float monsterRate = 1.f;
		bool monsterAttack = false;
	};
	// 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render_Actions
	bool Refresh();
	// 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render_Actions
	bool Select(const ACTION& action);
	// 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render_MonsterActions
	bool Refresh_Monsters();
	// 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render_MonsterActions
	bool Select_Monster(const ACTION& action);
	// 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Save_Composition
	bool Save_Product();
	// 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render_FlightLogic
	bool Save_FlightLogic();
	// 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render
	void Render_FlightLogic();
	// 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render
	bool Save_Composition();
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Select (반환값을 source에 저장)
	const DATA_JSON_VALUE* Find_Action(const DATA_JSON_VALUE& root, const ACTION& action) const;
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Save_Product
	bool Replace_Action(DATA_JSON_VALUE& root, const ACTION& action, DATA_JSON_VALUE replacement) const;
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Select
	std::filesystem::path Owner_Path(const ACTION& action) const;
	shared_ptr<CCharacterPreviewPanel> m_Panel;
	shared_ptr<CEffectAuthoringSequencer> m_Sequencer;
	vector<ACTION> m_Actions, m_MonsterActions;
	ACTION m_Selected;
	DATA_JSON_VALUE m_BaselineAction;
	string m_Status;
	bool m_Loaded = false, m_MonstersLoaded = false;
	string m_MonsterStatus;
	array<float, 3> m_FlightWindow{};
	float m_FlightClipSeconds = 0.f;
	bool m_HasFlightWindow = false, m_FlightDirty = false;

};
NS_END
