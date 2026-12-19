#pragma once

#include "Client_StdDefines.h"
#include "MaharakaAITuningSource.h"

NS_BEGIN(Client)

class IPlayerCommandSink;
class CClientReplication;

class CMaharakaAITool final
{
public:
	explicit CMaharakaAITool(shared_ptr<IPlayerCommandSink> sink);

public:
	void Set_Active(bool active);
	void Open(const std::filesystem::path& localSource);
	void Update();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MaharakaAI
	void Render();
	// 현재 Level의 복제 상태만 이번 Render 동안 빌려 읽으며 별도 경기나 AI 설정을 만들지 않는다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ColosseumAI
	void Render_ColosseumGuide(const CClientReplication* replication, bool& open);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MaharakaAI
	// 현재 m_open 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Open() const
	{
		return m_open;
	}
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MaharakaAI
	bool Consume_InteractionRequest();

private:
	bool Is_Dirty() const;
	bool Is_Stale() const;
	void Submit(LostArk::Shared::MAHARAKA_AI_OPERATION operation);
	void Rebase_Draft();
	void Load_LocalSource();
	void Save_LocalSource();

	std::filesystem::path m_localSource;
	CMaharakaAITuningSource m_source;
	string m_sourceStatus;
	shared_ptr<IPlayerCommandSink> m_sink;
	LostArk::Shared::MAHARAKA_AI_TUNING m_server{}, m_base{}, m_draft{};
	LostArk::Shared::MAHARAKA_AI_OPERATION m_operation = LostArk::Shared::MAHARAKA_AI_OPERATION::GET;
	bool m_open = false, m_active = false, m_interaction = false;
	bool m_hasServer = false, m_hasDraft = false;
	bool m_hasServerBase = false;
	uint32_t m_sequence = 0u, m_pending = 0u;
	std::chrono::steady_clock::time_point m_submittedAt{};
	string m_status = "Enter Maharaka to read the Server's active AI settings.";

};
NS_END
