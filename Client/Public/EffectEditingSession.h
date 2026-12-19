#pragma once

#include "Client_StdDefines.h"
#include "EffectV2_Document.h"

NS_BEGIN(Client)

// A CPU document draft. Selecting, tuning and saving never require a GPU
// preview, an animation target, or admission of another boss's effect graph.
class CEffectEditingSession final
{
public:
	// EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::DurationMs에서 document 값을 읽는다.
	struct LEAF final
	{
		EFFECT_V2_DOCUMENT document;
		string baseline;
		bool existed = false;
	};
	bool Promote_ToGroup(string& status);
	// 대표 호출 위치 · EffectEditingSession.cpp의 CEffectEditingSession::Revert
	// m_NativeLeaf 조건을 만족하는 경우 EFFECT_V2_RESOURCE_KIND::LEAF : EFFECT_V2_RESOURCE_KIND:를 반환한다. 그 밖에는 GROUP를 반환한다.
	EFFECT_V2_RESOURCE_KIND Resource_Kind() const
	{
		return m_NativeLeaf ? EFFECT_V2_RESOURCE_KIND::LEAF : EFFECT_V2_RESOURCE_KIND::GROUP;
	}
	// 직접 호출 · CEffectEditingSession::Revert(EffectEditingSession.cpp)
	// m_NativeLeaf이면 m_NativeLeafId 값을 선택하고 그 밖에는 m_Group.strGroupId 값을 돌려준다.
	const string& Resource_Id() const
	{
		return m_NativeLeaf ? m_NativeLeafId : m_Group.strGroupId;
	}
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Resources (kind에 row.eKind 전달)
	bool Load(EFFECT_V2_RESOURCE_KIND kind, const string& id, string& status);
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Resources (id에 row.strResourceId 전달)
	bool Append(const string& id, string& status);
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Toolbar
	void Add_Element(EFFECT_V2_TYPE type, const string& name);
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Detail
	void Remove_Selected();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Toolbar
	bool Save(string& status);
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Toolbar
	bool Revert(string& status);
	void Reset();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Edited
	// true 값을 m_Dirty에 기록한다.
	void Touch();
	// 호출 위치 · EffectAuthoringV2Pane.h의 CEffectAuthoringV2Pane::Edit_Generation
	// m_EditGeneration에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	uint64_t Edit_Generation() const
	{
		return m_EditGeneration;
	}
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Toolbar
	// 현재 m_Dirty 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Dirty() const
	{
		return m_Dirty;
	}
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Play
	// m_Group.strGroupId에 원소가 없으면 true다.
	bool Empty() const
	{
		return m_Group.strGroupId.empty();
	}
	// 소유 객체의 m_Group에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	EFFECT_V2_GROUP& Group();
	// 소유 객체의 m_Group에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const EFFECT_V2_GROUP& Group() const
	{
		return m_Group;
	}
	// 소유 객체의 m_Leaves에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringV2Pane::DurationMs(EffectAuthoringV2Pane.cpp)
	const map<string, LEAF>& Leaves() const
	{
		return m_Leaves;
	}
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Detail
	EFFECT_V2_DOCUMENT* Selected_Document();
	// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Detail
	EFFECT_V2_GROUP_CHILD* Selected_Child();
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Timeline (childId에 child.strChildId 전달)
	// childId 값을 m_SelectedChild에 보관한다.
	void Select(const string& childId);
	// 소유 객체의 m_SelectedChild에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectAuthoringV2Pane::Render_ToolContents(EffectAuthoringV2Pane.cpp)
	const string& Selection() const
	{
		return m_SelectedChild;
	}
	// 대표 호출 위치 · BoneAnimationWorkbench.cpp의 CBoneAnimationWorkbench::Render
	static string New_Id(const char* prefix);

private:
	EFFECT_V2_GROUP m_Group;
	map<string, LEAF> m_Leaves;
	string m_SelectedChild, m_GroupBaseline;
	uint64_t m_EditGeneration = 0u;
	bool m_GroupExisted = false, m_Dirty = false, m_NativeLeaf = false;
	string m_NativeLeafId;

public:
	// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Toolbar
	void Create(const string& name, EFFECT_V2_TYPE type, EFFECT_V2_RESOURCE_KIND kind = EFFECT_V2_RESOURCE_KIND::GROUP);
};
NS_END
