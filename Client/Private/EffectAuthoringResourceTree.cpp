// 저장된 이펙트 목록과 분류 문서를 읽어 트리·검색·선택 UI를 구성하고 분류 편집을 검증해 저장한다.

#include "CompositionEditing.h"
#include "Client_StdDefines.h"
#include "Loading_EffectCatalog.h"
#include "imgui.h"
#include "EffectAuthoringResourceTree.h"
#include "CompositionResourceTree.h"
#include "DataJson.h"
#include "EffectV2_Catalog.h"
#include "ProjectDataRoot.h"
#include <cctype>
#include <cstdio>

// ImGui clipper의 int 개수 경계를 검사한다.

NS_BEGIN(EffectAuthoringResourceTreePrivate)
using OWNER = EFFECT_RESOURCE_OWNER_KIND;
constexpr size_t MAX_NODES = 4096u;
constexpr size_t MAX_REFERENCES = 16384u;

// 대표 호출 위치 · CEffectAuthoringResourceTree::Parse
// Message의 값을 출력 참조 Error로 옮긴다.
bool Fail(string& Error, string Message)
{
	Error = std::move(Message);
	return false;
}

// 대표 호출 위치 · CEffectAuthoringResourceTree::Validate
// Id의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool Stable_Id(const string& Id, size_t Maximum = 160u)
{
	return !Id.empty() && Id.size() <= Maximum &&
		   std::all_of(
			   Id.begin(),
			   Id.end(),
			   [](unsigned char C)
			   {
				   return (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '.' ||
						  C == '_' || C == '-';
			   });
}

// 대표 호출 위치 · CEffectAuthoringResourceTree::Validate (Value에 Node.strDisplayName 전달)
// 표시 이름 검사를 통과하고 공백 외 글자가 하나 이상 있을 때만 이펙트 리소스 트리의 이름으로 허용한다.
bool Name(const string& Value)
{
	return !Value.empty() && CEffectV2Document::Is_ValidDisplayName(Value) &&
		   Value.find_first_not_of(" \t\r\n") != string::npos;
}

// 대표 호출 위치 · CEffectAuthoringResourceTree::Serialize (Kind에 Ref.eKind 전달)
// Kind의 OWNER::V1_DOCUMENT 분기는 "V1"로 대응한다. 별도 분기가 없는 값은 ""를 반환한다.
const char* Kind_Key(OWNER Kind)
{
	// 판단 1. Kind의 각 값에 대응하는 문자열을 여기서 선택한다. OWNER::V1_DOCUMENT에는 "V1"이 대응한다.
	switch (Kind)
	{
	case OWNER::V1_DOCUMENT:
		return "V1";
	case OWNER::V2_LEAF:
		return "V2_LEAF";
	case OWNER::V2_GROUP:
		return "V2_GROUP";
	default:
		return "";
	}
}

// 호출 위치 · CEffectAuthoringResourceTree::Parse
// Key가 "V1"이면 OWNER::V1_DOCUMENT로 대응한다.
OWNER Parse_Kind(const string& Key)
{
	if (Key == "V1")
	{
		return OWNER::V1_DOCUMENT;
	}

	if (Key == "V2_LEAF")
	{
		return OWNER::V2_LEAF;
	}

	if (Key == "V2_GROUP")
	{
		return OWNER::V2_GROUP;
	}

	return OWNER::END;
}

// 대표 호출 위치 · CEffectAuthoringResourceTree::Validate (Kind에 Ref.eKind 전달)
// Kind 값이 OWNER::V1_DOCUMENT와 같은 경우 "root.v1"를 반환한다.
string Root_ForKind(OWNER Kind)
{
	if (Kind == OWNER::V1_DOCUMENT)
	{
		return "root.v1";
	}

	if (Kind == OWNER::V2_LEAF || Kind == OWNER::V2_GROUP)
	{
		return "root.v2";
	}

	return {};
}

// 대표 호출 위치 · CEffectAuthoringResourceTree::Render
// Prefix 접두사를 항목 식별값과 결합해 호출자가 사용할 안정 ID를 만든다.
string New_Id(const char* Prefix)
{
	static atomic<uint64_t> Serial{0u};

	return string(Prefix) + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + "." +
		   std::to_string(GetCurrentProcessId()) + "." + std::to_string(++Serial);
}

// 호출 위치 · CEffectAuthoringResourceTree::Serialize (Value에 Node.strId 전달)
// Value를 CDataJson::Escape로 이스케이프한 뒤 양쪽에 큰따옴표를 붙여 JSON 문자열 리터럴을 만든다.
string Quoted(const string& Value)
{
	return "\"" + CDataJson::Escape(Value) + "\"";
}

// 호출 위치 · CEffectAuthoringResourceTree::Parse
// Key로 지정한 JSON 값을 객체 형식으로 읽는다.
bool Fields(const DATA_JSON_VALUE& Value, initializer_list<const char*> Keys)
{
	if (!Value.Is_Object() || Value.Get_Object().size() != Keys.size())
	{
		return false;
	}

	for (const char* Key : Keys)
	{
		if (!Value.Find(Key))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CEffectAuthoringResourceTree::Parse (Out에 Node.strId 전달)
// Key로 지정한 JSON 값을 문자열 형식으로 읽는다. 해석된 결과는 Out에 기록한다.
bool String_Field(const DATA_JSON_VALUE& Value, const char* Key, string& Out)
{
	const auto* Field = Value.Find(Key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 Field의 JSON 형식을 먼저 확인한다.
	if (!Field || !Field->Is_String())
	{
		return false;
	}

	Out = Field->Get_String();

	return true;
}

// Discovery reads only scalar header metadata. Native owner codecs validate
// the complete document on Open/Play; listing must not parse every emitter.
// 호출 위치 · CEffectAuthoringResourceTree::Read_V1Inventory (Error에 Row.strStatus 전달)
// Parsed의 값을 출력 참조 Header로 옮긴다.
bool Read_V1Header(const std::filesystem::path& Path, DATA_JSON_VALUE& Header, string& Error)
{
	ifstream Input(Path, std::ios::binary);

	if (!Input.is_open())
	{
		return Fail(Error, "Cannot open effect source: " + Path.string());
	}

	char Buffer[4096];
	Input.read(Buffer, sizeof(Buffer));

	if (Input.bad())
	{
		return Fail(Error, "Cannot read effect source: " + Path.string());
	}

	const string_view Bytes(Buffer, static_cast<size_t>(Input.gcount()));
	size_t Begin = Bytes.starts_with("\xEF\xBB\xBF") ? 3u : 0u;
	Begin = Bytes.find_first_not_of(" \t\r\n", Begin);
	Header = DATA_JSON_VALUE::Object({});

	if (Begin == string_view::npos || Bytes[Begin] != '{')
	{
		return true;
	}

	size_t End = Begin + 1u;
	bool Quoted = false, Escaped = false, Complete = false;
	size_t Depth = 1u;

	for (size_t Index = Begin + 1u; Index < Bytes.size(); ++Index)
	{
		const char C = Bytes[Index];

		if (Quoted)
		{
			if (Escaped)
			{
				Escaped = false;
			}
			else if (C == '\\')
			{
				Escaped = true;
			}
			else if (C == '"')
			{
				Quoted = false;
			}

			continue;
		}

		if (C == '"')
		{
			Quoted = true;
		}
		else if (C == ',' && Depth == 1u)
		{
			End = Index;
		}
		else if (C == '[' || C == '{')
		{
			++Depth;
		}
		else if (C == ']' || C == '}')
		{
			if (--Depth == 0u)
			{
				End = Index + 1u;
				Complete = true;
				break;
			}
		}
	}

	string Prefix(Bytes.substr(Begin, End - Begin));

	// 판단 1. 트리 이름을 얻는 데 문서 전체가 필요하지 않으므로 앞부분에서 완성된 속성만 해석한다. 메타데이터가 범위를 벗어나면 파일 이름과 저장된 표시명을 쓸 수 있으며, 이 결과로 문서 전체의 유효성을 판정하지 않는다.
	if (!Complete)
	{
		Prefix += '}';
	}

	string Ignored;
	DATA_JSON_VALUE Parsed;

	if (CDataJson::Parse(Prefix, Parsed, Ignored) && Parsed.Is_Object())
	{
		Header = std::move(Parsed);
	}

	// Missing/out-of-order/long metadata falls back to the stable filename
	// and saved tree label. A header scan is not document admission.
	return true;
}

// 대표 호출 위치 · Matches_KoukuSavedEffect (Text에 view.assetId 전달)
// 두 문자열의 문자를 같은 대소문자 기준으로 비교해 검색어가 포함되는지 판정한다.
bool Contains(const string& Text, const string& Search)
{
	return std::search(
			   Text.begin(),
			   Text.end(),
			   Search.begin(),
			   Search.end(),
			   [](unsigned char A, unsigned char B)
			   {
				   return std::tolower(A) == std::tolower(B);
			   }) != Text.end();
}
NS_END

using namespace EffectAuthoringResourceTreePrivate;

// 직접 호출 · CEffect_Tool::Render_SavedAuthoredEffectSection(Effect_Tool_AllEffects.cpp)
Client::EFFECT_TOOL_KOUKU_EFFECT_VIEW Client::Describe_KoukuSavedEffect(
	const string& id, const string& displayName, vector<string> path)
{
	EFFECT_TOOL_KOUKU_EFFECT_VIEW label;
	label.assetId = id;
	label.originalName = displayName.empty() ? id : displayName;

	for (const auto& segment : path)
	{
		if (!label.fullPath.empty())
		{
			label.fullPath += " / ";
		}

		label.fullPath += segment;
	}

	if (!path.empty() && path.front() == "KoukuSaydon")
	{
		path.erase(path.begin());
	}

	// 신규 수동 문서는 같은 관문 분류를 메타데이터 저장 전에도 표시한다.
	int32_t ManualGate = 0;

	for (int32_t Gate = 1; Gate <= 4; ++Gate)
	{
		const string Category = Gate <= 3 ? "gate" + std::to_string(Gate) : "common";

		if (id.starts_with("effect.koukusaydon." + Category + ".manual."))
		{
			ManualGate = Gate;
			break;
		}
	}

	if (path.empty() && ManualGate != 0)
	{
		path.push_back(ManualGate <= 3 ? "Gate " + std::to_string(ManualGate) : "Common");
	}

	const auto GateOrder = [](const string& gate)
	{
		if (gate == "\x31\xEA\xB4\x80\xEB\xAC\xB8" || gate == "Gate 1")
		{
			return 1;
		}

		if (gate == "\x32\xEA\xB4\x80\xEB\xAC\xB8" || gate == "Gate 2")
		{
			return 2;
		}

		if (gate == "\x33\xEA\xB4\x80\xEB\xAC\xB8" || gate == "Gate 3")
		{
			return 3;
		}

		if (gate == "\xEA\xB3\xB5\xED\x86\xB5" || gate == "Common")
		{
			return 4;
		}

		return 0;
	};

	// Bingo belongs below gate 3; retain its authored category in the leaf path.
	if (!path.empty() &&
		(path.front() == "BINGO" || path.front() == "Bingo" || path.front() == "\xEB\xB9\x99\xEA\xB3\xA0"))
	{
		path.insert(path.begin(), "Gate 3");
	}

	// 판단 1. path에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!path.empty())
	{
		label.gateOrder = GateOrder(path.front());
	}

	if (path.empty() || label.gateOrder == 0)
	{
		label.gateOrder = 4;
		string category = "\xEA\xB8\xB0\xED\x83\x80\x20\xEC\x9D\xB4\xED\x8E\x99\xED\x8A\xB8";

		for (int gate = 1; gate <= 3; ++gate)
		{
			const string prefix = ".gate" + std::to_string(gate) + ".";
			const auto found = id.find(prefix);

			if (found == string::npos)
			{
				continue;
			}

			label.gateOrder = gate;

			const auto from = found + prefix.size();
			category = id.substr(from, id.find('.', from) - from);
			break;
		}

		const string gate = label.gateOrder <= 3 ? std::to_string(label.gateOrder) + "\xEA\xB4\x80\xEB\xAC\xB8"
												 : "\xEA\xB3\xB5\xED\x86\xB5";

		if (path.empty())
		{
			const bool intro = category == "intro";

			if (category == "showtime")
			{
				category = "\xEC\x87\xBC\xED\x83\x80\xEC\x9E\x84";
			}
			else if (category == "rainbow")
			{
				category = "\xEB\xAC\xB4\xEC\xA7\x80\xEA\xB0\x9C";
			}
			else if (category == "mario")
			{
				category = "\xEB\xA7\x88\xEB\xA6\xAC\xEC\x98\xA4";
			}
			else if (intro)
			{
				category = "\xEC\x9E\x85\xEC\x9E\xA5";
			}
			else if (category == "downstrike" || category == "slam" || category == "staff")
			{
				category =
					"\xEC\xA7\x80\xED\x8C\xA1\xEC\x9D\xB4\x20\xEB\x82\xB4\xEB\xA0\xA4\xEC\xB0\x8D\xEA\xB8\xB0\x20\xC2\xB7\x20\xED\x99\x94\xEC\x97\xBC";
			}
			else if (category == "spider")
			{
				category = "\xEA\xB1\xB0\xEB\xAF\xB8\x20\xEC\xB9\xB4\xEC\x9A\xB4\xED\x84\xB0";
			}

			path = {gate, intro ? "\xEC\x97\xB0\xEC\xB6\x9C" : "\xED\x8C\xA8\xED\x84\xB4", category};
		}
		else
		{
			path.insert(path.begin(), gate);
		}
	}
	else
	{
		path.front() = label.gateOrder <= 3 ? std::to_string(label.gateOrder) + "\xEA\xB4\x80\xEB\xAC\xB8"
											: "\xEA\xB3\xB5\xED\x86\xB5";
	}

	// 판단 2. 관문 바로 아래의 수동 제작물은 사용자가 입력한 이름을 유지한다.
	// 기존 원본의 패턴/연출 하위 경로와 표시명 정리는 아래 공통 경로가 계속 소유한다.
	if (ManualGate != 0 && path.size() == 1u)
	{
		label.text = label.originalName;

		if (label.fullPath.empty())
		{
			label.fullPath = "KoukuSaydon / " + path.front();
		}

		return label;
	}

	if (path.size() == 1u)
	{
		path.push_back("\xEA\xB8\xB0\xED\x83\x80\x20\xEC\x9D\xB4\xED\x8E\x99\xED\x8A\xB8");
	}

	if (path[1] == "Patterns")
	{
		path[1] = "\xED\x8C\xA8\xED\x84\xB4";
	}
	else if (path[1] == "Cinematics")
	{
		path[1] = "\xEC\x97\xB0\xEC\xB6\x9C";
	}

	if (label.fullPath.empty())
	{
		for (const auto& segment : path)
		{
			if (!label.fullPath.empty())
			{
				label.fullPath += " / ";
			}

			label.fullPath += segment;
		}
	}

	string name = label.originalName;
	const string gatePrefix = path.front() + "_";

	if (name.starts_with(gatePrefix))
	{
		name.erase(0u, gatePrefix.size());
	}

	for (size_t index = 2u; index < path.size(); ++index)
	{
		const string prefix = path[index] + "_";

		if (!name.starts_with(prefix))
		{
			break;
		}

		name.erase(0u, prefix.size());
	}

	if (name.empty())
	{
		name = label.originalName;
	}

	label.text = path[1];

	if (path.size() > 2u)
	{
		label.text += " | ";

		for (size_t index = 2u; index < path.size(); ++index)
		{
			if (index > 2u)
			{
				label.text += " / ";
			}

			label.text += path[index];
		}
	}

	label.text += " | " + name;

	return label;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Render_PresentationResources(KoukuSaydonActionWorkbench_Presentation.cpp)
// 쿠크 저장 이펙트의 관문·이름 등 표시 정보를 검색어와 대조한다. 빈 검색어는 전체를 허용한다.
bool Client::Matches_KoukuSavedEffect(const EFFECT_TOOL_KOUKU_EFFECT_VIEW& view, const string& search)
{
	const string gate =
		view.gateOrder <= 3 ? std::to_string(view.gateOrder) + "\xEA\xB4\x80\xEB\xAC\xB8" : "\xEA\xB3\xB5\xED\x86\xB5";

	return search.empty() || Contains(gate, search) || Contains(view.assetId, search) || Contains(view.text, search) ||
		   Contains(view.originalName, search) || Contains(view.fullPath, search);
}

// index 항목을 order 끝에 추가해 수집한 순서를 보존한다.
vector<size_t> Client::Order_KoukuSavedEffects(const vector<EFFECT_TOOL_KOUKU_EFFECT_VIEW>& views)
{
	vector<size_t> order;
	order.reserve(views.size());

	for (size_t index = 0u; index < views.size(); ++index)
	{
		order.push_back(index);
	}

	std::stable_sort(
		order.begin(),
		order.end(),
		[&](const auto leftIndex, const auto rightIndex)
		{
			const auto& left = views[leftIndex];
			const auto& right = views[rightIndex];

			// 판단 1. 원본 뷰를 바꾸지 않고 인덱스만 정렬한다. 같은 관문 안에서 이름을 비교해 저장 효과의 표시 순서를 정한다.
			if (left.gateOrder != right.gateOrder)
			{
				return left.gateOrder < right.gateOrder;
			}

			if (left.text != right.text)
			{
				return left.text < right.text;
			}

			return left.assetId < right.assetId;
		});

	return order;
}

// 직접 호출 · CEffect_Tool::Render_SavedAuthoredEffectSection(Effect_Tool_AllEffects.cpp)
// tree에 views, order 값을 모아 결과로 반환한다.
Client::EFFECT_TOOL_KOUKU_EFFECT_TREE Client::Build_KoukuSavedEffectTree(vector<EFFECT_TOOL_KOUKU_EFFECT_VIEW> views)
{
	EFFECT_TOOL_KOUKU_EFFECT_TREE tree;
	tree.views = std::move(views);
	tree.order = Order_KoukuSavedEffects(tree.views);

	for (size_t index = 0u; index < tree.views.size(); ++index)
	{
		tree.assetIndices.emplace(tree.views[index].assetId, index);
	}

	return tree;
}

bool Client::Begin_KoukuSavedEffectGate(const int gate, const size_t count, const bool expand)
{
	const string label = gate <= 3 ? std::to_string(gate) + "\xEA\xB4\x80\xEB\xAC\xB8" : "\xEA\xB3\xB5\xED\x86\xB5";
	ImGui::PushID(gate);

	if (expand)
	{
		ImGui::SetNextItemOpen(true, ImGuiCond_Always);
	}

	if (ImGui::TreeNodeEx(
			"##KoukuEffectGate",
			ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth,
			"%s (%zu)",
			label.c_str(),
			count))
	{
		return true;
	}

	ImGui::PopID();

	return false;
}

void Client::End_KoukuSavedEffectGate()
{
	ImGui::TreePop();
	ImGui::PopID();
}

// 직접 호출 · CEffect_Tool::Render_SavedAuthoredEffectSection(Effect_Tool_AllEffects.cpp)
// 저장한 쿠크 이펙트 뷰를 정해 둔 순서로 순회해 리소스 선택 트리에 표시한다.
void Client::Render_KoukuSavedEffectTree(
	const EFFECT_TOOL_KOUKU_EFFECT_TREE& tree,
	const function<void(size_t)>& renderLeaf,
	const bool expandAll,
	const string_view revealAssetId,
	const function<bool(size_t)>& isVisible)
{
	const auto& views = tree.views;
	const auto& order = tree.order;

	for (int gate = 1; gate <= 4; ++gate)
	{
		size_t count = 0u;
		bool reveal = false;

		// 판단 1. 관문에 속하고 현재 필터를 통과한 행만 먼저 센다. 트리를 펼쳤을 때도 같은 조건으로 그려 관문 옆의 개수와 실제 목록을 맞춘다.
		for (const auto index : order)
		{
			if (views[index].gateOrder == gate && (!isVisible || isVisible(index)))
			{
				++count;
				reveal |= !revealAssetId.empty() && views[index].assetId == revealAssetId;
			}
		}

		if (Begin_KoukuSavedEffectGate(gate, count, expandAll || reveal))
		{
			for (const auto index : order)
			{
				if (views[index].gateOrder == gate && (!isVisible || isVisible(index)))
				{
					renderLeaf(index);
				}
			}

			End_KoukuSavedEffectGate();
		}
	}
}

NS_BEGIN(Client)
// V2 리프·그룹을 소유한 리소스 트리는 처음에 루트 항목을 부모로 선택한다.
// 생성 위치 · CEffect_Tool_V2::Configure_AuthoringWorkspace(Effect_Tool_V2.cpp), CEffect_Tool::Configure_AuthoringWorkspace(Effect_Tool_Workspace.cpp)에서 이 형식의 소유 객체를 생성한다.
CEffectAuthoringResourceTree::CEffectAuthoringResourceTree(EFFECT_RESOURCE_OWNER_KIND owner) : m_eOwnerFilter(owner)
{
	if (owner == OWNER::V2_LEAF || owner == OWNER::V2_GROUP)
	{
		m_strSelectedParentId = "root.v2";
	}
}

// 화면의 “Reload” 항목의 입력 분기에서 Reload를 호출해 편집 명령을 적용한다.
void CEffectAuthoringResourceTree::Render()
{
	if (!m_bReloadAttempted)
	{
		Reload(m_strStatus);
	}

	ImGui::SeparatorText("Saved Effects");

	// 판단 1. ‘Reload’에 선택 입력이 들어온 프레임에만 Reload을 호출한다.
	if (ImGui::Button("Reload##SavedEffectTree"))
	{
		Reload(m_strStatus);
	}

	ImGui::SameLine();

	if (m_eOwnerFilter == OWNER::V1_DOCUMENT)
	{
		ImGui::TextDisabled("V1 %zu", m_V1Resources.size());
	}
	else if (m_eOwnerFilter != OWNER::END)
	{
		ImGui::TextDisabled("V2 %zu", m_V2Resources.size());
	}
	else
	{
		ImGui::TextDisabled("V1 %zu | V2 %zu", m_V1Resources.size(), m_V2Resources.size());
	}

	ImGui::SetNextItemWidth(-1.f);

	if (ImGui::InputTextWithHint("##SavedEffectSearch", "Search saved name or ID", m_szSearch, sizeof(m_szSearch)))
	{
		m_bResourceFilterDirty = true;
	}

	if (m_bResourceFilterDirty)
	{
		Rebuild_ResourceFilter();
	}

	ImGui::BeginChild("##SavedEffectTree", ImVec2(0.f, 280.f), ImGuiChildFlags_Borders);

	if (m_eOwnerFilter == OWNER::END || m_eOwnerFilter == OWNER::V1_DOCUMENT)
	{
		Render_Branch("root.v1", "V1", true);
	}

	if (m_eOwnerFilter != OWNER::V1_DOCUMENT)
	{
		Render_Branch("root.v2", "V2", true);
	}

	ImGui::EndChild();
	ImGui::BeginDisabled(!m_SelectedResource.Is_Valid());

	if (m_eOwnerFilter == OWNER::END)
	{
		if (ImGui::Button("Open Source##SavedEffect"))
		{
			Queue_Selected(COMMAND_KIND::OPEN);
		}

		ImGui::SameLine();
	}

	if (ImGui::Button("Preview##SavedEffect"))
	{
		Queue_Selected(COMMAND_KIND::PREVIEW);
	}

	ImGui::SameLine();

	if (ImGui::Button("Append##SavedEffect"))
	{
		Queue_Selected(COMMAND_KIND::APPEND);
	}

	ImGui::EndDisabled();

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("Append the selected saved Effect or Group as one occurrence at the Sequencer cursor.");
	}

	ImGui::TextWrapped("Parent: %s", Selected_ParentName().c_str());
	ImGui::SetNextItemWidth(-1.f);
	ImGui::InputTextWithHint("##SavedEffectName", "Name", m_szName, sizeof(m_szName));
	ImGui::BeginDisabled(!m_bMetadataReady || !Name(m_szName));

	if (ImGui::Button("Create Parent"))
	{
		Create_Parent(false);
	}

	ImGui::EndDisabled();

	if (ImGui::CollapsingHeader("Advanced##SavedEffectTree"))
	{
		ImGui::BeginDisabled(!m_bMetadataReady || !Name(m_szName));

		if (ImGui::Button("Create Category"))
		{
			Create_Parent(true);
		}

		ImGui::EndDisabled();
	}

	// 판단 3. 생성 draft는 V2 전문 편집기가 소유한다. 공용 트리는 저장된 리소스만 열거나 타임라인에 넣는다.
	if (m_eOwnerFilter != OWNER::END && Root_For(m_Document, m_strSelectedParentId) == "root.v2" &&
		ImGui::CollapsingHeader("Advanced V2 Creation"))
	{
		int Kind = m_eCreateKind == OWNER::V2_GROUP ? 1 : 0;

		// 판단 3-1. ‘Create kind’의 값이 실제로 바뀐 경우에만 m_eCreateKind에 Kind == 1 ? OWNER::V2_GROUP : OWNER::V2_LEAF
		// 값을 저장한다.
		if (ImGui::Combo("Create kind", &Kind, "Effect\0Group\0"))
		{
			m_eCreateKind = Kind == 1 ? OWNER::V2_GROUP : OWNER::V2_LEAF;
		}

		ImGui::BeginDisabled(!Name(m_szName) || Selected_Kind() == OWNER::END || m_Commands.size() >= 32u);

		if (ImGui::Button("Create V2 Resource"))
		{
			m_Commands.push_back(
				{COMMAND_KIND::CREATE_EFFECT,
				 Selected_Kind(),
				 New_Id("effect.user."),
				 m_szName,
				 m_strSelectedParentId});
		}

		ImGui::EndDisabled();
	}

	if (m_eOwnerFilter == OWNER::END || m_eOwnerFilter == OWNER::V1_DOCUMENT)
	{
		ImGui::SeparatorText("V1 Recovery Copy");
		ImGui::TextWrapped(
			"Current V1 Effect: %s",
			m_strV1CopySource.empty() ? "Open a V1 Effect first" : m_strV1CopySource.c_str());
		ImGui::InputText("New Effect ID", m_szCopyId, sizeof(m_szCopyId));
		ImGui::InputText("Copy display name", m_szCopyName, sizeof(m_szCopyName));
		ImGui::TextWrapped("Destination parent: %s", Selected_ParentName().c_str());
		ImGui::BeginDisabled(
			m_strV1CopySource.empty() || !m_bMetadataReady ||
			Root_For(m_Document, m_strSelectedParentId) != "root.v1" || !Stable_Id(m_szCopyId, 128u) ||
			!Name(m_szCopyName) || m_Commands.size() >= 32u);

		if (ImGui::Button("Create V1 Recovery Copy"))
		{
			m_Commands.push_back(
				{COMMAND_KIND::CREATE_V1_COPY,
				 OWNER::V1_DOCUMENT,
				 m_szCopyId,
				 m_szCopyName,
				 m_strSelectedParentId,
				 m_strV1CopySource});
		}

		ImGui::EndDisabled();
		ImGui::TextWrapped(
			"Copies every Element and its source recipe into a new saved Effect. Catalog admission and Animation Tool cue selection are separate steps.");
	}

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}
}

void CEffectAuthoringResourceTree::Set_IncludeV2InComposition(const bool enabled)
{
	const OWNER owner = enabled ? OWNER::END : OWNER::V1_DOCUMENT;

	if (m_eOwnerFilter == owner)
	{
		return;
	}

	m_eOwnerFilter = owner;

	// 판단 1. V2를 제외했는데 그 아래 항목이 선택된 상태라면 선택 경로도 옮긴다. 화면에 없는 V2 항목이 다음 편집의 대상이 되지 않게 한다.
	if (!enabled && Root_For(m_Document, m_strSelectedParentId) == "root.v2")
	{
		m_SelectedResource = {};
		m_strSelectedParentId = "root.v1";
	}

	m_bReloadAttempted = false;
}

// m_strV1CopySource 값이 AssetId와 같은 경우 이 단계에서 반환한다. AssetId 값을 m_strV1CopySource에 기록한다.
void CEffectAuthoringResourceTree::Set_V1CopySource(const string& AssetId, const string& DisplayName)
{
	if (m_strV1CopySource == AssetId)
	{
		return;
	}

	m_strV1CopySource = AssetId;
	std::snprintf(m_szCopyId, sizeof(m_szCopyId), "%s", New_Id("effect.user.").c_str());
	// Keep the exact source label; the copy dialog accepts its new UTF-8 name.
	std::snprintf(m_szCopyName, sizeof(m_szCopyName), "%s", DisplayName.c_str());
}

// m_Commands에 먼저 들어온 항목을 Out에 전달하고 큐에서 제거한다.
bool CEffectAuthoringResourceTree::Take_Command(COMMAND& Out)
{
	// 판단 1. m_Commands에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_Commands.empty())
	{
		return false;
	}

	Out = std::move(m_Commands.front());
	m_Commands.pop_front();

	return true;
}

// true 값을 m_bReloadAttempted에 기록한다. CProjectDataRoot::Resolve에 "Effects/EffectResourceTree.json"를 인자로 전달한다.
bool CEffectAuthoringResourceTree::Reload(string& Status)
{
	m_bReloadAttempted = true;
	string Bytes, Error;
	bool Exists = false;
	DOCUMENT Staged;
	const bool MetadataReady =
		Read_Source(CProjectDataRoot::Resolve("Effects/EffectResourceTree.json"), Bytes, Exists, Error) &&
		(!Exists || Parse(Bytes, Staged, Error));

	if (MetadataReady)
	{
		m_Document = std::move(Staged);
		m_strBaselineBytes = std::move(Bytes);
		m_bBaselineExists = Exists;
		m_bMetadataReady = true;

		if (Root_For(m_Document, m_strSelectedParentId).empty())
		{
			m_strSelectedParentId =
				m_eOwnerFilter == OWNER::V2_LEAF || m_eOwnerFilter == OWNER::V2_GROUP ? "root.v2" : "root.v1";
		}
	}

	Status = MetadataReady ? "Saved Effects metadata ready." : "Previous tree preserved: " + Error;
	string InventoryError;
	const bool V1Ready = (m_eOwnerFilter == OWNER::V2_LEAF || m_eOwnerFilter == OWNER::V2_GROUP) ||
						 Read_V1Inventory(m_V1Resources, InventoryError);

	if (!V1Ready)
	{
		Status += " V1 previous list preserved: " + InventoryError;
	}

	vector<EFFECT_V2_RESOURCE_SUMMARY> V2;
	const bool V2Ready =
		m_eOwnerFilter == OWNER::V1_DOCUMENT || CEffectV2Catalog::Get().Read_Inventory(V2, InventoryError);

	if (V2Ready)
	{
		vector<RESOURCE> Rows;

		// 판단 1. Rows에 넣을 값은 V2의 각 항목에서 가져온다.
		for (const auto& Row : V2)
		{
			Rows.push_back(
				{Row.eKind == EFFECT_V2_RESOURCE_KIND::GROUP ? OWNER::V2_GROUP : OWNER::V2_LEAF,
				 Row.strResourceId,
				 Row.strDisplayName,
				 Row.strStatus,
				 {},
				 {},
				 Row.iDurationMs,
				 Row.eKind == EFFECT_V2_RESOURCE_KIND::LEAF && Row.strCategory == "ScreenPost"});
		}

		m_V2Resources = std::move(Rows);
	}
	else
	{
		Status += " V2 previous list preserved: " + InventoryError;
	}

	Rebuild_RenderIndex();
	m_strStatus = Status;

	return MetadataReady && V1Ready && V2Ready;
}

// 직접 호출 · CEffect_Tool::Try_SaveDocumentAs(Effect_Tool_DocumentIo.cpp)
bool CEffectAuthoringResourceTree::Attach_Saved(
	OWNER Kind,
	const string& AssetId,
	const string& DisplayName,
	const string& ParentId,
	string& Status,
	const string& ParentDisplayName)
{
	if (!m_bReloadAttempted)
	{
		Reload(Status);
	}

	DOCUMENT Candidate = m_Document;
	const auto Found = std::find_if(
		Candidate.References.begin(),
		Candidate.References.end(),
		[&](const REFERENCE& Ref)
		{
			return Ref.eKind == Kind && Ref.strAssetId == AssetId;
		});
	const string Parent = !ParentId.empty()                     ? ParentId
						  : Found != Candidate.References.end() ? Found->strParentId
																: Root_ForKind(Kind);

	// 새 제작 폴더와 reference를 같은 freshness/원자 저장에 묶는다. 이미 있는 폴더의 이름은 보존한다.
	string PatternId;
	int32_t Gate = 0;
	const bool KoukuParent = Try_ParseKoukuCreationParent(Parent, Gate);

	if (Kind == OWNER::V1_DOCUMENT && (Try_ParseValtanCreationParent(Parent, PatternId) || KoukuParent))
	{
		const auto EnsureFolder = [&](const string& Id, const string& ParentNode, const string& Label)
		{
			const auto Existing = std::find_if(
				Candidate.Nodes.begin(),
				Candidate.Nodes.end(),
				[&](const NODE& Node)
				{
					return Node.strId == Id;
				});

			// 판단 1. Existing가 Candidate.Nodes의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
			if (Existing != Candidate.Nodes.end())
			{
				return Existing->strParentId == ParentNode && Existing->bCategory;
			}

			Candidate.Nodes.push_back({Id, ParentNode, Label, true});
			return true;
		};

		// 선택한 쿠크세이튼 관문과 reference도 기존 freshness/원자 저장에 함께 포함한다.
		const bool FoldersReady =
			KoukuParent ? EnsureFolder("koukusaydon.resources", "root.v1", "KoukuSaydon") &&
							  EnsureFolder(
								  Parent,
								  "koukusaydon.resources",
								  Gate <= 3 ? "Gate " + std::to_string(Gate) : "Common")
						: EnsureFolder("valtan.resources", "root.v1", "Valtan") &&
							  EnsureFolder("valtan.resources.created.independent", "valtan.resources", "Independent") &&
							  EnsureFolder("valtan.resources.created.pattern", "valtan.resources", "Pattern") &&
							  (PatternId.empty() || EnsureFolder(
														Parent,
														"valtan.resources.created.pattern",
														ParentDisplayName.empty() ? PatternId : ParentDisplayName));

		if (!FoldersReady)
		{
			return Fail(
				Status,
				"The selected creation folder has conflicting saved ownership; reload before saving its placement.");
		}
	}

	REFERENCE Ref{Kind, AssetId, DisplayName, Parent};

	if (Found == Candidate.References.end())
	{
		Candidate.References.push_back(std::move(Ref));
	}
	else
	{
		*Found = std::move(Ref);
	}

	const bool Saved = Save_Staged(std::move(Candidate), Status);

	m_strStatus = Status;

	if (Saved)
	{
		m_strSelectedParentId = Parent;
		m_SelectedResource = {Kind, AssetId};

		// The resource owner has just committed this exact identity. Update
		// only its row; full discovery remains an explicit Reload operation.
		auto& Rows = Kind == OWNER::V1_DOCUMENT ? m_V1Resources : m_V2Resources;
		const auto Row = std::find_if(
			Rows.begin(),
			Rows.end(),
			[&](const RESOURCE& Value)
			{
				return Value.eKind == Kind && Value.strAssetId == AssetId;
			});
		RESOURCE SavedRow{Kind, AssetId, DisplayName, {}};

		if (Row != Rows.end())
		{
			*Row = std::move(SavedRow);
		}
		else
		{
			Rows.push_back(std::move(SavedRow));
			std::sort(
				Rows.begin(),
				Rows.end(),
				[](const RESOURCE& A, const RESOURCE& B)
				{
					return A.strAssetId < B.strAssetId;
				});
		}

		Rebuild_RenderIndex();
	}

	return Saved;
}

string CEffectAuthoringResourceTree::Valtan_CreationParent(const string& PatternId)
{
	return PatternId.empty() ? "valtan.resources.created.independent" : "valtan.resources.created.pattern." + PatternId;
}

// ParentId가 "valtan.resources.created.independent"이면 true로 대응한다.
bool CEffectAuthoringResourceTree::Try_ParseValtanCreationParent(const string& ParentId, string& PatternId)
{
	PatternId.clear();

	if (ParentId == "valtan.resources.created.independent")
	{
		return true;
	}

	constexpr string_view Prefix = "valtan.resources.created.pattern.";

	if (!ParentId.starts_with(Prefix) || ParentId.size() == Prefix.size())
	{
		return false;
	}

	PatternId = ParentId.substr(Prefix.size());

	return Stable_Id(ParentId) && Stable_Id(PatternId);
}

// 모달의 관문 번호는 저장 문자열로 한 번만 변환한다. 범위 밖 입력은 parent를 만들지 않는다.
// 호출 위치 · CEffectAuthoringResourceTree::Try_ParseKoukuCreationParent
string CEffectAuthoringResourceTree::Kouku_CreationParent(const int32_t Gate)
{
	if (Gate < 1 || Gate > 4)
	{
		return {};
	}

	return "koukusaydon.resources.created." + (Gate <= 3 ? "gate" + std::to_string(Gate) : string("common"));
}

// 읽기/재저장에서도 같은 네 분류만 인정하고 실패 시 이전 출력 번호를 남기지 않는다.
bool CEffectAuthoringResourceTree::Try_ParseKoukuCreationParent(const string& ParentId, int32_t& Gate)
{
	Gate = 0;

	for (int32_t Candidate = 1; Candidate <= 4; ++Candidate)
	{
		// 판단 1. ParentId와 Kouku_CreationParent가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (ParentId != Kouku_CreationParent(Candidate))
		{
			continue;
		}

		Gate = Candidate;
		return true;
	}

	return false;
}

// m_strSelectedParentId가 "root.v1"이면 "V1"로 대응한다. 매핑이 없으면 {}를 반환한다.
string CEffectAuthoringResourceTree::Selected_ParentName() const
{
	if (m_strSelectedParentId == "root.v1")
	{
		return "V1";
	}

	if (m_strSelectedParentId == "root.v2")
	{
		return "V2";
	}

	for (const auto& Node : m_Document.Nodes)
	{
		if (Node.strId == m_strSelectedParentId)
		{
			return Node.strDisplayName;
		}
	}

	return {};
}

// Root가 "root.v1"이면 OWNER::V1_DOCUMENT로 대응한다.
Client::EFFECT_RESOURCE_OWNER_KIND CEffectAuthoringResourceTree::Selected_Kind() const
{
	const auto Root = Root_For(m_Document, m_strSelectedParentId);

	if (Root == "root.v1")
	{
		return OWNER::V1_DOCUMENT;
	}

	if (Root == "root.v2")
	{
		return m_eCreateKind;
	}

	return OWNER::END;
}

// 호출 위치 · CEffect_Tool::Render_SavedAuthoredEffectSection(Effect_Tool_AllEffects.cpp)
// staged에 준비한다. 검증에 성공했을 때 완성한 값을 OutRows로 옮긴다.
bool CEffectAuthoringResourceTree::Read_V1Organization(vector<RESOURCE>& OutRows, string& Error)
{
	string bytes;
	bool exists = false;

	if (!Read_Source(CProjectDataRoot::Resolve("Effects/EffectResourceTree.json"), bytes, exists, Error))
	{
		return false;
	}

	DOCUMENT document;

	if (exists && !Parse(bytes, document, Error))
	{
		return false;
	}

	vector<RESOURCE> staged;

	// 판단 1. row.CategoryPath에 넣을 값은 document.References의 각 항목에서 가져온다.
	for (const auto& reference : document.References)
	{
		if (reference.eKind != OWNER::V1_DOCUMENT)
		{
			continue;
		}

		RESOURCE row;
		row.eKind = reference.eKind;
		row.strAssetId = reference.strAssetId;
		row.strDisplayName = reference.strDisplayName;
		row.strParentId = reference.strParentId;

		auto parent = reference.strParentId;

		for (size_t depth = 0u; parent != "root.v1" && depth < MAX_NODES; ++depth)
		{
			const auto node = std::find_if(
				document.Nodes.begin(),
				document.Nodes.end(),
				[&](const auto& entry)
				{
					return entry.strId == parent;
				});

			if (node == document.Nodes.end())
			{
				return Fail(Error, "Saved Effect category parent is unavailable: " + parent);
			}

			row.CategoryPath.push_back(node->strDisplayName);
			parent = node->strParentId;
		}

		std::reverse(row.CategoryPath.begin(), row.CategoryPath.end());
		staged.push_back(std::move(row));
	}

	OutRows = std::move(staged);
	Error.clear();

	return true;
}

// 호출 위치 · CEffectAuthoringResourceTree::Reload
// Root에서 "effectAssetId", "schema", "displayName" 필드를 찾아 해당 값으로 저작 문서를 구성한다.
bool CEffectAuthoringResourceTree::Read_V1Inventory(vector<RESOURCE>& OutRows, string& Error)
{
	const auto Directory = CProjectDataRoot::Resolve("Effects/Authored");
	error_code Code;
	const bool Exists = std::filesystem::exists(Directory, Code);

	if (Code)
	{
		return Fail(Error, "Cannot inspect V1 saved effects: " + Code.message());
	}

	vector<RESOURCE> Staged;

	if (Exists)
	{
		std::filesystem::directory_iterator It(Directory, Code), End;

		if (Code)
		{
			return Fail(Error, "Cannot list V1 saved effects: " + Code.message());
		}

		for (; It != End; It.increment(Code))
		{
			if (Code)
			{
				return Fail(Error, "V1 saved effect scan failed: " + Code.message());
			}

			// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
			if (!It->is_regular_file(Code))
			{
				if (Code)
				{
					return Fail(Error, "Cannot inspect V1 saved effect: " + Code.message());
				}

				continue;
			}

			const string File = It->path().filename().string();
			constexpr string_view Suffix = ".effect.json";

			if (!File.ends_with(Suffix))
			{
				continue;
			}

			RESOURCE Row;
			Row.eKind = OWNER::V1_DOCUMENT;
			Row.strAssetId = CEffectCatalog::Get_AssetIdForAuthoredStem(File.substr(0u, File.size() - Suffix.size()));
			DATA_JSON_VALUE Root;

			if (!Stable_Id(Row.strAssetId))
			{
				Row.strStatus = "Source filename has an invalid stable ID.";
			}
			else if (Read_V1Header(It->path(), Root, Row.strStatus))
			{
				const auto* Id = Root.Find("effectAssetId");
				const auto* Schema = Root.Find("schema");

				if ((Id && (!Id->Is_String() || Id->Get_String() != Row.strAssetId)) ||
					(Schema && (!Schema->Is_String() || Schema->Get_String() != "lostark.effect-authoring")))
				{
					Row.strStatus = "V1 schema or filename identity mismatch.";
				}

				if (const auto* Label = Root.Find("displayName"))
				{
					// 판단 2. Label의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
					if (Label->Is_String() && Name(Label->Get_String()))
					{
						Row.strDisplayName = Label->Get_String();
					}
					else
					{
						Row.strStatus = "V1 displayName is invalid.";
					}
				}
			}

			Staged.push_back(std::move(Row));
		}

		if (Code)
		{
			return Fail(Error, "V1 saved effect scan failed: " + Code.message());
		}
	}

	std::sort(
		Staged.begin(),
		Staged.end(),
		[](const auto& A, const auto& B)
		{
			return A.strAssetId < B.strAssetId;
		});
	OutRows = std::move(Staged);

	return true;
}

bool CEffectAuthoringResourceTree::Parse(const string& Bytes, DOCUMENT& OutDocument, string& Error)
{
	DATA_JSON_VALUE Root;

	// 판단 1. Fields도 Root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(Bytes, Root, Error))
	{
		return false;
	}

	if (!Fields(Root, {"schema", "formatVersion", "nodes", "references"}))
	{
		return Fail(Error, "Saved Effects tree has missing or unknown fields.");
	}

	const auto* Schema = Root.Find("schema");
	const auto* Version = Root.Find("formatVersion");
	const auto* Nodes = Root.Find("nodes");
	const auto* References = Root.Find("references");

	if (!Schema->Is_String() || Schema->Get_String() != "lostark.effect-resource-tree" || !Version->Is_Number() ||
		Version->Get_Number() != 1.0 || !Nodes->Is_Array() || !References->Is_Array())
	{
		return Fail(Error, "Saved Effects tree schema/version or arrays are invalid.");
	}

	DOCUMENT Staged;

	// 판단 2. Staged.Nodes에 넣을 값은 Nodes->Get_Array()의 각 항목에서 가져온다.
	for (const auto& Value : Nodes->Get_Array())
	{
		NODE Node;
		string Kind;

		if (!Fields(Value, {"id", "parentId", "kind", "displayName"}) || !String_Field(Value, "id", Node.strId) ||
			!String_Field(Value, "parentId", Node.strParentId) ||
			!String_Field(Value, "displayName", Node.strDisplayName) || !String_Field(Value, "kind", Kind) ||
			(Kind != "CATEGORY" && Kind != "PARENT"))
		{
			return Fail(Error, "Saved Effects parent metadata is invalid.");
		}

		Node.bCategory = Kind == "CATEGORY";
		Staged.Nodes.push_back(std::move(Node));
	}

	for (const auto& Value : References->Get_Array())
	{
		REFERENCE Ref;
		string Kind;

		if (!Fields(Value, {"kind", "assetId", "displayName", "parentId"}) || !String_Field(Value, "kind", Kind) ||
			!String_Field(Value, "assetId", Ref.strAssetId) ||
			!String_Field(Value, "displayName", Ref.strDisplayName) ||
			!String_Field(Value, "parentId", Ref.strParentId))
		{
			return Fail(Error, "Saved Effects resource reference is invalid.");
		}

		Ref.eKind = Parse_Kind(Kind);
		Staged.References.push_back(std::move(Ref));
	}

	if (!Validate(Staged, Error))
	{
		return false;
	}

	OutDocument = std::move(Staged);

	return true;
}

// Node.strId의 접두사를 "root."와 비교해 문자열을 분류한다.
bool CEffectAuthoringResourceTree::Validate(const DOCUMENT& Document, string& Error)
{
	if (Document.Nodes.size() > MAX_NODES || Document.References.size() > MAX_REFERENCES)
	{
		return Fail(Error, "Saved Effects tree exceeds the supported item count.");
	}

	set<string> Ids;

	for (const NODE& Node : Document.Nodes)
	{
		if (!Stable_Id(Node.strId) || Node.strId.starts_with("root.") || !Stable_Id(Node.strParentId) ||
			!Name(Node.strDisplayName) || !Ids.insert(Node.strId).second)
		{
			return Fail(Error, "Tree parent has an invalid or duplicate stable ID or name.");
		}

		// 판단 1. 각 노드가 유효한 루트까지 연결되는지 확인한 뒤 참조 자산의 종류를 검사한다. 존재하지만 분류 트리에서 도달할 수 없는 부모 아래에 자산을 등록하지 않는다.
		if (Root_For(Document, Node.strId).empty())
		{
			return Fail(Error, "Tree parent is missing, cyclic, or deeper than 32 levels.");
		}
	}

	set<pair<OWNER, string>> Resources;

	for (const REFERENCE& Ref : Document.References)
	{
		const auto Root = Root_ForKind(Ref.eKind);

		if (Root.empty() || !Stable_Id(Ref.strAssetId, Ref.eKind == OWNER::V2_LEAF ? 80u : 160u) ||
			(!Ref.strDisplayName.empty() && !Name(Ref.strDisplayName)) || Root_For(Document, Ref.strParentId) != Root ||
			!Resources.emplace(Ref.eKind, Ref.strAssetId).second)
		{
			return Fail(Error, "Tree reference has an invalid identity, duplicate resource, or wrong V1/V2 parent.");
		}
	}

	return true;
}

// 효과 리소스 트리의 스키마와 저장한 노드들을 JSON 문서로 직렬화한다.
string CEffectAuthoringResourceTree::Serialize(const DOCUMENT& Document)
{
	string Bytes = "{\n  \"schema\": \"lostark.effect-resource-tree\",\n  \"formatVersion\": 1,\n  \"nodes\": [";

	for (size_t Index = 0u; Index < Document.Nodes.size(); ++Index)
	{
		const NODE& Node = Document.Nodes[Index];
		Bytes += (Index ? ",\n" : "\n");
		Bytes += "    {\"id\": " + Quoted(Node.strId) + ", \"parentId\": " + Quoted(Node.strParentId) +
				 ", \"kind\": " + Quoted(Node.bCategory ? "CATEGORY" : "PARENT") +
				 ", \"displayName\": " + Quoted(Node.strDisplayName) + "}";
	}

	Bytes += "\n  ],\n  \"references\": [";

	for (size_t Index = 0u; Index < Document.References.size(); ++Index)
	{
		const REFERENCE& Ref = Document.References[Index];
		Bytes += (Index ? ",\n" : "\n");
		Bytes += "    {\"kind\": " + Quoted(Kind_Key(Ref.eKind)) + ", \"assetId\": " + Quoted(Ref.strAssetId) +
				 ", \"displayName\": " + Quoted(Ref.strDisplayName) + ", \"parentId\": " + Quoted(Ref.strParentId) +
				 "}";
	}

	return Bytes + "\n  ]\n}\n";
}

// Document.Nodes에서 strId 값이 Current와 일치하는 항목을 찾는다.
string CEffectAuthoringResourceTree::Root_For(const DOCUMENT& Document, const string& NodeId)
{
	string Current = NodeId;
	set<string> Visited;

	for (size_t Depth = 0u; Depth <= 32u; ++Depth)
	{
		if (Current == "root.v1" || Current == "root.v2")
		{
			return Current;
		}

		// 판단 1. Visited의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 {}를 반환한다.
		if (!Visited.insert(Current).second)
		{
			return {};
		}

		const auto Found = std::find_if(
			Document.Nodes.begin(),
			Document.Nodes.end(),
			[&](const NODE& Node)
			{
				return Node.strId == Current;
			});

		// 판단 2. Document.Nodes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 {}를 반환한다.
		if (Found == Document.Nodes.end())
		{
			return {};
		}

		Current = Found->strParentId;
	}

	return {};
}

// Path 경로를 바이너리 스트림 Input으로 열어 읽는다. 읽은 데이터를 Exists에 기록한다.
bool CEffectAuthoringResourceTree::Read_Source(
	const std::filesystem::path& Path, string& Bytes, bool& Exists, string& Error)
{
	error_code Code;

	if (Path.empty())
	{
		return Fail(Error, "Effect source path is unavailable.");
	}

	Exists = std::filesystem::exists(Path, Code);

	if (Code)
	{
		return Fail(Error, "Cannot inspect effect source: " + Code.message());
	}

	Bytes.clear();

	// 판단 1. 소스가 아직 없으면 존재 여부만 돌려주어 새 자료를 만들 수 있게 한다. 이미 있는 파일의 크기 조회·읽기 오류는 누락으로 처리하지 않는다.
	if (!Exists)
	{
		return true;
	}

	const auto Size = std::filesystem::file_size(Path, Code);

	if (Code || Size > 16u * 1024u * 1024u)
	{
		return Fail(Error, "Effect source is unreadable or exceeds the 16 MiB JSON limit.");
	}

	ifstream Input(Path, std::ios::binary);

	if (!Input.is_open())
	{
		return Fail(Error, "Cannot open effect source: " + Path.string());
	}

	Bytes.assign(std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>());

	if (Input.bad())
	{
		return Fail(Error, "Cannot read effect source: " + Path.string());
	}

	return true;
}

// Validate(Candidate, Status) 검사를 통과하지 못한 경우 false를 반환한다. Parsed의 내용을 m_Document로 이동해 보관한다. 입력 Status와 Path, Bytes를 CEffectV2Document::Write_AtomicFile에 전달한다.
bool CEffectAuthoringResourceTree::Save_Staged(DOCUMENT Candidate, string& Status)
{
	if (!m_bMetadataReady)
	{
		return Fail(Status, "Load valid tree metadata before saving; existing source is preserved.");
	}

	// 판단 1. Serialize도 Candidate를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate(Candidate, Status))
	{
		return false;
	}

	const string Bytes = Serialize(Candidate);
	DOCUMENT Parsed;

	if (!Parse(Bytes, Parsed, Status))
	{
		return false;
	}

	const auto Path = CProjectDataRoot::Resolve("Effects/EffectResourceTree.json");
	string Current;
	bool Exists = false;

	if (!Read_Source(Path, Current, Exists, Status))
	{
		return false;
	}

	if (Exists != m_bBaselineExists || Current != m_strBaselineBytes)
	{
		return Fail(
			Status,
			"Tree metadata changed or was deleted on disk. Reload before saving; previous tree is preserved.");
	}

	// Still check the disk baseline before skipping an unchanged metadata save.
	// 판단 2. 저장 형식으로 비교한 두 값이 같으면 문서에서 관찰할 변경도 없다. 같은 내용을 다시 반영하는 경로를 생략한다.
	if (Exists && Serialize(m_Document) == Bytes)
	{
		Status = "Saved Effects tree is unchanged.";
		return true;
	}

	if (!CEffectV2Document::Write_AtomicFile(Path, Bytes, Status))
	{
		return false;
	}

	m_Document = std::move(Parsed);
	m_strBaselineBytes = Bytes;
	m_bBaselineExists = true;
	Rebuild_RenderIndex();
	Status = "Saved Effects tree saved.";

	return true;
}

// Save_Staged에 m_strStatus를 인자로 전달한다.
bool CEffectAuthoringResourceTree::Create_Parent(bool Category)
{
	if (!Name(m_szName))
	{
		return Fail(m_strStatus, "Enter a nonempty UTF-8 name of at most 256 bytes.");
	}

	DOCUMENT Candidate = m_Document;
	const string Id = New_Id("tree.");
	Candidate.Nodes.push_back({Id, m_strSelectedParentId, m_szName, Category});

	if (!Save_Staged(std::move(Candidate), m_strStatus))
	{
		return false;
	}

	m_strSelectedParentId = Id;
	m_SelectedResource = {};
	m_szName[0] = '\0';

	return true;
}

// Reload는 실패한 domain의 이전 목록도 보존한다. 그 최종 조합과 Save/Attach의
// commit 결과에서만 인덱스를 만들고, 기존 V1→V2→누락 reference 표시 순서를 유지한다.
void CEffectAuthoringResourceTree::Rebuild_RenderIndex()
{
	for (auto& Indices : m_ReferenceIndices)
	{
		Indices.clear();
	}

	m_ChildNodeIndices.clear();
	m_ResourceRowsByParent.clear();

	for (size_t Index = 0u; Index < m_Document.Nodes.size(); ++Index)
	{
		m_ChildNodeIndices[m_Document.Nodes[Index].strParentId].push_back(Index);
	}

	for (size_t Index = 0u; Index < m_Document.References.size(); ++Index)
	{
		const REFERENCE& Ref = m_Document.References[Index];

		m_ReferenceIndices[static_cast<size_t>(Ref.eKind)].emplace(Ref.strAssetId, Index);
	}

	vector<bool> SeenReferences(m_Document.References.size(), false);

	for (const vector<RESOURCE>* Rows : {&m_V1Resources, &m_V2Resources})
	{
		for (const RESOURCE& Row : *Rows)
		{
			const REFERENCE* Ref = Find_Reference(Row.eKind, Row.strAssetId);
			const string ParentId = Ref ? Ref->strParentId : Root_ForKind(Row.eKind);

			m_ResourceRowsByParent[ParentId].push_back(
				{Row.eKind,
				 Row.strAssetId,
				 Ref && !Ref->strDisplayName.empty() ? Ref->strDisplayName : Row.strDisplayName,
				 Row.strStatus,
				 {},
				 Row.iDurationMs,
				 Row.bScreenPost});

			if (Ref)
			{
				SeenReferences[static_cast<size_t>(Ref - m_Document.References.data())] = true;
			}
		}
	}

	for (size_t Index = 0u; Index < m_Document.References.size(); ++Index)
	{
		if (SeenReferences[Index])
		{
			continue;
		}

		const REFERENCE& Ref = m_Document.References[Index];

		m_ResourceRowsByParent[Ref.strParentId].push_back(
			{Ref.eKind,
			 Ref.strAssetId,
			 Ref.strDisplayName,
			 "Saved source is missing; its tree reference was preserved."});
	}

	// 판단 1. 표시 접미사까지 inventory 변경 때 준비한다. 열린 목록의 모든 행에서 같은 문자열을 만들지 않는다.
	for (auto& [ParentId, Rows] : m_ResourceRowsByParent)
	{
		for (RESOURCE_VIEW_ROW& Row : Rows)
		{
			Row.strVisibleLabel = Row.strDisplayName.empty() ? Row.strAssetId : Row.strDisplayName;

			if (Row.eKind == OWNER::V2_GROUP)
			{
				Row.strVisibleLabel += " (Group)";
			}

			if (!Row.strStatus.empty())
			{
				Row.strVisibleLabel += " [!]";
			}
		}
	}

	m_bResourceFilterDirty = true;
}

void CEffectAuthoringResourceTree::Rebuild_ResourceFilter()
{
	m_FilteredResourcesByParent.clear();

	const string Query = m_szSearch;

	// 판단 1. Render의 검색 입력 이후 호출한다. 원본 vector index만 보관하고 파일·draft를 수정하지 않는다.
	for (const auto& [ParentId, Rows] : m_ResourceRowsByParent)
	{
		RESOURCE_FILTER_VIEW& Filter = m_FilteredResourcesByParent[ParentId];
		Filter.Indices.reserve(Rows.size());

		for (size_t Index = 0u; Index < Rows.size(); ++Index)
		{
			const RESOURCE_VIEW_ROW& Row = Rows[Index];
			const string& Label = Row.strDisplayName.empty() ? Row.strAssetId : Row.strDisplayName;

			if (!Query.empty() && !Contains(Label, Query) && !Contains(Row.strAssetId, Query))
			{
				continue;
			}

			Filter.Indices.push_back(Index);
			Filter.bSingleLine &= Row.strVisibleLabel.find('\n') == string::npos;
		}
	}

	m_bResourceFilterDirty = false;
}

// m_Commands.size() 값이 32u 이상인 경우 이 단계에서 반환한다. m_Commands에 size를 전달한다.
void CEffectAuthoringResourceTree::Queue_Selected(COMMAND_KIND Kind)
{
	if (m_Commands.size() >= 32u)
	{
		m_strStatus = "Process the pending resource command first.";
		return;
	}

	// 판단 1. m_Commands에 넣을 값은 { &m_V1Resources, &m_V2Resources }의 각 항목에서 가져온다.
	for (const auto* Rows : {&m_V1Resources, &m_V2Resources})
	{
		// 판단 1-1. m_Commands에 넣을 값은 *Rows의 각 항목에서 가져온다.
		for (const RESOURCE& Row : *Rows)
		{
			if (Row.eKind != m_SelectedResource.eOwnerKind || Row.strAssetId != m_SelectedResource.strStableId)
			{
				continue;
			}

			if (!Row.strStatus.empty())
			{
				m_strStatus = Row.strStatus;
				return;
			}

			const auto* Ref = Find_Reference(Row.eKind, Row.strAssetId);
			const string Label = Ref && !Ref->strDisplayName.empty() ? Ref->strDisplayName : Row.strDisplayName;

			m_Commands.push_back(
				{Kind,
				 Row.eKind,
				 Row.strAssetId,
				 Label.empty() ? Row.strAssetId : Label,
				 Ref ? Ref->strParentId : Root_ForKind(Row.eKind),
				 {},
				 Row.iDurationMs,
				 Row.bScreenPost});
			return;
		}
	}

	m_strStatus = "The selected saved source is unavailable. Reload after restoring it.";
}

// 입력 Id를 Render_Resources에 전달한다. Flags에 ImGuiTreeNodeFlags_DefaultOpen 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
void CEffectAuthoringResourceTree::Render_Branch(const string& Id, const string& Label, bool Root)
{
	ImGui::PushID(Id.c_str());
	ImGuiTreeNodeFlags Flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;

	if (Root)
	{
		Flags |= ImGuiTreeNodeFlags_DefaultOpen;
	}

	if (m_SelectedResource.eOwnerKind == OWNER::END && m_strSelectedParentId == Id)
	{
		Flags |= ImGuiTreeNodeFlags_Selected;
	}

	const bool Open = ImGui::TreeNodeEx("##Parent", Flags, "%s", Label.c_str());

	// 판단 1. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 m_strSelectedParentId에 Id 값을 저장한다.
	if (ImGui::IsItemClicked())
	{
		m_strSelectedParentId = Id;
		m_SelectedResource = {};
	}

	if (Open)
	{
		const auto Children = m_ChildNodeIndices.find(Id);

		// 판단 2. Children가 m_ChildNodeIndices의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (Children != m_ChildNodeIndices.end())
		{
			for (const size_t Index : Children->second)
			{
				const NODE& Node = m_Document.Nodes[Index];

				Render_Branch(Node.strId, Node.strDisplayName, false);
			}
		}

		if (Root)
		{
			// 판단 3. ‘Uncategorized’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
			if (ImGui::TreeNodeEx("Uncategorized", ImGuiTreeNodeFlags_DefaultOpen))
			{
				Render_Resources(Id);
				ImGui::TreePop();
			}
		}
		else
		{
			Render_Resources(Id);
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

void CEffectAuthoringResourceTree::Render_Resources(const string& ParentId)
{
	const auto Parent = m_ResourceRowsByParent.find(ParentId);
	const auto Filter = m_FilteredResourcesByParent.find(ParentId);

	if (Parent == m_ResourceRowsByParent.end() || Filter == m_FilteredResourcesByParent.end())
	{
		return;
	}

	const auto Draw = [&](const size_t Index)
	{
		const RESOURCE_VIEW_ROW& Row = Parent->second[Index];
		ImGui::PushID(Kind_Key(Row.eKind));
		ImGui::PushID(Row.strAssetId.c_str());

		const bool Selected =
			m_SelectedResource.eOwnerKind == Row.eKind && m_SelectedResource.strStableId == Row.strAssetId;

		if (ImGui::Selectable(Row.strVisibleLabel.c_str(), Selected))
		{
			m_SelectedResource = {Row.eKind, Row.strAssetId};
			m_strSelectedParentId = ParentId;

			if (m_eOwnerFilter != OWNER::END && Row.strStatus.empty())
			{
				Queue_Selected(COMMAND_KIND::OPEN);
			}
		}

		// 판단 1. 공용 이펙트 전송 형식은 Screen Post 트랙을 표현하지 않는다. 해당 행은 타입을 보존하는 Append를 쓴다.
		if (m_eOwnerFilter == OWNER::END && Row.strStatus.empty() && !Row.bScreenPost)
		{
			// 드래그가 시작될 때에만 저장 키와 원본 길이를 값으로 복사한다. 다른 창에서 행을 재로딩해도 유효하다.
			Offer_CompositionResourceDrag(
				Row.strVisibleLabel.c_str(),
				[&Row]() -> COMPOSITION_TRANSFER
				{
					auto transfer = std::make_shared<COMPOSITION_EFFECT_TRANSFER>();
					transfer->label = Row.strDisplayName.empty() ? Row.strAssetId : Row.strDisplayName;
					COMPOSITION_EFFECT_ITEM item;
					item.resourceId = Row.strAssetId;
					item.displayName = transfer->label;
					item.resourceKind = Row.eKind == OWNER::V1_DOCUMENT ? "V1_EFFECT"
										: Row.eKind == OWNER::V2_GROUP  ? "GROUP"
																		: "LEAF";
					item.durationMs = Row.iDurationMs;
					transfer->items.push_back(std::move(item));
					return transfer;
				});
		}

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::BeginTooltip();
			ImGui::TextUnformatted(Row.strAssetId.c_str());

			if (!Row.strStatus.empty())
			{
				ImGui::TextWrapped("%s", Row.strStatus.c_str());
			}

			ImGui::EndTooltip();
		}

		ImGui::PopID();
		ImGui::PopID();
	};

	// 검색은 변경 시에만 수행하고 한 줄 목록은 보이는 leaf만 제출한다. 여러 줄 이름은 기존 높이를 유지한다.
	const RESOURCE_FILTER_VIEW& View = Filter->second;

	if (View.bSingleLine && View.Indices.size() <= static_cast<size_t>((numeric_limits<int>::max)()))
	{
		ImGuiListClipper Clipper;
		Clipper.Begin(static_cast<int>(View.Indices.size()), ImGui::GetTextLineHeightWithSpacing());

		while (Clipper.Step())
		{
			for (int Index = Clipper.DisplayStart; Index < Clipper.DisplayEnd; ++Index)
			{
				Draw(View.Indices[static_cast<size_t>(Index)]);
			}
		}
	}
	else
	{
		for (const size_t Index : View.Indices)
		{
			Draw(Index);
		}
	}
}

// 호출 위치 · CEffectAuthoringResourceTree::Rebuild_RenderIndex
// Id를 키로 m_ReferenceIndices[KindIndex]에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const Client::CEffectAuthoringResourceTree::REFERENCE* CEffectAuthoringResourceTree::Find_Reference(
	OWNER Kind, const string& Id) const
{
	const size_t KindIndex = static_cast<size_t>(Kind);

	// 판단 1. KindIndex를 m_ReferenceIndices의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (KindIndex >= m_ReferenceIndices.size())
	{
		return nullptr;
	}

	const auto Found = m_ReferenceIndices[KindIndex].find(Id);

	return Found == m_ReferenceIndices[KindIndex].end() ? nullptr : &m_Document.References[Found->second];
}
NS_END
