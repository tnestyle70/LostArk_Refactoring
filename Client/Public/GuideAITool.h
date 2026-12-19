#pragma once

#include "Client_StdDefines.h"
#include "GuideAIDocument.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CGuideAITool final
{
public:
	// 호출 위치 · DeveloperEditorPanels.cpp의 CDeveloperEditorPanels::Open_Guide
	void Open();
	// 호출 위치 · DeveloperEditorPanels.cpp의 CDeveloperEditorPanels::Update_AI
	void Update();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	void Render();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	// m_Open, m_CombatOpen, m_ColliderOpen가 참인 조건이 하나라도 맞으면 true다.
	bool Is_Open() const
	{
		return m_Open || m_CombatOpen || m_ColliderOpen;
	}
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	// false 값을 m_InteractionRequested에 기록한다.
	bool Consume_InteractionRequest();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	// state 입력으로 계산한 값을 m_Runtime에 저장해 다음 처리에서 사용한다.
	void Set_RuntimeState(const LostArk::Shared::S2C_GUIDE_STATE* state);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	// area의 내용을 m_ActiveArea로 이동해 보관한다.
	void Set_ActiveArea(string area);
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Complete_PlacementPick
	bool Is_PlacementPickArmed() const;
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	bool Consume_PlacementPickRequest();
	// 소유 객체의 m_PickArea에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Update_WorldLevelPlacementPickInput(WorldLevelAuthoring.cpp)
	const string& Get_PlacementPickAreaId() const
	{
		return m_PickArea;
	}
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	void Cancel_PlacementPick(string reason);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldLevelPlacementPickInput
	void Complete_PlacementPick(const float3_t& position);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldLevelPlacementPickInput
	// 안내 AI 도구의 작업 결과 문구를 문서에 이동해 패널이 같은 상태 문자열을 표시하도록 한다.
	void Set_Status(string status);

private:
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	void Render_Prompts();
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	void Render_Triggers(bool collidersOnly = false);
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	void Render_ColliderDetail();
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render_ColliderDetail
	void Render_BoxEditor(DATA_JSON_VALUE& event);
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	void Render_DebugBoxes();
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	void Render_Combos();
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	void Render_Combat();
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render
	void Import_BernStart();
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Update
	void Refresh_References();
	// 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render_DebugBoxes
	void Render_BoxPreview(const DATA_JSON_VALUE& row, bool selected, bool enabled, bool detection);
	// 대표 호출 위치 · GuideAITool.cpp의 CGuideAITool::Render_Combos
	string New_Id(const char* prefix);
	CGuideAIDocument m_Document;
	bool m_Open = false, m_CombatOpen = false, m_InteractionRequested = false, m_Rewrite = false;
	bool m_ReferencesReady = false, m_ShowBox = true, m_ShowAllBoxes = true;
	bool m_ShowDetection = true, m_ShowAllLabels = false;
	bool m_ColliderOpen = false;
	string m_ActiveArea;
	bool m_PickRequested = false;
	string m_PickArea, m_PickCategory, m_PickTriggerId, m_PickBoxId, m_PickEvent;
	string m_Category = "bern", m_PromptId, m_TriggerId, m_ComboId, m_CommandId;
	DATA_JSON_VALUE m_PromptEdit;
	DATA_JSON_VALUE m_NpcWorld;
	vector<pair<string, string>> m_NpcChoices, m_PatternChoices, m_SkillChoices;
	uint64_t m_NextId = 0;
	optional<LostArk::Shared::S2C_GUIDE_STATE> m_Runtime;
};
NS_END
