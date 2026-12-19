#include "EffectEditingSession.h"
#include "Client_StdDefines.h"
#include "EffectV2_Runtime.h"

NS_BEGIN(Client)
// 호출 위치 · CEffectEditingSession::Load
// id의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool Group_Id(const string& id)
{
	return !id.empty() && id.size() <= 160u &&
		   std::all_of(
			   id.begin(),
			   id.end(),
			   [](unsigned char c)
			   {
				   return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
						  c == '_' || c == '-';
			   });
}
// 대표 호출 위치 · CEffectEditingSession::Load
// path 경로를 바이너리 스트림 stream으로 열어 읽는다. 읽은 데이터를 exists에 기록한다.
static bool Read(const std::filesystem::path& path, string& text, bool& exists, string& error)
{
	error_code ec;
	exists = std::filesystem::exists(path, ec);

	if (ec)
	{
		error = ec.message();
		return false;
	}

	text.clear();

	// 판단 1. 파일이 없으면 초안의 존재 여부가 확정된 상태다. 경로 조회 실패나 열기·읽기 실패는 별도 오류로 돌려준다.
	if (!exists)
	{
		return true;
	}

	ifstream stream(path, std::ios::binary);

	if (!stream)
	{
		error = "Cannot read " + path.generic_string();
		return false;
	}

	text.assign(std::istreambuf_iterator<char>(stream), {});

	if (stream.bad())
	{
		error = "Read failed: " + path.generic_string();
		return false;
	}

	return true;
}

// 호출 위치 · EffectAuthoringV2Pane.cpp의 CEffectAuthoringV2Pane::Render_ToolContents
// false 값을 m_GroupExisted에 기록한다.
bool CEffectEditingSession::Promote_ToGroup(string& status)
{
	if (Empty() || !m_NativeLeaf)
	{
		status = "Select a native Effect before creating its group.";
		return false;
	}

	m_Group.strGroupId = New_Id("effect.composition.");

	if (const auto* document = Selected_Document())
	{
		m_Group.strDisplayName = document->strDisplayName;
	}

	m_GroupBaseline.clear();
	m_GroupExisted = false;
	m_NativeLeaf = false;
	m_NativeLeafId.clear();
	Touch();
	status = "Created an unsaved group referencing this Effect. Its original native ID and file are retained.";

	return true;
}

// 대표 호출 위치 · EffectAuthoringV2Pane.cpp의 CEffectAuthoringV2Pane::Open
// staged에 준비한 전체 상태를 마지막에 현재 객체로 이동해 반영한다.
bool CEffectEditingSession::Load(const EFFECT_V2_RESOURCE_KIND kind, const string& id, string& status)
{
	// 판단 1. 저장하지 않은 편집이 남아 있으면 새 자원을 열 수 없다. 변경이 없는 경우에도 새 그룹과 하위 문서를 임시 세션에 모두 읽은 뒤에만 현재 초안을 교체한다.
	if (Dirty())
	{
		status = "Save or Revert the current Effect before opening another resource.";
		return false;
	}

	CEffectEditingSession staged;

	if (kind == EFFECT_V2_RESOURCE_KIND::GROUP)
	{
		if (!Group_Id(id))
		{
			status = "Invalid Effect group ID.";
			return false;
		}

		if (!Read(CEffectV2Document::Group_Path(id), staged.m_GroupBaseline, staged.m_GroupExisted, status) ||
			!staged.m_GroupExisted || !CEffectV2Document::Parse_Group(staged.m_GroupBaseline, staged.m_Group, status))
		{
			return false;
		}

		if (staged.m_Group.strGroupId != id)
		{
			status = "Group file identity does not match its resource ID.";
			return false;
		}

		for (const auto& child : staged.m_Group.Children)
		{
			if (child.eResourceKind != EFFECT_V2_RESOURCE_KIND::LEAF)
			{
				status = "This group requires the original nested-resource editor.";
				return false;
			}

			LEAF leaf;
			const auto& leafId = child.strEffectId;

			if (!Read(CEffectV2Document::Document_Path(leafId), leaf.baseline, leaf.existed, status) || !leaf.existed ||
				!CEffectV2Document::Parse_Document(leaf.baseline, leaf.document, status))
			{
				return false;
			}

			if (leaf.document.strEffectId != leafId)
			{
				status = "Element file identity mismatch: " + leafId;
				return false;
			}

			staged.m_Leaves.emplace(leafId, std::move(leaf));
		}
	}
	else if (kind == EFFECT_V2_RESOURCE_KIND::LEAF)
	{
		// The temporary child supplies selection to shared tuning controls.
		// Native leaf Save never writes this in-memory group.
		LEAF leaf;

		if (!CEffectV2Document::Is_ValidEffectId(id))
		{
			status = "Invalid native Effect ID.";
			return false;
		}

		if (!Read(CEffectV2Document::Document_Path(id), leaf.baseline, leaf.existed, status))
		{
			return false;
		}

		if (!leaf.existed)
		{
			status = "Native Effect source is missing: " + id;
			return false;
		}

		if (!CEffectV2Document::Parse_Document(leaf.baseline, leaf.document, status))
		{
			return false;
		}

		if (leaf.document.strEffectId != id)
		{
			status = "Element file identity mismatch.";
			return false;
		}

		staged.m_Group.strGroupId = New_Id("effect.composition.");
		staged.m_Group.iDurationMs = 0;
		staged.m_Group.strDisplayName = leaf.document.strDisplayName;
		EFFECT_V2_GROUP_CHILD child;
		child.strChildId = New_Id("element.");
		child.strEffectId = child.strResourceId = id;
		staged.m_SelectedChild = child.strChildId;
		staged.m_Group.Children.push_back(std::move(child));
		staged.m_Leaves.emplace(id, std::move(leaf));
		staged.m_NativeLeaf = true;
		staged.m_NativeLeafId = id;
	}
	else
	{
		status = "Unsupported Effect resource kind.";
		return false;
	}

	if (staged.m_SelectedChild.empty() && !staged.m_Group.Children.empty())
	{
		staged.m_SelectedChild = staged.m_Group.Children.front().strChildId;
	}

	*this = std::move(staged);
	status = "Loaded document draft; playback validates only this Effect's resources.";

	return true;
}

// 대표 호출 위치 · EffectAuthoringV2Pane.cpp의 CEffectAuthoringV2Pane::Append
// CEffectV2Document::Is_ValidEffectId(id) 검사를 통과하지 못한 경우 false를 반환한다. child를 m_Group.Children의 끝에 추가한다. child.strChildId 값을 m_SelectedChild에 대응시켜 기록한다.
bool CEffectEditingSession::Append(const string& id, string& status)
{
	if (Empty())
	{
		status = "Create or open an Effect first.";
		return false;
	}

	if (m_NativeLeaf)
	{
		status = "Create a group explicitly before appending another Effect.";
		return false;
	}

	if (!CEffectV2Document::Is_ValidEffectId(id))
	{
		status = "Invalid native Effect ID.";
		return false;
	}

	const bool newLeaf = !m_Leaves.contains(id);

	if (newLeaf)
	{
		LEAF leaf;

		if (!Read(CEffectV2Document::Document_Path(id), leaf.baseline, leaf.existed, status) || !leaf.existed ||
			!CEffectV2Document::Parse_Document(leaf.baseline, leaf.document, status))
		{
			return false;
		}

		if (leaf.document.strEffectId != id)
		{
			status = "Element file identity mismatch.";
			return false;
		}

		m_Leaves.emplace(id, std::move(leaf));
	}

	EFFECT_V2_GROUP_CHILD child;
	child.strChildId = New_Id("element.");
	child.strEffectId = child.strResourceId = id;

	const auto& document = m_Leaves.at(id).document;
	const auto& params = document.Desc.Params;
	const float rate = (std::max)(.001f, params.fPlayRate);
	const double duration =
		params.fLifetime > 0.f ? (std::max)(1.0, std::ceil(double(params.fLifetime) * 1000.0 / rate)) : 3000.0;
	double tail = 0.0;

	if (document.eType == EFFECT_V2_TYPE::PARTICLE)
	{
		child.eStop = EFFECT_V2_CHILD_STOP::DEACTIVATE;
		tail = double(params.Particle.vLifetime.y) / rate;
	}
	else if (document.eType == EFFECT_V2_TYPE::TRAIL)
	{
		child.eStop = EFFECT_V2_CHILD_STOP::DEACTIVATE;
		tail = double(params.Trail.fPointLifetime) / rate;
	}

	const double endMs = duration + std::ceil(tail * 1000.0);

	// 판단 1. endMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(endMs) || endMs > 600000.0)
	{
		if (newLeaf)
		{
			m_Leaves.erase(id);
		}

		status = "Element emission and remaining lifetime exceed the ten-minute timeline.";
		return false;
	}

	child.iDurationMs = static_cast<uint32_t>(duration);
	m_Group.iDurationMs = (std::max)(m_Group.iDurationMs, static_cast<uint32_t>(endMs));
	m_SelectedChild = child.strChildId;
	m_Group.Children.push_back(std::move(child));
	Touch();

	return true;
}

// 대표 호출 위치 · CEffectEditingSession::Create
// child를 m_Group.Children의 끝에 추가한다. child.strChildId 값을 m_SelectedChild에 대응시켜 기록한다.
void CEffectEditingSession::Add_Element(const EFFECT_V2_TYPE type, const string& name)
{
	if (Empty() || m_NativeLeaf || type == EFFECT_V2_TYPE::END)
	{
		return;
	}

	LEAF leaf;
	leaf.document.strEffectId = New_Id("effect.element.");
	leaf.document.strDisplayName = name;
	leaf.document.eType = type;
	leaf.document.Desc.eShape = CEffectV2Document::Shape_ForType(type);
	leaf.document.Desc.bParamsAuthored = true;
	leaf.document.Desc.Params.fLifetime = 3.f;
	leaf.document.Desc.Params.bLoop = false;
	leaf.document.Desc.Params.Particle.bLocalSpace = false;
	EFFECT_V2_GROUP_CHILD child;
	child.strChildId = New_Id("element.");
	child.strEffectId = child.strResourceId = leaf.document.strEffectId;
	child.iDurationMs = 3000;
	m_SelectedChild = child.strChildId;
	m_Leaves.emplace(leaf.document.strEffectId, std::move(leaf));
	m_Group.Children.push_back(std::move(child));
	Touch();
}

// 대표 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Detail
// m_SelectedChild에 보관한 항목을 비운다. m_SelectedChild를 비워 등록된 항목을 정리한다.
void CEffectEditingSession::Remove_Selected()
{
	if (m_NativeLeaf)
	{
		return;
	}

	std::erase_if(
		m_Group.Children,
		[this](const auto& row)
		{
			return row.strChildId == m_SelectedChild;
		});
	m_SelectedChild.clear();
	Touch();
}

// 대표 호출 위치 · EffectAuthoringV2Pane.cpp의 CEffectAuthoringV2Pane::Render_ToolContents
// false 값을 m_Dirty에 기록한다. 입력 status와 write.path, write.after를 CEffectV2Document::Write_AtomicFile에 전달한다.
bool CEffectEditingSession::Save(string& status)
{
	if (Empty())
	{
		status = "Create an Effect first.";
		return false;
	}

	// CEffectEditingSession::Save의 writes에서 path, before를 함께 보관한다.
	struct WRITE
	{
		std::filesystem::path path;
		string before, after;
		bool existed = false;
	};
	vector<WRITE> writes;
	set<string> visited;

	// Validate all changed CPU documents before the first filesystem mutation.
	// 판단 1. writes에 넣을 값은 m_Group.Children의 각 항목에서 가져온다.
	for (const auto& child : m_Group.Children)
	{
		// 판단 1-1. visited의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (!visited.insert(child.strEffectId).second)
		{
			continue;
		}

		const auto it = m_Leaves.find(child.strEffectId);

		// 판단 1-2. m_Leaves의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (it == m_Leaves.end())
		{
			status = "Missing element draft: " + child.strEffectId;
			return false;
		}

		const auto& leaf = it->second;

		if (leaf.document.strEffectId != child.strEffectId)
		{
			status = "Effect draft identity changed; no source was written.";
			return false;
		}

		const auto text = CEffectV2Document::Serialize_Document(leaf.document);
		EFFECT_V2_DOCUMENT validated;

		// 판단 1-3. CEffectV2Document::Parse_Group도 validated를 사용하므로 먼저 Parse_Document의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!CEffectV2Document::Parse_Document(text, validated, status))
		{
			return false;
		}

		writes.push_back({CEffectV2Document::Document_Path(child.strEffectId), leaf.baseline, text, leaf.existed});
	}

	string groupText;

	if (m_NativeLeaf)
	{
		if (m_Group.Children.size() != 1u || m_Group.Children.front().strEffectId != m_NativeLeafId)
		{
			status = "Native Effect selection is inconsistent; no source was written.";
			return false;
		}
	}
	else
	{
		groupText = CEffectV2Document::Serialize_Group(m_Group);
		EFFECT_V2_GROUP validated;

		if (!CEffectV2Document::Parse_Group(groupText, validated, status))
		{
			return false;
		}

		writes.push_back(
			{CEffectV2Document::Group_Path(m_Group.strGroupId), m_GroupBaseline, groupText, m_GroupExisted});
	}

	for (const auto& write : writes)
	{
		string current;
		bool exists = false;

		if (!Read(write.path, current, exists, status))
		{
			return false;
		}

		if (exists != write.existed || current != write.before)
		{
			status = "Save preserved disk data: this resource changed in another editor. Reopen it before saving: " +
					 write.path.filename().string();
			return false;
		}
	}

	size_t committed = 0;

	for (; committed < writes.size(); ++committed)
	{
		const auto& write = writes[committed];

		if (write.existed && write.before == write.after)
		{
			continue;
		}

		if (!CEffectV2Document::Write_AtomicFile(write.path, write.after, status))
		{
			break;
		}
	}

	if (committed != writes.size())
	{
		const auto failure = status;
		string rollbackErrors;

		while (committed > 0)
		{
			const auto& write = writes[--committed];

			if (write.existed && write.before == write.after)
			{
				continue;
			}

			string current, error;
			bool exists = false;

			if (!Read(write.path, current, exists, error) || !exists || current != write.after)
			{
				rollbackErrors += " Changed during rollback: " + write.path.generic_string();
				continue;
			}

			if (write.existed)
			{
				if (!CEffectV2Document::Write_AtomicFile(write.path, write.before, error))
				{
					rollbackErrors += " " + error;
				}
			}
			else
			{
				error_code ec;
				std::filesystem::remove(write.path, ec);

				if (ec)
				{
					rollbackErrors += " " + ec.message();
				}
			}
		}

		status = failure + rollbackErrors;
		return false;
	}

	for (const auto& id : visited)
	{
		auto& leaf = m_Leaves.at(id);
		leaf.baseline = CEffectV2Document::Serialize_Document(leaf.document);
		leaf.existed = true;
	}

	if (!m_NativeLeaf)
	{
		m_GroupBaseline = groupText;
		m_GroupExisted = true;
	}

	m_Dirty = false;
	CEffectV2Runtime::Invalidate_Caches();
	status = m_NativeLeaf
				 ? "Saved native Effect; its ID and file format were retained."
				 : "Saved Effect group and referenced elements. No animation or global graph validation was required.";

	return true;
}

// 대표 호출 위치 · EffectAuthoringV2Pane.cpp의 CEffectAuthoringV2Pane::Render_ToolContents
// staged에 준비한 전체 상태를 마지막에 현재 객체로 이동해 반영한다.
bool CEffectEditingSession::Revert(string& status)
{
	const auto leaf = m_Leaves.find(m_NativeLeafId);
	const bool existed = m_NativeLeaf ? leaf != m_Leaves.end() && leaf->second.existed : m_GroupExisted;

	// 판단 1. 한 번도 저장하지 않은 초안은 폐기하면 빈 상태가 된다. 저장본이 있으면 임시 세션으로 다시 읽은 뒤에만 현재 편집 상태를 바꾼다.
	if (!existed)
	{
		Reset();
		status = "Discarded unsaved Effect draft.";
		return true;
	}

	CEffectEditingSession staged;

	if (!staged.Load(Resource_Kind(), Resource_Id(), status))
	{
		status = "Current draft preserved; saved Effect could not be reloaded: " + status;
		return false;
	}

	*this = std::move(staged);
	status = "Reloaded saved Effect.";

	return true;
}

// 대표 호출 위치 · CEffectEditingSession::Create
// m_Leaves, m_SelectedChild, m_GroupBaseline를 비우고 m_NativeLeaf 값을 false로 되돌린다.
void CEffectEditingSession::Reset()
{
	m_Group = {};
	m_Leaves.clear();
	m_SelectedChild.clear();
	m_GroupBaseline.clear();
	m_GroupExisted = m_Dirty = m_NativeLeaf = false;
	m_NativeLeafId.clear();
}

void CEffectEditingSession::Touch()
{
	m_Dirty = true;
	++m_EditGeneration;
}

EFFECT_V2_GROUP& CEffectEditingSession::Group()
{
	return m_Group;
}

// 대표 호출 위치 · CEffectEditingSession::Promote_ToGroup
// m_Leaves에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
EFFECT_V2_DOCUMENT* CEffectEditingSession::Selected_Document()
{
	const auto* child = Selected_Child();

	// 판단 1. child의 멤버 strEffectId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!child)
	{
		return nullptr;
	}

	const auto found = m_Leaves.find(child->strEffectId);

	return found == m_Leaves.end() ? nullptr : &found->second.document;
}

// 대표 호출 위치 · CEffectEditingSession::Selected_Document
// m_Group.Children에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
EFFECT_V2_GROUP_CHILD* CEffectEditingSession::Selected_Child()
{
	const auto found = std::find_if(
		m_Group.Children.begin(),
		m_Group.Children.end(),
		[this](const auto& child)
		{
			return child.strChildId == m_SelectedChild;
		});

	return found == m_Group.Children.end() ? nullptr : &*found;
}

void CEffectEditingSession::Select(const string& childId)
{
	m_SelectedChild = childId;
}

// 대표 호출 위치 · CEffectEditingSession::Load
// prefix 접두사를 항목 식별값과 결합해 호출자가 사용할 안정 ID를 만든다.
string CEffectEditingSession::New_Id(const char* prefix)
{
	static unsigned ordinal = 0;
	const auto ticks =
		std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
			.count();

	return string(prefix) + std::to_string(ticks) + "." + std::to_string(++ordinal);
}

// 대표 호출 위치 · EffectAuthoringV2Pane.cpp의 CEffectAuthoringV2Pane::Create
// name 값을 m_Group.strDisplayName에 기록한다. 입력 type와 name를 Add_Element에 전달한다.
void CEffectEditingSession::Create(const string& name, const EFFECT_V2_TYPE type, const EFFECT_V2_RESOURCE_KIND kind)
{
	Reset();
	m_Group.strGroupId = New_Id("effect.composition.");
	m_Group.strDisplayName = name;
	m_Group.iDurationMs = 5000;
	Add_Element(type, name);

	if (kind == EFFECT_V2_RESOURCE_KIND::LEAF && !m_Group.Children.empty())
	{
		m_NativeLeaf = true;
		m_NativeLeafId = m_Group.Children.front().strEffectId;
	}
}
NS_END
