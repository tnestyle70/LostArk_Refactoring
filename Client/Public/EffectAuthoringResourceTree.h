#pragma once

#include "Client_StdDefines.h"

// 저장된 이펙트의 소유 분류·폴더·리소스 참조와 목록 편집·조회·저장 계약을 정의한다.

#include "EffectResourceCatalog.h"
#include "Network/PacketType.h"

NS_BEGIN(Client)

// Shared owner menu for All Effects and Composition resource selection.
enum class EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND : uint8_t
{
	PLAYER_CLASS,
	VALTAN_BOSS,
	KOUKU_BOSS,
	WORLD
};

// Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_ShowCategory에서 참조하는 자료형이다.
struct EFFECT_TOOL_ALL_EFFECTS_OWNER_OPTION final
{
	EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND eKind = EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS;
	CHARACTER_CLASS_ID eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	string_view strLabel;
};

inline constexpr array<EFFECT_TOOL_ALL_EFFECTS_OWNER_OPTION, 10u> EFFECT_TOOL_ALL_EFFECTS_OWNER_OPTIONS = {
	{{EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS,
	  LostArk::Shared::CHARACTER_CLASS_ID::LANCE_MASTER,
	  "Lance Master"},
	 {EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS, LostArk::Shared::CHARACTER_CLASS_ID::GUNSLINGER, "Gunslinger"},
	 {EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS, LostArk::Shared::CHARACTER_CLASS_ID::SLAYER, "Slayer"},
	 {EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS, LostArk::Shared::CHARACTER_CLASS_ID::ARTIST, "Artist"},
	 {EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS,
	  LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER,
	  "Dimension Master"},
	 {EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS, LostArk::Shared::CHARACTER_CLASS_ID::WARLORD, "Warlord"},
	 {EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::PLAYER_CLASS,
	  LostArk::Shared::CHARACTER_CLASS_ID::GUARDIANKNIGHT,
	  "Guardian Knight"},
	 {EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::VALTAN_BOSS, LostArk::Shared::CHARACTER_CLASS_ID::END, "Valtan"},
	 {EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::KOUKU_BOSS, LostArk::Shared::CHARACTER_CLASS_ID::END, "KoukuSaydon"},
	 {EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::WORLD, LostArk::Shared::CHARACTER_CLASS_ID::END, "World"}}};

/* One display projection for the Kouku V1 catalog in All Effects and Composition.
   Classification changes neither source identity nor its admission/preview owner. */
// EffectAuthoringResourceTree.cpp의 Describe_KoukuSavedEffect에서 지역 선언에 쓰고, Matches_KoukuSavedEffect에서 매개변수로 받는다.
struct EFFECT_TOOL_KOUKU_EFFECT_VIEW final
{
	int gateOrder = 4;
	string assetId, text, originalName, fullPath;
};

EFFECT_TOOL_KOUKU_EFFECT_VIEW Describe_KoukuSavedEffect(
	const string& assetId, const string& displayName, vector<string> categoryPath);

bool Matches_KoukuSavedEffect(const EFFECT_TOOL_KOUKU_EFFECT_VIEW& view, const string& search);

// 호출 위치 · EffectAuthoringResourceTree.cpp의 Build_KoukuSavedEffectTree
vector<size_t> Order_KoukuSavedEffects(const vector<EFFECT_TOOL_KOUKU_EFFECT_VIEW>& views);

// EffectAuthoringResourceTree.cpp의 Build_KoukuSavedEffectTree에서 지역 선언에 쓰고, Render_KoukuSavedEffectTree에서 매개변수로 받는다.
struct EFFECT_TOOL_KOUKU_EFFECT_TREE final
{
	vector<EFFECT_TOOL_KOUKU_EFFECT_VIEW> views;
	vector<size_t> order;
	unordered_map<string, size_t> assetIndices;
};

EFFECT_TOOL_KOUKU_EFFECT_TREE Build_KoukuSavedEffectTree(vector<EFFECT_TOOL_KOUKU_EFFECT_VIEW> views);

// 열려 있는 관문만 하위 항목을 그린 뒤 End에서 ImGui 스택을 닫는다.
bool Begin_KoukuSavedEffectGate(int gate, size_t count, bool expand);
void End_KoukuSavedEffectGate();
void Render_KoukuSavedEffectTree(
	const EFFECT_TOOL_KOUKU_EFFECT_TREE& tree,
	const function<void(size_t)>& renderLeaf,
	bool expandAll = false,
	string_view revealAssetId = {},
	const function<bool(size_t)>& isVisible = {});

/* Saved-resource organization only. Effect documents keep their native owner,
   stable ID, source location, codec and runtime. Render never opens a model. */
class CEffectAuthoringResourceTree final
{
public:
	enum class COMMAND_KIND
	{
		OPEN,
		PREVIEW,
		APPEND,
		CREATE_EFFECT,
		CREATE_V1_COPY
	};

	// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace에서 지역 선언에 쓰고, EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Take_Command에서 매개변수로 받는다.
	struct COMMAND final
	{
		COMMAND_KIND eCommand = COMMAND_KIND::OPEN;
		EFFECT_RESOURCE_OWNER_KIND eKind = EFFECT_RESOURCE_OWNER_KIND::END;
		string strAssetId;
		string strDisplayName;
		string strParentId;
		string strSourceAssetId;
		uint32_t iDurationMs = 0u;
		bool bScreenPost = false;
	};

public:
	explicit CEffectAuthoringResourceTree(EFFECT_RESOURCE_OWNER_KIND owner = EFFECT_RESOURCE_OWNER_KIND::END);

	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
	void Render();
	// 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_AuthoringResourceTree
	// 공용 Effect 카테고리는 V1·V2를 함께 검색한다. 독립 창으로 돌아가면 원래 V1 범위를 복구한다.
	void Set_IncludeV2InComposition(bool enabled);
	void Set_V1CopySource(const string& strAssetId, const string& strDisplayName);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Render_AuthoringWorkspace
	bool Take_Command(COMMAND& OutCommand);
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Render
	bool Reload(string& strOutStatus);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocumentAs
	bool Attach_Saved(
		EFFECT_RESOURCE_OWNER_KIND eKind,
		const string& strAssetId,
		const string& strDisplayName,
		const string& strParentId,
		string& strOutStatus,
		const string& strParentDisplayName = {});
	// 제작 분류는 ResourceTree의 parent만 소유하며 Pattern 실행 연결을 만들지 않는다.
	// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateManualEffect
	static string Valtan_CreationParent(const string& strPatternId);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Try_GetValtanCreationPattern (strParentId에 Parent->second 전달)
	static bool Try_ParseValtanCreationParent(const string& strParentId, string& strOutPatternId);
	// 새 쿠크세이튼 제작 문서는 1~3관문과 공통(4) 분류만 저장한다. 실행 패턴은 연결하지 않는다.
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateManualEffect
	static string Kouku_CreationParent(int32_t iGate);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Attach_AuthoringSaved (strParentId에 Parent->second 전달)
	static bool Try_ParseKoukuCreationParent(const string& strParentId, int32_t& iOutGate);
	// 소유 객체의 m_strSelectedParentId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool::Try_SaveDocumentAs(Effect_Tool_DocumentIo.cpp)
	const string& Selected_ParentId() const
	{
		return m_strSelectedParentId;
	}
	// 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Render
	string Selected_ParentName() const;
	// 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Render
	EFFECT_RESOURCE_OWNER_KIND Selected_Kind() const;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Update_AuthoringWorkspace
	// 이펙트 저작 자원 트리에 마지막 작업의 결과 문구를 이동해 저장한다.
	void Set_Status(string strStatus)
	{
		m_strStatus = std::move(strStatus);
	}
	// EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Attach_Saved에서 지역 선언에 쓰는 형식이다.
	struct RESOURCE final
	{
		EFFECT_RESOURCE_OWNER_KIND eKind = EFFECT_RESOURCE_OWNER_KIND::END;
		string strAssetId, strDisplayName, strStatus;
		vector<string> CategoryPath;
		string strParentId;
		uint32_t iDurationMs = 0u;
		bool bScreenPost = false;
	};
	// Shared metadata inventory for the saved-resource tree and Composition browser.
	static bool Read_V1Organization(vector<RESOURCE>& OutRows, string& strOutError);
	static bool Read_V1Inventory(vector<RESOURCE>& OutRows, string& strOutError);

private:
	// EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Parse에서 지역 선언에 쓰고, CEffectAuthoringResourceTree::Root_For에서 매개변수로 받는다.
	struct NODE final
	{
		string strId, strParentId, strDisplayName;
		bool bCategory = false;
	};
	// EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Parse에서 지역 선언에 쓰고, CEffectAuthoringResourceTree::Attach_Saved에서 매개변수로 받는다.
	struct REFERENCE final
	{
		EFFECT_RESOURCE_OWNER_KIND eKind = EFFECT_RESOURCE_OWNER_KIND::END;
		string strAssetId, strDisplayName, strParentId;
	};
	// EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Parse에서 지역 선언에 쓰고, CEffectAuthoringResourceTree::Root_For에서 매개변수로 받는다.
	struct DOCUMENT final
	{
		vector<NODE> Nodes;
		vector<REFERENCE> References;
	};

	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Reload
	// Staged의 값을 출력 참조 OutDocument로 옮긴다.
	static bool Parse(const string& strBytes, DOCUMENT& OutDocument, string& strOutError);
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Parse
	static bool Validate(const DOCUMENT& Document, string& strOutError);
	// 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Save_Staged (반환값을 Bytes에 저장)
	static string Serialize(const DOCUMENT& Document);
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Validate (strNodeId에 Node.strId 전달)
	static string Root_For(const DOCUMENT& Document, const string& strNodeId);
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Reload
	static bool Read_Source(
		const std::filesystem::path& Path, string& strOutBytes, bool& bOutExists, string& strOutError);
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Attach_Saved (반환값을 Saved에 저장)
	bool Save_Staged(DOCUMENT Candidate, string& strOutStatus);
	// 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Render
	bool Create_Parent(bool bCategory);
	// 저장/목록 교체 직후에만 표시용 인덱스를 갱신하며 프레임 중에는 현재 정본을 차용한다.
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Reload
	void Rebuild_RenderIndex();
	// 검색어나 inventory가 바뀔 때만 표시 index를 만든다. label과 검색 결과는 UI thread가 소유한다.
	// 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Render
	void Rebuild_ResourceFilter();
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Render (eCommand에 COMMAND_KIND::PREVIEW 전달)
	void Queue_Selected(COMMAND_KIND eCommand);
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Render_Branch (strName에 Node.strDisplayName 전달)
	void Render_Branch(const string& strId, const string& strName, bool bRoot);
	// 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Render_Branch
	void Render_Resources(const string& strParentId);
	// 대표 호출 위치 · EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Queue_Selected (strId에 Row.strAssetId 전달)
	const REFERENCE* Find_Reference(EFFECT_RESOURCE_OWNER_KIND eKind, const string& strId) const;

	EFFECT_RESOURCE_OWNER_KIND m_eOwnerFilter = EFFECT_RESOURCE_OWNER_KIND::END;
	DOCUMENT m_Document;
	vector<RESOURCE> m_V1Resources, m_V2Resources;
	// EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Rebuild_ResourceFilter에서 지역 선언에 쓰는 형식이다.
	struct RESOURCE_VIEW_ROW final
	{
		EFFECT_RESOURCE_OWNER_KIND eKind = EFFECT_RESOURCE_OWNER_KIND::END;
		string strAssetId, strDisplayName, strStatus;
		string strVisibleLabel;
		uint32_t iDurationMs = 0u;
		bool bScreenPost = false;
	};
	// EffectAuthoringResourceTree.cpp의 CEffectAuthoringResourceTree::Render_Resources에서 지역 선언에 쓰는 형식이다.
	struct RESOURCE_FILTER_VIEW final
	{
		vector<size_t> Indices;
		bool bSingleLine = true;
	};
	// UI thread 소유. 세 벡터의 모든 변경 경로가 아래 인덱스를 함께 재구성하므로
	// 재할당된 원본 포인터를 다음 프레임으로 보관하지 않는다.
	array<unordered_map<string, size_t>, static_cast<size_t>(EFFECT_RESOURCE_OWNER_KIND::END)> m_ReferenceIndices;
	unordered_map<string, vector<size_t>> m_ChildNodeIndices;
	unordered_map<string, vector<RESOURCE_VIEW_ROW>> m_ResourceRowsByParent;
	unordered_map<string, RESOURCE_FILTER_VIEW> m_FilteredResourcesByParent;
	bool m_bResourceFilterDirty = true;
	deque<COMMAND> m_Commands;
	string m_strBaselineBytes, m_strStatus;
	bool m_bBaselineExists = false, m_bMetadataReady = false, m_bReloadAttempted = false;
	string m_strSelectedParentId = "root.v1";
	EFFECT_RESOURCE_KEY m_SelectedResource;
	EFFECT_RESOURCE_OWNER_KIND m_eCreateKind = EFFECT_RESOURCE_OWNER_KIND::V2_LEAF;
	char m_szName[257] = {};
	char m_szSearch[257] = {};
	string m_strV1CopySource;
	char m_szCopyId[129] = {}, m_szCopyName[257] = {};

};

NS_END
