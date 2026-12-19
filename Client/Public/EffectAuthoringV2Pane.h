#pragma once

#include "Client_StdDefines.h"
#include "EffectEditingSession.h"
#include "EffectResourceCatalog.h"
#include "EffectV2_Catalog.h"
#include "EffectCompositionWorldResource.h"

NS_BEGIN(Client)

class CEffect_Tool_V2;

// CPU document panels owned by the independent Effect Tool V2.
// The pane owns CPU drafts; the shared resource editor owns slot thumbnails.
class CEffectAuthoringV2Pane final
{
public:
	explicit CEffectAuthoringV2Pane(CEffect_Tool_V2& editor);

public:
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Open_Resource (반환값을 opened에 저장)
	bool Open(const EFFECT_RESOURCE_KEY& key);
	bool Append(const EFFECT_RESOURCE_KEY& key);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
	void Render_ToolContents();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
	void Render_DetailContents();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
	void Render_ResourceContents();
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Configure_AuthoringWorkspace 내부 람다
	bool Snapshot(
		EFFECT_RESOURCE_KEY& outKey, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>& outSnapshot, string& error) const;
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_AuthoringWorkspace
	bool Consume_Saved(EFFECT_RESOURCE_KEY& outKey, string& outName);
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_AuthoringWorkspace
	bool Consume_Play(EFFECT_RESOURCE_KEY& outKey, string& outChildId);
	// 대표 호출 위치 · CEffectAuthoringV2Pane::Owns_Resource
	EFFECT_RESOURCE_KEY Current_Key() const;
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Configure_AuthoringWorkspace 내부 람다
	// 리소스 키가 현재 V2 패널 또는 패널이 소유한 항목에 해당하는지 확인해 명령 전달 대상을 구분한다.
	bool Owns_Resource(const EFFECT_RESOURCE_KEY& key) const
	{
		return Current_Key() == key ||
			   (key.eOwnerKind == EFFECT_RESOURCE_OWNER_KIND::V2_LEAF && m_Edit.Leaves().contains(key.strStableId));
	}
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_AuthoringWorkspace
	uint32_t DurationMs() const;
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_AuthoringWorkspace
	// m_Edit.Edit_Generation에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint64_t Edit_Generation() const
	{
		return m_Edit.Edit_Generation();
	}
	// m_Edit.Dirty에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Dirty() const
	{
		return m_Edit.Dirty();
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool_V2::Open_Resource(Effect_Tool_V2.cpp)
	const string& Status() const
	{
		return m_Status;
	}

private:
	void Refresh_WorldObjects();
	void Render_WorldObjects();
	bool Extend_GroupToChild(
		const EFFECT_V2_DOCUMENT& document,
		const EFFECT_V2_GROUP_CHILD& child,
		uint32_t& outDuration,
		string& error) const;

	CEffect_Tool_V2& m_Editor;
	CEffectEditingSession m_Edit;
	vector<EFFECT_COMPOSITION_WORLD_RESOURCE> m_WorldObjects;
	uint32_t m_WorldRevision = 0u;
	bool m_WorldLoaded = false, m_HasSaved = false, m_HasPlay = false;
	EFFECT_RESOURCE_KEY m_PlayKey;
	string m_PlayChildId;
	EFFECT_RESOURCE_KEY m_SavedKey;
	string m_SavedName, m_Status, m_WorldStatus;
	int m_AddType = 2;
	char m_ElementName[257] = {};

public:
	// 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace (name에 command.strDisplayName 전달)
	bool Create(
		const string& name,
		EFFECT_V2_TYPE type,
		EFFECT_RESOURCE_OWNER_KIND owner = EFFECT_RESOURCE_OWNER_KIND::V2_LEAF);
};
NS_END
