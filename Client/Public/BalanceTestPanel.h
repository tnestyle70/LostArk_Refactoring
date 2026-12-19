#pragma once

#include "Client_StdDefines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

class CNetworkPlayerCommandSink;
// Common numeric authoring is independent of the Valtan pattern draft.
class CBalanceTestPanel final
{
public:
	CBalanceTestPanel();
	~CBalanceTestPanel();

public:
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Update_EmbeddedPanel
	bool Needs_FrameUpdate() const;
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Update_EmbeddedPanel
	void Update();
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Render
	void Render(bool& open);
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	static void Render_KillBossControl();
	static void Render_CooldownControl();

private:
	// CBalanceTestPanel::ROW가 fields의 원소로 보관한다. 한 원소에는 name, original 값이 함께 들어간다.
	struct FIELD
	{
		string name;
		double original = 0, value = 0;
		bool integral = true;
	};
	// CBalanceTestPanel::DOCUMENT가 rows의 원소로 보관한다. 한 원소에는 id, isAltV 값이 함께 들어간다.
	struct ROW
	{
		string id, label, damageProfileId;
		bool isAltV = false;
		vector<FIELD> fields;
	};
	// Install_Snapshot이 서버 밸런스 스냅샷을 편집 패널에 설치할 때 도메인별 레이블과 편집 행을 한 문서로 묶는다.
	struct DOCUMENT
	{
		LostArk::Shared::BALANCE_DOMAIN domain{};
		string label;
		vector<ROW> rows;
	};
	bool Reload();
	bool Is_Dirty() const;
	void Save_AndApply();
	void Install_Snapshot(
		const LostArk::Shared::GameplayDataRevision& revision,
		const vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>& entries);
	vector<DOCUMENT> m_documents;
	unique_ptr<CNetworkPlayerCommandSink> m_sink;
	LostArk::Shared::GameplayDataRevision m_revision{}, m_observedRevision{}, m_appliedRevision{};
	uint32_t m_sequence = 0u, m_pending = 0u;
	uint64_t m_submittedAt = 0u;
	size_t m_document = 0, m_row = 0;
	bool m_confirmReload = false;
	char m_filter[192]{};
	int m_skillFilter = 0;
	string m_status;

};
NS_END
