#pragma once

#include "Client_StdDefines.h"
#include "Loading_CharacterBoneAnimation.h"

NS_BEGIN(Client)

class CBoneAnimationWorkbench final
{
public:
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool Select(const string& asset, const shared_ptr<Engine::CModel>& model);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	void Render();
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	void Update(float deltaSeconds);
	// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Select
	void Stop();
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Update
	// 현재 m_Override 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Active() const
	{
		return m_Override;
	}
	// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Select
	// m_Dirty, m_PoseDirty가 참인 조건이 하나라도 맞으면 true다.
	bool Is_Dirty() const
	{
		return m_Dirty || m_PoseDirty;
	}
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	// false 값을 m_Installed에 기록한다.
	bool Consume_Installed();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::End_WorkbenchFrame
	// false 값을 m_PreviewRequested에 기록한다.
	bool Consume_PreviewRequest();
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Status() const
	{
		return m_Status;
	}

private:
	// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Commit
	BONE_ANIMATION_CLIP* Selected();
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render_Keys
	void Select_Bone(const string& name);
	// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Select
	void Read_Key();
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Commit
	void Remember();
	// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render
	bool Commit(CBoneAnimationDocument candidate);
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render
	void Restore_History(bool redo);
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render
	void Render_Source();
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render
	void Render_Keys();
	// 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render
	void Render_Viewport();
	// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Commit
	void Apply_Pose(bool requestOwnership = true);
	CBoneAnimationDocument m_Document;
	weak_ptr<Engine::CModel> m_Model;
	string m_Selected, m_Bone, m_Source, m_Status;
	char m_NewName[128] = "authored.flight";
	char m_BoneSearch[128]{};
	float m_Clock = 0.f;
	int m_SourceIn = 0, m_SourceOut = 1000, m_HoldDuration = 2000;
	float m_SourceRate = 1.f;
	float3_t m_KeyPosition{}, m_KeyDegrees{}, m_KeyScale{1.f, 1.f, 1.f};
	vector<CBoneAnimationDocument> m_Undo, m_Redo;
	bool m_PoseDirty = false, m_ShowSkeleton = false, m_PreviewRequested = false;
	bool m_Dirty = false, m_Playing = false, m_Override = false, m_Loop = true, m_Installed = false;
};
NS_END
