#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// Per-Area editor organization only. Parents never own or inherit transforms;
// every row keeps the existing map, Deploy or sequence authoring owner.
class CWorldLevelHierarchy final
{
public:
	// WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Merge에서 name·parent 필드에 값을 기록한다.
	// WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Validate에서 id·parent 값을 읽는다.
	struct FOLDER final
	{
		// FOLDER의 id 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
		bool operator==(const FOLDER&) const = default;
		string id, name, parent;
	};

	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh (areaId에 area.id 전달)
	bool Load(const std::filesystem::path& path, const string& areaId, string& status);
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_HierarchyControls
	bool Save(string& status);
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	bool Is_Dirty() const;
	// 소유 객체의 m_Draft.folders에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CWorldLevelTool::Begin_ParentAction(WorldLevelTool.cpp)
	const vector<FOLDER>& Get_Folders() const
	{
		return m_Draft.folders;
	}
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Move_Selection
	string Get_Parent(const string& rowKey) const;
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Move_Selection
	bool Create_Folder(const string& name, const string& parent, string& newId, string& status);
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_ParentDialog
	bool Rename_Folder(const string& id, const string& name, string& status);
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Move_Selection
	bool Move_Folder(const string& id, const string& parent, string& status);
	// Promote children and assigned rows to the removed folder's parent.
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_ParentDialog
	bool Delete_Folder(const string& id, string& status);
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Move_Selection
	bool Assign(const vector<string>& keys, const string& parent, string& status);
	// Commit a fully staged multi-selection operation as one Undo step.
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Move_Selection
	bool Commit_Edit(const CWorldLevelHierarchy& staged, string& status);
	// Save retains history against the new disk baseline. Reload and external
	// merge reset it, so history cannot overwrite another writer's changes.
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Apply_HierarchyHistory
	bool Undo(string& status);
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Apply_HierarchyHistory
	bool Redo(string& status);
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_HierarchyControls
	// m_Undo에 원소가 있으면 true를 반환한다.
	bool Can_Undo() const
	{
		return !m_Undo.empty();
	}
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_HierarchyControls
	// m_Redo에 원소가 있으면 true를 반환한다.
	bool Can_Redo() const
	{
		return !m_Redo.empty();
	}
	// WorldLevelTool.cpp의 CWorldLevelTool::Remember_HierarchySelection에서 primary 필드에 값을 기록한다.
	struct SELECTION final
	{
		vector<string> nodes;
		string primary;
	};
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Remember_HierarchySelection
	// selection의 내용을 m_Selection로 이동해 보관한다.
	void Set_Selection(SELECTION selection)
	{
		m_Selection = std::move(selection);
	}
	// 소유 객체의 m_Selection에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CWorldLevelTool::Apply_HierarchyHistory(WorldLevelTool.cpp)
	const SELECTION& Get_Selection() const
	{
		return m_Selection;
	}

private:
	// WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Merge에서 assignments 값을 읽는다.
	struct STATE final
	{
		// STATE의 folders·assignments 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
		bool operator==(const STATE&) const = default;
		vector<FOLDER> folders;
		map<string, string> assignments;
	};

	// 대표 호출 위치 · WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Save
	static bool Validate(const STATE& state, string& status);
	// 대표 호출 위치 · WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Load
	// staged의 값을 출력 참조 out로 옮긴다.
	static bool Parse(const string& bytes, const string& areaId, STATE& out, string& status);
	// 호출 위치 · WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Save (반환값을 bytes에 저장)
	static string Serialize(const STATE& state, const string& areaId);
	// 호출 위치 · WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Save
	// merged의 값을 출력 참조 out로 옮긴다.
	static bool Merge(const STATE& baseline, const STATE& local, const STATE& disk, STATE& out, string& status);
	// 대표 호출 위치 · WorldLevelHierarchy.cpp의 CWorldLevelHierarchy::Commit_Edit (candidate에 staged.m_Draft 전달)
	bool Commit(STATE candidate, const char* message, string& status);

	std::filesystem::path m_Path;
	string m_AreaId, m_BaselineBytes;
	STATE m_Draft, m_Baseline;
	// 월드 계층 편집을 취소·재실행할 수 있도록 편집 상태와 당시 선택 항목을 같은 이력에 저장한다.
	struct HISTORY final
	{
		STATE state;
		SELECTION selection;
	};
	vector<HISTORY> m_Undo, m_Redo;
	SELECTION m_Selection;
	bool m_Loaded = false, m_BaselineExists = false, m_Dirty = false;
};
NS_END
